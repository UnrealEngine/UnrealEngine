// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#nullable enable

using System;
using System.Net.Http;
using System.Threading.Tasks;

namespace Gauntlet;

/// <summary>
/// Controls how delay scales between retry attempts.
/// </summary>
public enum RpcRetryBackoffType
{
	/// <summary>Same delay every time: BaseDelay.</summary>
	Constant,

	/// <summary>Doubles each time: BaseDelay * 2^attempt (2s, 4s, 8s...).</summary>
	Exponential,

	/// <summary>Grows linearly: BaseDelay * (attempt + 1) (2s, 4s, 6s...).</summary>
	Linear
}

/// <summary>
/// Controls retry behavior for <see cref="RpcExecutor.CallRpcAsync(RpcTarget, string, System.Collections.Generic.IReadOnlyDictionary{string, object}, RpcRetryOptions, System.Threading.CancellationToken)"/>.
/// Pass null for the existing single-attempt behavior.
/// </summary>
public sealed class RpcRetryOptions
{
	/// <summary>Maximum RETRIES, not total attempts. Requests sent = 1 + MaxRetryAttempts.</summary>
	public int MaxRetryAttempts { get; set; } = 3;

	/// <summary>Base delay between retries. How it scales is controlled by <see cref="BackoffType"/>.</summary>
	public TimeSpan BaseDelay { get; set; } = TimeSpan.FromSeconds(2);

	/// <summary>How the delay scales across successive retries.</summary>
	public RpcRetryBackoffType BackoffType { get; set; } = RpcRetryBackoffType.Exponential;

	/// <summary>
	/// When true, applies up to +/-25% random jitter to each delay so concurrent tests do not retry
	/// in lockstep. The jitter seed is logged and overridable - see <see cref="RpcRetryJitter"/>.
	/// </summary>
	public bool UseJitter { get; set; } = true;

	/// <summary>
	/// Retry when the request exceeds the HTTP client timeout. Off by default: worst case is
	/// MaxRetryAttempts * HttpClient.Timeout on a request that can never succeed.
	/// </summary>
	public bool HandleTimeouts { get; set; }

	/// <summary>
	/// Examines a response and returns true if the request should be retried.
	/// When null, only exception-based retry applies.
	/// </summary>
	/// <remarks>
	/// Must not throw, and must not use <c>ReadAsStream()</c> - use
	/// <see cref="RpcRetryConditions.TryReadBodyAsync"/>. Invoked concurrently when one options
	/// instance is shared. See the wiki page for why that matters.
	/// </remarks>
	public Func<HttpResponseMessage, Task<bool>>? ShouldRetryResponse { get; set; }

	/// <summary>
	/// Optional label describing what <see cref="ShouldRetryResponse"/> matches, used in logs
	/// and telemetry. Defaults to "ShouldRetryResponse" when not supplied.
	/// </summary>
	public string? ConditionName { get; set; }

	/// <summary>
	/// Invoked before each retry, after the delay is calculated but before it elapses. Telemetry is
	/// recorded either way. Exceptions here are caught and ignored;
	/// <see cref="RpcRetryAttemptInfo.ResponseInfo"/> is null for exception-triggered retries.
	/// </summary>
	public Action<RpcRetryAttemptInfo>? OnRetry { get; set; }

	/// <summary>Longest single backoff permitted. A delay this long means misconfiguration.</summary>
	public static readonly TimeSpan MaxSingleDelay = TimeSpan.FromHours(1);

	/// <summary>Sanity ceiling on <see cref="MaxRetryAttempts"/>, checked before the delay array is allocated.</summary>
	public const int MaxReasonableRetryAttempts = 1000;

	/// <summary>Throws if this configuration cannot work, naming the offending setting.</summary>
	/// <param name="InRpcName">RPC being configured, included in the message so a failure is traceable.</param>
	/// <exception cref="ArgumentException">The configuration is unusable.</exception>
	public void Validate(string InRpcName)
	{
		if (MaxRetryAttempts < 0)
		{
			throw new ArgumentException(
				$"{nameof(RpcRetryOptions)}.{nameof(MaxRetryAttempts)} must not be negative "
				+ $"(RPC '{InRpcName}' requested {MaxRetryAttempts}). Use 0 for no retry.",
				nameof(MaxRetryAttempts));
		}

		// Checked before the delay array is allocated, so a fat-fingered value fails here rather than
		// as an OutOfMemoryException from inside the backoff maths.
		if (MaxRetryAttempts > MaxReasonableRetryAttempts)
		{
			throw new ArgumentException(
				$"{nameof(RpcRetryOptions)}.{nameof(MaxRetryAttempts)} of {MaxRetryAttempts} exceeds "
				+ $"the sanity limit of {MaxReasonableRetryAttempts} (RPC '{InRpcName}'). A value this "
				+ "large is almost certainly a mistake; bound long operations with a "
				+ "CancellationToken rather than an enormous retry count.",
				nameof(MaxRetryAttempts));
		}

		if (BaseDelay < TimeSpan.Zero)
		{
			throw new ArgumentException(
				$"{nameof(RpcRetryOptions)}.{nameof(BaseDelay)} must not be negative "
				+ $"(RPC '{InRpcName}' requested {BaseDelay}).",
				nameof(BaseDelay));
		}

		if (BaseDelay > MaxSingleDelay)
		{
			throw new ArgumentException(
				$"{nameof(RpcRetryOptions)}.{nameof(BaseDelay)} of {BaseDelay} exceeds the "
				+ $"{MaxSingleDelay} per-attempt ceiling (RPC '{InRpcName}'). A backoff this long "
				+ "almost certainly means the value is wrong; bound the overall wait with a "
				+ "CancellationToken instead.",
				nameof(BaseDelay));
		}
	}
}
