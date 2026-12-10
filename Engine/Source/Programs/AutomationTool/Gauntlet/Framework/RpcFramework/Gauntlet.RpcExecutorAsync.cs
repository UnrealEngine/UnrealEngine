// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#nullable enable

using System;
using System.Collections.Generic;
using System.Diagnostics.CodeAnalysis;
using System.Net.Http;
using System.Threading;
using System.Threading.Tasks;
using Newtonsoft.Json;
using Polly;

namespace Gauntlet;

public partial class RpcExecutor
{
	/// <summary>
	/// Asynchronously send an RPC to the target.
	/// </summary>
	/// <param name="InTarget">
	/// The <see cref="RpcTarget"/> to send the RPC to.
	/// </param>
	/// <param name="InRpcName">
	/// The name of the RPC to send.
	/// </param>
	/// <param name="InArgs">
	/// A map of parameters
	/// </param>
	/// <param name="InCancellationToken">
	/// The <see cref="CancellationToken"/> to monitor for a cancellation request.
	/// </param>
	/// <returns>
	/// A <see cref="Task{TResult}"/> representing the target's response.
	/// </returns>
	/// <exception cref="ArgumentException">
	/// The <paramref name="InTarget"/>, <paramref name="InRpcName"/>, or <paramref name="InArgs"/> parameters are invalid.
	/// </exception>
	public static Task<HttpResponseMessage> CallRpcAsync(
		RpcTarget InTarget,
		string InRpcName,
		IReadOnlyDictionary<string, object> InArgs,
		CancellationToken InCancellationToken = default)
	{
		ValidateAndResolveRpc(InTarget, InRpcName, InArgs, out string RpcUrl, out HttpMethod MethodToUse);

		HttpRequestMessage RpcRequest = BuildRpcRequest(RpcUrl, InRpcName, MethodToUse, InArgs);

		Log.VeryVerbose($"calling RPC {InRpcName} on target {InTarget.TargetName} at {RpcUrl}");

		return ExecutorClient.SendAsync(RpcRequest, InCancellationToken);
	}

	/// <summary>
	/// Validates the arguments shared by both <see cref="CallRpcAsync(RpcTarget, string, IReadOnlyDictionary{string, object}, CancellationToken)"/>
	/// overloads and resolves the URL and HTTP method they need. Shared so the two cannot drift.
	/// </summary>
	/// <param name="InTarget">The <see cref="RpcTarget"/> to send the RPC to.</param>
	/// <param name="InRpcName">The name of the RPC to send.</param>
	/// <param name="InArgs">A map of parameters, validated against the RPC's definition.</param>
	/// <param name="OutRpcUrl">The resolved endpoint URL.</param>
	/// <param name="OutMethod">The HTTP method named by the RPC's definition.</param>
	/// <exception cref="ArgumentException">
	/// The <paramref name="InTarget"/>, <paramref name="InRpcName"/>, or <paramref name="InArgs"/> parameters are invalid.
	/// </exception>
	private static void ValidateAndResolveRpc(
		RpcTarget InTarget,
		string InRpcName,
		IReadOnlyDictionary<string, object> InArgs,
		out string OutRpcUrl,
		out HttpMethod OutMethod)
	{
		ArgumentNullException.ThrowIfNull(InTarget);
		ArgumentException.ThrowIfNullOrEmpty(InRpcName);
		ArgumentNullException.ThrowIfNull(InArgs);

		if (!TryGetRpcDefinition(InTarget, InRpcName, out var RpcEntry))
		{
			throw new ArgumentException(@"Failed to find RPC definition.", nameof(InRpcName));
		}

		if (!TryGetRpcUrl(InTarget, InRpcName, out var RpcUrl))
		{
			throw new ArgumentException(@"Failed to create RPC url.", nameof(InRpcName));
		}

		ValidateRpcArguments(RpcEntry, InArgs);

		OutRpcUrl = RpcUrl;
		OutMethod = new HttpMethod(RpcEntry.Verb);
	}

	/// <summary>
	/// Asynchronously send an RPC to the target, retrying according to <paramref name="InRetryOptions"/>.
	/// </summary>
	/// <remarks>
	/// Null <paramref name="InRetryOptions"/> delegates to the single-attempt overload. No cap on total
	/// elapsed time - bound it with a <see cref="CancellationToken"/>.
	/// </remarks>
	/// <param name="InTarget">The <see cref="RpcTarget"/> to send the RPC to.</param>
	/// <param name="InRpcName">The name of the RPC to send.</param>
	/// <param name="InArgs">A map of parameters.</param>
	/// <param name="InRetryOptions">Retry behavior, or null for a single attempt.</param>
	/// <param name="InCancellationToken">The <see cref="CancellationToken"/> to monitor for a cancellation request.</param>
	/// <returns>A <see cref="Task{TResult}"/> representing the target's response.</returns>
	/// <exception cref="ArgumentException">
	/// The <paramref name="InTarget"/>, <paramref name="InRpcName"/>, or <paramref name="InArgs"/> parameters are invalid.
	/// </exception>
	public static async Task<HttpResponseMessage> CallRpcAsync(
		RpcTarget InTarget,
		string InRpcName,
		IReadOnlyDictionary<string, object> InArgs,
		RpcRetryOptions? InRetryOptions,
		CancellationToken InCancellationToken = default)
	{
		if (InRetryOptions is null)
		{
			return await CallRpcAsync(InTarget, InRpcName, InArgs, InCancellationToken);
		}

		ValidateAndResolveRpc(InTarget, InRpcName, InArgs, out string RpcUrl, out HttpMethod MethodToUse);

		// Accumulates across every attempt so a recovered failure is still reported afterwards.
		RpcRetryEvent RetryEvent = new RpcRetryEvent
		{
			RpcName = InRpcName,
			TargetName = InTarget.TargetName,
			MaxRetryAttempts = InRetryOptions.MaxRetryAttempts,
		};

		IAsyncPolicy<RpcAttemptResult> RetryPolicy =
			RpcRetryPolicyBuilder.BuildPolicy(InRetryOptions, InTarget, InRpcName, RetryEvent);

		try
		{
			RpcAttemptResult Attempt = await RetryPolicy.ExecuteAsync(
				async (CancellationToken Token) =>
				{
					// Counted here, not when scheduled, so an interrupted wait contributes only real time.
					RetryEvent.CommitPendingDelay();

					// HttpRequestMessage cannot be reused once sent, so build a fresh one per attempt.
					HttpRequestMessage RpcRequest = BuildRpcRequest(RpcUrl, InRpcName, MethodToUse, InArgs);

					Log.VeryVerbose($"calling RPC {InRpcName} on target {InTarget.TargetName} at {RpcUrl}");

					HttpResponseMessage AttemptResponse = await ExecutorClient.SendAsync(RpcRequest, Token);

					// No-op today (SendAsync defaults to ResponseContentRead). Kept as a guard: under
					// ResponseHeadersRead the accessors predicates rely on stop being repeatable.
					if (AttemptResponse.Content is not null)
					{
						await AttemptResponse.Content.LoadIntoBufferAsync();
					}

					bool bPredicateWantsRetry;
					try
					{
						bPredicateWantsRetry = InRetryOptions.ShouldRetryResponse is not null
							&& await InRetryOptions.ShouldRetryResponse(AttemptResponse);
					}
					catch (Exception PredicateEx)
					{
						// A throwing predicate would leave this neither returned nor disposed.
						AttemptResponse.Dispose();

						// Wrapped so the policy's Handle chain cannot catch a caller bug and retry it
						// as a transport failure. The wrapper is not in that chain, so it propagates.
						throw new RpcRetryPredicateException(
							$"RPC '{InRpcName}' retry predicate threw: {PredicateEx.Message}",
							PredicateEx);
					}

					// Snapshotted while the response is still open; the policy disposes it if it retries.
					RpcRetryResponseInfo? ResponseInfo = bPredicateWantsRetry
						? new RpcRetryResponseInfo
						{
							StatusCode = (int)AttemptResponse.StatusCode,
							ReasonPhrase = AttemptResponse.ReasonPhrase,
							MatchedRuleName = InRetryOptions.ConditionName ?? nameof(RpcRetryOptions.ShouldRetryResponse),
							RetryAfterElapsedTime = GetRetryAfterDelay(AttemptResponse),
						}
						: null;

					return new RpcAttemptResult(AttemptResponse, bPredicateWantsRetry, ResponseInfo);
				},
				InCancellationToken);

			HttpResponseMessage Response = Attempt.Response;

			// Classify from what the caller actually received, not from which path got us here.
			RetryEvent.RecordFinalResponse((int)Response.StatusCode);

			bool bRetriesSpent = RetryEvent.RetryCount >= InRetryOptions.MaxRetryAttempts;

			// Success means the predicate accepted it, not merely that the status was 2xx. A predicate
			// still rejecting the last response is a failure however good the status looks.
			bool bAccepted = !Attempt.WantsRetry && Response.IsSuccessStatusCode;

			RpcRetryOutcome Outcome;
			if (bAccepted)
			{
				Outcome = RpcRetryOutcome.Recovered;
			}
			else if (bRetriesSpent)
			{
				Outcome = RpcRetryOutcome.Exhausted;
			}
			else
			{
				Outcome = RpcRetryOutcome.Failed;
			}

			FinalizeRetryEvent(RetryEvent, Outcome);

			return Response;
		}
		catch (Exception Ex)
		{
			// Count the partial backoff that actually elapsed, never the planned figure.
			RetryEvent.CommitPendingDelay();

			// Only a signalled token is cancellation. An HTTP timeout raises the same type but is a
			// failure, so catching on type alone would file every timeout as a caller decision.
			bool bCallerCancelled = Ex is OperationCanceledException
				&& InCancellationToken.IsCancellationRequested;

			bool bRetriesSpent = RetryEvent.RetryCount >= InRetryOptions.MaxRetryAttempts;

			RpcRetryOutcome Outcome;
			if (bCallerCancelled)
			{
				Outcome = RpcRetryOutcome.Cancelled;
			}
			else if (bRetriesSpent)
			{
				Outcome = RpcRetryOutcome.Exhausted;
			}
			else
			{
				Outcome = RpcRetryOutcome.Failed;
			}

			FinalizeRetryEvent(RetryEvent, Outcome);

			throw;
		}
	}

	/// <summary>
	/// Records a retry event once its final outcome is known. Does nothing when no retry occurred,
	/// so successful first attempts add no telemetry noise.
	/// </summary>
	private static void FinalizeRetryEvent(RpcRetryEvent InEvent, RpcRetryOutcome InOutcome)
	{
		if (InEvent.RetryCount == 0)
		{
			return;
		}

		// Guard against double-reporting: a throw after classification would run the catch block and
		// finalize again under a different outcome. First classification wins.
		if (!InEvent.TryMarkFinalized())
		{
			return;
		}

		InEvent.Outcome = InOutcome;

		// State only what was observed: RetryCount is what happened, MaxRetryAttempts only what was
		// permitted.
		string Retries = $"{InEvent.RetryCount} retr{(InEvent.RetryCount == 1 ? "y" : "ies")}";
		string Where = $"on target '{InEvent.TargetName}'";
		string FinalStatus = InEvent.FinalStatusCode.HasValue
			? $" Final status was HTTP {InEvent.FinalStatusCode.Value}."
			: string.Empty;

		switch (InOutcome)
		{
			case RpcRetryOutcome.Exhausted:
				Log.Warning($"RPC '{InEvent.RpcName}' spent its full retry budget "
					+ $"({InEvent.RetryCount}/{InEvent.MaxRetryAttempts}) {Where} and still did not succeed, "
					+ $"after {InEvent.TotalDelay.TotalSeconds:F1}s of backoff.{FinalStatus} "
					+ "Retry did not help here - this is more likely a defect than transient flake.");
				break;

			case RpcRetryOutcome.Failed:
				Log.Warning($"RPC '{InEvent.RpcName}' failed after {Retries} {Where} with "
					+ $"{InEvent.MaxRetryAttempts - InEvent.RetryCount} still available - the retry "
					+ $"condition stopped matching, or a non-retryable error was raised.{FinalStatus}");
				break;

			case RpcRetryOutcome.Cancelled:
				Log.Info($"RPC '{InEvent.RpcName}' was cancelled by the caller after {Retries} {Where}. "
					+ "Retries did not run to completion, so this is not a retry failure.");
				break;

			case RpcRetryOutcome.Recovered:
				Log.Info($"RPC '{InEvent.RpcName}' recovered after {Retries} {Where}.{FinalStatus}");
				break;

			default:
				Log.Warning($"RPC '{InEvent.RpcName}' finished {Where} with an unclassified retry "
					+ $"outcome '{InOutcome}' after {Retries}. This is a bug in the retry executor.");
				break;
		}

		RpcRetryTelemetry.Record(InEvent);
	}

	/// <summary>
	/// Reads a server-directed retry delay from the response's Retry-After header, if present.
	/// Telemetry only - the backoff schedule does NOT honor it, since it is precomputed.
	/// </summary>
	/// <returns>
	/// Null when the server directed nothing, <see cref="TimeSpan.Zero"/> when it directed a wait
	/// whose deadline has passed. Telemetry keys on <c>HasValue</c>, so the two are not the same.
	/// </returns>
	private static TimeSpan? GetRetryAfterDelay(HttpResponseMessage InResponse)
	{
		System.Net.Http.Headers.RetryConditionHeaderValue? RetryAfter = InResponse.Headers.RetryAfter;
		if (RetryAfter is null)
		{
			return null;
		}

		if (RetryAfter.Delta.HasValue)
		{
			return RetryAfter.Delta.Value;
		}

		if (RetryAfter.Date.HasValue)
		{
			// A past deadline is still a directive, so floor it rather than returning null.
			TimeSpan Delta = RetryAfter.Date.Value - DateTimeOffset.UtcNow;
			return Delta > TimeSpan.Zero ? Delta : TimeSpan.Zero;
		}

		// Header present but unparseable - no usable directive.
		return null;
	}

	/// <summary>
	/// Builds a fresh <see cref="HttpRequestMessage"/> for an RPC call. Must be called per attempt -
	/// a request cannot be reused once sent. Assumes arguments are already validated.
	/// </summary>
	private static HttpRequestMessage BuildRpcRequest(
		string InRpcUrl,
		string InRpcName,
		HttpMethod InVerb,
		IReadOnlyDictionary<string, object> InArgs)
	{
		bool bIsGet = InVerb == HttpMethod.Get;
		var RpcRequest = new HttpRequestMessage(InVerb, bIsGet ? AppendGetQueryString(InRpcUrl, InArgs) : InRpcUrl);
		RpcRequest.Headers.Connection.Add("keep-alive");
		RpcRequest.Headers.Add("Keep-Alive", "600");
		RpcRequest.Headers.Add("rpcname", InRpcName);

		if (InArgs.Count > 0 && !bIsGet)
		{
			var JsonBody = JsonConvert.SerializeObject(InArgs);

			RpcRequest.Content = new StringContent(JsonBody);
		}

		return RpcRequest;
	}

	private static void ValidateRpcArguments(RpcDefinition InRpcDefinition, IReadOnlyDictionary<string, object> InArgs)
	{
		// Should this be a custom exception type? RpcArgumentException or something?

		if (InRpcDefinition.Args is null)
		{
			return;
		}

		foreach (var RpcArgument in InRpcDefinition.Args)
		{
			if (!InArgs.TryGetValue(RpcArgument.Name, out var Value))
			{
				if (!RpcArgument.Optional)
				{
					throw new ArgumentException($@"Required RPC argument '{RpcArgument.Name}' is missing.");
				}

				continue;
			}

			// Most of the existing codebase doesn't have nullable enabled.
			// Guard against potential null reference exceptions.
			if (Value is null)
			{
				throw new ArgumentException($@"RPC argument '{RpcArgument.Name}' is null. It should be marked as optional if not required.");
			}

			if (RpcArgumentTypes.TryGetValue(RpcArgument.Type, out var Type))
			{
				var ValueType = Value.GetType();

				if (Value.GetType() != Type)
				{
					throw new ArgumentException($"Invalid type for RPC argument '{RpcArgument.Name}'. Expected {Type.Name}. Was {ValueType.Name}");
				}
			}
			else
			{
				// CallRpc just allows this so we will as well
			}
		}
	}

	private static readonly IReadOnlyDictionary<string, Type> RpcArgumentTypes = new Dictionary<string, Type>
	{
		{ "bool", typeof(bool) },
		{ "int", typeof(int) },
		{ "float", typeof(float) },
		{ "double", typeof(double) },
	};

	private static bool TryGetRpcDefinition(RpcTarget InTarget, string InName, [NotNullWhen(true)] out RpcDefinition? OutDefinition)
	{
		OutDefinition = InTarget.GetRpc(InName);

		return OutDefinition is not null;
	}

	private static bool TryGetRpcUrl(RpcTarget InTarget, string InName, [NotNullWhen(true)] out string? OutUrl)
	{
		OutUrl = InTarget.CreateRpcUrl(InName);

		return !string.IsNullOrEmpty(OutUrl);
	}
}

// RpcRetryPredicateException lives in Framework/Gauntlet.Exception.cs alongside the other
// Gauntlet exception types.