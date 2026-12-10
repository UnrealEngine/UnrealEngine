// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#nullable enable

using System;
using System.Collections.Generic;
using System.Diagnostics;

namespace Gauntlet;

/// <summary>
/// How a retried RPC ultimately ended up. Derived from what was observed, never from which code
/// path exited.
/// </summary>
public enum RpcRetryOutcome
{
	/// <summary>The RPC is still being retried; no final outcome yet. Never observed in recorded data.</summary>
	Pending,

	/// <summary>
	/// A later attempt returned a success status. The failure really was transient and retry earned
	/// its keep.
	/// </summary>
	Recovered,

	/// <summary>
	/// Every permitted retry was spent and the call still did not succeed. The signal that matters
	/// most: retry cost time and did not help.
	/// </summary>
	Exhausted,

	/// <summary>
	/// Stopped before the retry budget was spent and still did not succeed. Distinct from
	/// <see cref="Exhausted"/> - retries were still available.
	/// </summary>
	Failed,

	/// <summary>
	/// The caller's token was signalled mid-retry. Determined by inspecting the token, NOT by catching
	/// <see cref="System.OperationCanceledException"/> - an HTTP timeout raises the same type.
	/// </summary>
	Cancelled,
}

/// <summary>
/// A single retried RPC call and everything worth knowing about it afterwards. A mutable class
/// rather than a record: accumulated in place across attempts, then finalized once.
/// </summary>
public sealed class RpcRetryEvent
{
	/// <summary>Name of the RPC that was retried.</summary>
	public string RpcName { get; init; } = string.Empty;

	/// <summary>Name of the target the RPC was sent to.</summary>
	public string TargetName { get; init; } = string.Empty;

	/// <summary>Number of retries performed. Does not count the initial attempt.</summary>
	public int RetryCount { get; internal set; }

	/// <summary>Retries that were permitted.</summary>
	public int MaxRetryAttempts { get; init; }

	/// <summary>
	/// Time actually spent waiting in backoff. Measured, not scheduled - each wait counts only once
	/// the following attempt begins.
	/// </summary>
	public TimeSpan TotalDelay { get; internal set; }

	/// <summary>What caused the retries, in order.</summary>
	public List<RpcRetryTrigger> Triggers { get; } = new List<RpcRetryTrigger>();

	/// <summary>
	/// Distinct HTTP status codes observed, including the status of the FINAL response the caller
	/// received - not just the ones that triggered a retry.
	/// </summary>
	public List<int> StatusCodes { get; } = new List<int>();

	/// <summary>
	/// HTTP status of the response ultimately handed back to the caller, or null when the call
	/// ended in an exception or cancellation rather than a response.
	/// </summary>
	public int? FinalStatusCode { get; internal set; }

	/// <summary>
	/// Longest server-directed Retry-After wait seen, or null. Not honoured by the backoff schedule -
	/// see <see cref="RpcRetryResponseInfo.RetryAfterElapsedTime"/>.
	/// </summary>
	public TimeSpan? RetryAfterElapsedTime { get; internal set; }

	/// <summary>Distinct machine-readable error codes seen, when responses carried them.</summary>
	public List<string> ErrorCodes { get; } = new List<string>();

	/// <summary>Name of the condition or rule that matched, when retry was response-driven.</summary>
	public string? MatchedRuleName { get; internal set; }

	/// <summary>
	/// The last exception that triggered a retry, or null when every retry was response-driven. A
	/// retry that recovers swallows the exception, so for that outcome this is the only record of it
	/// that survives the call.
	/// </summary>
	public Exception? LastException { get; internal set; }

	/// <summary>How this ultimately resolved.</summary>
	public RpcRetryOutcome Outcome { get; internal set; } = RpcRetryOutcome.Pending;

	/// <summary>
	/// Timestamp captured when a backoff was scheduled, so the wait can be measured rather than
	/// assumed. Null when no wait is outstanding.
	/// </summary>
	private long? PendingDelayStartedAtTicks;

	/// <summary>Set once the outcome has been classified and reported.</summary>
	private bool bFinalized;

	/// <summary>
	/// Claims the right to report this event's outcome. Returns true exactly once, so a throw between
	/// classification and return cannot finalize the same event twice.
	/// </summary>
	internal bool TryMarkFinalized()
	{
		if (bFinalized)
		{
			return false;
		}

		bFinalized = true;

		return true;
	}

	/// <summary>
	/// Notes that a backoff of <paramref name="InScheduledDelay"/> is about to begin. The time is
	/// not added to <see cref="TotalDelay"/> until <see cref="CommitPendingDelay"/> confirms the
	/// wait actually finished.
	/// </summary>
	internal void BeginDelay(TimeSpan InScheduledDelay)
	{
		// Unused for accounting: TotalDelay reports what happened, not what was planned. Kept in the
		// signature so the intent is visible at the call site.
		_ = InScheduledDelay;

		PendingDelayStartedAtTicks = Stopwatch.GetTimestamp();
	}

	/// <summary>
	/// Adds the time genuinely spent in the outstanding backoff, if any. Called at the start of the
	/// following attempt, so a wait cut short by cancellation is never counted.
	/// </summary>
	internal void CommitPendingDelay()
	{
		if (!PendingDelayStartedAtTicks.HasValue)
		{
			return;
		}

		TotalDelay += Stopwatch.GetElapsedTime(PendingDelayStartedAtTicks.Value);
		PendingDelayStartedAtTicks = null;
	}

	/// <summary>
	/// Records the status of the response handed back to the caller, and folds it into
	/// <see cref="StatusCodes"/> so the set is not limited to the ones that triggered a retry.
	/// </summary>
	internal void RecordFinalResponse(int InStatusCode)
	{
		FinalStatusCode = InStatusCode;

		if (!StatusCodes.Contains(InStatusCode))
		{
			StatusCodes.Add(InStatusCode);
		}
	}

	/// <summary>Renders a single-line summary suitable for a log or report row.</summary>
	public override string ToString()
	{
		string Codes = StatusCodes.Count > 0 ? $" http={string.Join(",", StatusCodes)}" : string.Empty;
		string Errors = ErrorCodes.Count > 0 ? $" code={string.Join(",", ErrorCodes)}" : string.Empty;
		string Rule = MatchedRuleName is not null ? $" rule={MatchedRuleName}" : string.Empty;
		string Final = FinalStatusCode.HasValue ? $" final={FinalStatusCode.Value}" : string.Empty;

		return $"{RpcName} on {TargetName}: {RetryCount}/{MaxRetryAttempts} retries, "
			+ $"{TotalDelay.TotalSeconds:F1}s delay, {Outcome}{Final}{Rule}{Codes}{Errors}";
	}
}
