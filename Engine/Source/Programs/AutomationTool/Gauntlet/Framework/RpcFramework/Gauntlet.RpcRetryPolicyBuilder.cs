// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#nullable enable

using System;
using System.Net.Http;
using Polly;

namespace Gauntlet;

/// <summary>
/// Builds Polly retry policies from <see cref="RpcRetryOptions"/>.
/// Internal: callers configure retry through the options object, never through Polly directly.
/// </summary>
internal static class RpcRetryPolicyBuilder
{
	/// <summary>
	/// Creates the retry policy for a single RPC call, wiring the supplied event object so each
	/// attempt is accumulated for telemetry.
	/// </summary>
	public static IAsyncPolicy<RpcAttemptResult> BuildPolicy(
		RpcRetryOptions InOptions,
		RpcTarget InTarget,
		string InRpcName,
		RpcRetryEvent InRetryEvent)
	{
		TimeSpan[] Delays = CalculateDelays(InOptions, InRpcName, InTarget.TargetName);

		// A rejected response is a RESULT, not an exception - the caller's async predicate already ran
		// in the execute delegate and its answer rides out on RpcAttemptResult.WantsRetry.
		PolicyBuilder<RpcAttemptResult> Builder = Policy
			.HandleResult<RpcAttemptResult>(Result => Result.WantsRetry)
			.Or<HttpRequestException>();

		if (InOptions.HandleTimeouts)
		{
			// The inner TimeoutException is what separates an HttpClient timeout from caller
			// cancellation, so the caught type can be the base class without widening the net.
			Builder = Builder
				.Or<TimeoutException>()
				.Or<OperationCanceledException>(Ex => Ex.InnerException is TimeoutException);
		}

		// The delay list sets the retry count, so an empty list means no retries.
		return Builder.WaitAndRetryAsync(
			Delays,
			onRetry: (DelegateResult<RpcAttemptResult> Result, TimeSpan Delay, int AttemptNumber, Context PollyContext) =>
			{
				// Result.Exception is null exactly when the retry was response-driven.
				bool bResponseDriven = Result.Exception is null;

				RpcRetryResponseInfo? ResponseInfo = bResponseDriven ? Result.Result.ResponseInfo : null;

				RpcRetryTrigger Trigger = bResponseDriven
					? RpcRetryTrigger.Response
					: Result.Exception switch
					{
						TimeoutException => RpcRetryTrigger.Timeout,
						// Base class, matching the Handle chain above - only a timeout reaches here,
						// since caller cancellation is never retried.
						OperationCanceledException => RpcRetryTrigger.Timeout,
						_ => RpcRetryTrigger.TransportException,
					};

				// Free the abandoned response before running any caller code, so a throwing callback
				// cannot strand the connection.
				if (bResponseDriven)
				{
					Result.Result.Response.Dispose();
				}

				AccumulateRetry(InRetryEvent, Trigger, Delay, Result.Exception, ResponseInfo);

				RpcRetryAttemptInfo AttemptInfo = new RpcRetryAttemptInfo
				{
					RpcName = InRpcName,
					TargetName = InTarget.TargetName,
					AttemptNumber = AttemptNumber,
					MaxRetryAttempts = InOptions.MaxRetryAttempts,
					Delay = Delay,
					Trigger = Trigger,
					Exception = Result.Exception,
					ResponseInfo = ResponseInfo,
				};

				try
				{
					if (InOptions.OnRetry is not null)
					{
						InOptions.OnRetry(AttemptInfo);
					}
					else
					{
						// ResponseInfo is set on every response-driven retry, so reaching the second
						// branch means the retry was exception-driven.
						string Detail = ResponseInfo is not null
							? $"HTTP {ResponseInfo.StatusCode} {ResponseInfo.ReasonPhrase}".TrimEnd()
							: Result.Exception!.Message;

						Log.Warning($"RPC '{InRpcName}' on target '{InTarget.TargetName}' "
							+ $"retry {AttemptNumber}/{InOptions.MaxRetryAttempts} in {Delay.TotalSeconds:F1}s "
							+ $"[{Trigger}] - {Detail}");
					}
				}
				catch (Exception CallbackEx)
				{
					// Polly awaits onRetry outside its own guard, so an escape here would abort a call
					// about to succeed and blame the RPC for the caller's logging bug.
					Log.Warning($"RPC '{InRpcName}' OnRetry callback threw and was ignored: {CallbackEx.Message}");
				}

				// Start the backoff clock only now; callback time above is not time spent waiting.
				InRetryEvent.BeginDelay(Delay);
			});
	}

	/// <summary>Folds a single retry attempt into the run-scoped event.</summary>
	private static void AccumulateRetry(
		RpcRetryEvent InEvent,
		RpcRetryTrigger InTrigger,
		TimeSpan InDelay,
		Exception? InException,
		RpcRetryResponseInfo? InResponseInfo)
	{
		InEvent.RetryCount++;
		InEvent.Triggers.Add(InTrigger);

		// A response-driven retry carries no exception, so it must not erase the last real one.
		if (InException is not null)
		{
			InEvent.LastException = InException;
		}

		// BeginDelay is deliberately NOT called here - it starts at the end of the onRetry handler.
		// See the call site in BuildPolicy.
		_ = InDelay;

		if (InResponseInfo is null)
		{
			return;
		}

		if (!InEvent.StatusCodes.Contains(InResponseInfo.StatusCode))
		{
			InEvent.StatusCodes.Add(InResponseInfo.StatusCode);
		}

		if (InResponseInfo.ErrorCode is not null && !InEvent.ErrorCodes.Contains(InResponseInfo.ErrorCode))
		{
			InEvent.ErrorCodes.Add(InResponseInfo.ErrorCode);
		}

		// Keep the largest server-directed wait, so it reaches telemetry and not just OnRetry.
		if (InResponseInfo.RetryAfterElapsedTime.HasValue
			&& (!InEvent.RetryAfterElapsedTime.HasValue
				|| InResponseInfo.RetryAfterElapsedTime.Value > InEvent.RetryAfterElapsedTime.Value))
		{
			InEvent.RetryAfterElapsedTime = InResponseInfo.RetryAfterElapsedTime;
		}

		InEvent.MatchedRuleName ??= InResponseInfo.MatchedRuleName;
	}

	/// <summary>
	/// Precomputes the delay for each retry, applying backoff shape and optional jitter.
	/// </summary>
	/// <remarks>
	/// Jitter comes from a generator derived from (seed, RPC name, target name) rather than a
	/// shared one, so the sequence is identical on every run with the same seed no matter how many
	/// calls are in flight. See <see cref="RpcRetryJitter"/>.
	/// </remarks>
	private static TimeSpan[] CalculateDelays(RpcRetryOptions InOptions, string InRpcName, string InTargetName)
	{
		InOptions.Validate(InRpcName);

		int Count = InOptions.MaxRetryAttempts;
		TimeSpan[] Delays = new TimeSpan[Count];

		Random? Jitter = InOptions.UseJitter
			? RpcRetryJitter.CreateGenerator(InRpcName, InTargetName)
			: null;

		double BaseSeconds = InOptions.BaseDelay.TotalSeconds;
		double CeilingSeconds = RpcRetryOptions.MaxSingleDelay.TotalSeconds;

		for (int Index = 0; Index < Count; ++Index)
		{
			double DelaySeconds = InOptions.BackoffType switch
			{
				RpcRetryBackoffType.Constant => BaseSeconds,
				// Clamp before TimeSpan: Math.Pow reaches infinity long before the loop ends.
				RpcRetryBackoffType.Exponential => Math.Min(BaseSeconds * Math.Pow(2, Index), CeilingSeconds),
				RpcRetryBackoffType.Linear => Math.Min(BaseSeconds * (Index + 1), CeilingSeconds),
				_ => BaseSeconds,
			};

			if (Jitter is not null)
			{
				// +/-25%, from this call's own generator.
				DelaySeconds += DelaySeconds * 0.25 * RpcRetryJitter.NextSignedUnit(Jitter);
			}

			// Floor at zero, not an arbitrary minimum - BaseDelay.Zero must stay zero, and jitter
			// must never drive a delay negative.
			Delays[Index] = TimeSpan.FromSeconds(Math.Clamp(DelaySeconds, 0.0, CeilingSeconds));
		}

		return Delays;
	}
}
