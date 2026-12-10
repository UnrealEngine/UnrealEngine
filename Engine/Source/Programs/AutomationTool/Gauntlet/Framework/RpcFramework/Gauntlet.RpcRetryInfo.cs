// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#nullable enable

using System;
using System.Net.Http;

namespace Gauntlet;

/// <summary>
/// Why a retry attempt was triggered. Recorded in telemetry so a recovered failure
/// is still visible after the fact.
/// </summary>
public enum RpcRetryTrigger
{
	/// <summary>An <see cref="HttpRequestException"/> was thrown (connection refused, reset, DNS...).</summary>
	TransportException,

	/// <summary>The request exceeded the HTTP client timeout. Only reachable when <see cref="RpcRetryOptions.HandleTimeouts"/> is true.</summary>
	Timeout,

	/// <summary>A response came back and <see cref="RpcRetryOptions.ShouldRetryResponse"/> asked for a retry.</summary>
	Response
}

/// <summary>
/// Immutable snapshot of an <see cref="HttpResponseMessage"/>, captured before it is disposed to
/// release the connection.
/// </summary>
public sealed record RpcRetryResponseInfo
{
	/// <summary>HTTP status code of the rejected response.</summary>
	public int StatusCode { get; init; }

	/// <summary>HTTP reason phrase, when the server supplied one.</summary>
	public string? ReasonPhrase { get; init; }

	/// <summary>
	/// Machine-readable error identifier ("error.code"). RESERVED - nothing populates this yet, so it
	/// is always null. A null means nobody looked, not that the response had no code.
	/// </summary>
	public string? ErrorCode { get; init; }

	/// <summary>
	/// Name of the rule or condition that matched, for telemetry aggregation.
	/// Null when retry was driven by an exception rather than a response predicate.
	/// </summary>
	public string? MatchedRuleName { get; init; }

	/// <summary>
	/// Server-directed wait from a Retry-After header. Telemetry only - the backoff schedule does NOT
	/// honor it, so this shows what the server asked for, not what we did.
	/// </summary>
	public TimeSpan? RetryAfterElapsedTime { get; init; }
}

/// <summary>
/// Immutable details of a single retry attempt, handed to <see cref="RpcRetryOptions.OnRetry"/>.
/// </summary>
public sealed record RpcRetryAttemptInfo
{
	/// <summary>Name of the RPC being retried.</summary>
	public string RpcName { get; init; } = string.Empty;

	/// <summary>Name of the target the RPC was sent to.</summary>
	public string TargetName { get; init; } = string.Empty;

	/// <summary>1-based index of the retry about to be performed.</summary>
	public int AttemptNumber { get; init; }

	/// <summary>Total number of retries permitted, excluding the initial attempt.</summary>
	public int MaxRetryAttempts { get; init; }

	/// <summary>How long the executor will wait before the next attempt.</summary>
	public TimeSpan Delay { get; init; }

	/// <summary>What caused this retry.</summary>
	public RpcRetryTrigger Trigger { get; init; }

	/// <summary>
	/// The exception that triggered the retry, or null when a response triggered it. Branch on
	/// <see cref="Trigger"/> rather than assuming this or <see cref="ResponseInfo"/> is set.
	/// </summary>
	public Exception? Exception { get; init; }

	/// <summary>Response details, when the retry was driven by a response rather than a transport exception.</summary>
	public RpcRetryResponseInfo? ResponseInfo { get; init; }
}
