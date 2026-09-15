// Copyright Epic Games, Inc. All Rights Reserved.

#nullable enable

using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Linq;

namespace Gauntlet;

/// <summary>
/// Collects RPC retry activity for a test run, so retry cannot make the failures it recovers from
/// invisible. A drain, not a reporter: callers read <see cref="GetEvents"/> and publish.
/// </summary>
public static class RpcRetryTelemetry
{
	private static readonly ConcurrentQueue<RpcRetryEvent> RecordedEvents = new ConcurrentQueue<RpcRetryEvent>();

	/// <summary>
	/// Total retries beyond which the run is unhealthy even if it passes. Counted PROCESS-WIDE, not per
	/// test, so under <c>-parallel=N</c> it trips roughly N times sooner than a per-test budget.
	/// </summary>
	public static int RetryBudgetWarningThreshold { get; set; } = 20;

	/// <summary>Records a completed retry event. Called by the executor; not intended for direct use.</summary>
	internal static void Record(RpcRetryEvent InEvent)
	{
		ArgumentNullException.ThrowIfNull(InEvent);

		RecordedEvents.Enqueue(InEvent);
	}

	/// <summary>Every retry event recorded so far, in the order they completed.</summary>
	public static IReadOnlyList<RpcRetryEvent> GetEvents()
	{
		return RecordedEvents.ToArray();
	}

	/// <summary>Total number of retries performed across all RPCs.</summary>
	public static int GetTotalRetryCount()
	{
		return RecordedEvents.Sum(Event => Event.RetryCount);
	}

	/// <summary>
	/// Clears every recorded event. PROCESS-WIDE and unconditional - safe only where nothing else can
	/// be in flight. Do NOT call from per-test teardown; it discards other tests telemetry.
	/// </summary>
	public static void Reset()
	{
		while (RecordedEvents.TryDequeue(out _))
		{
		}
	}

	/// <summary>
	/// Renders a human-readable summary, or null when nothing was retried. Emit it even on a passing
	/// test - a retry on a green run is the signal that would otherwise be lost.
	/// </summary>
	public static string? BuildSummary()
	{
		RpcRetryEvent[] Events = RecordedEvents.ToArray();
		if (Events.Length == 0)
		{
			return null;
		}

		int TotalRetries = Events.Sum(Event => Event.RetryCount);
		int Recovered = Events.Count(Event => Event.Outcome == RpcRetryOutcome.Recovered);
		int Exhausted = Events.Count(Event => Event.Outcome == RpcRetryOutcome.Exhausted);
		int Failed = Events.Count(Event => Event.Outcome == RpcRetryOutcome.Failed);
		int Cancelled = Events.Count(Event => Event.Outcome == RpcRetryOutcome.Cancelled);
		TimeSpan TotalDelay = TimeSpan.FromTicks(Events.Sum(Event => Event.TotalDelay.Ticks));

		string FailedPart = Failed > 0 ? $", {Failed} failed" : string.Empty;
		string CancelledPart = Cancelled > 0 ? $", {Cancelled} cancelled" : string.Empty;

		System.Text.StringBuilder Builder = new System.Text.StringBuilder();
		Builder.AppendLine($"RPC Retries: {TotalRetries} across {Events.Length} call(s) - "
			+ $"{Recovered} recovered, {Exhausted} exhausted{FailedPart}{CancelledPart}, "
			+ $"{TotalDelay.TotalSeconds:F1}s spent waiting");

		foreach (IGrouping<string, RpcRetryEvent> Group in Events.GroupBy(Event => Event.RpcName).OrderByDescending(Group => Group.Sum(Event => Event.RetryCount)))
		{
			int GroupRetries = Group.Sum(Event => Event.RetryCount);
			int GroupExhausted = Group.Count(Event => Event.Outcome == RpcRetryOutcome.Exhausted);
			int GroupFailed = Group.Count(Event => Event.Outcome == RpcRetryOutcome.Failed);

			string Flag = GroupExhausted > 0
				? $"  <-- {GroupExhausted} EXHAUSTED, investigate"
				: GroupFailed > 0
					? $"  <-- {GroupFailed} failed with retries still available"
					: string.Empty;

			Builder.AppendLine($"  {Group.Key}: {GroupRetries} retries over {Group.Count()} call(s){Flag}");
		}

		if (TotalRetries > RetryBudgetWarningThreshold)
		{
			Builder.AppendLine($"  WARNING: retry budget exceeded ({TotalRetries} > {RetryBudgetWarningThreshold}). "
				+ "This run leaned on retry heavily and should be treated as unhealthy even if it passed.");
		}

		return Builder.ToString().TrimEnd();
	}

	/// <summary>
	/// Renders every recorded event as JSON, or null when nothing was retried. For machine consumers;
	/// see <see cref="BuildSummary"/> for the human form.
	/// </summary>
	public static string? BuildSummaryJson()
	{
		RpcRetryEvent[] Events = RecordedEvents.ToArray();
		if (Events.Length == 0)
		{
			return null;
		}

		int TotalRetries = Events.Sum(Event => Event.RetryCount);

		var Payload = new
		{
			TotalRetries,
			CallCount = Events.Length,
			RecoveredCount = Events.Count(Event => Event.Outcome == RpcRetryOutcome.Recovered),
			ExhaustedCount = Events.Count(Event => Event.Outcome == RpcRetryOutcome.Exhausted),
			FailedCount = Events.Count(Event => Event.Outcome == RpcRetryOutcome.Failed),
			CancelledCount = Events.Count(Event => Event.Outcome == RpcRetryOutcome.Cancelled),
			TotalDelaySeconds = Math.Round(TimeSpan.FromTicks(Events.Sum(Event => Event.TotalDelay.Ticks)).TotalSeconds, 3),
			RetryBudgetThreshold = RetryBudgetWarningThreshold,
			bRetryBudgetExceeded = TotalRetries > RetryBudgetWarningThreshold,
			JitterSeed = RpcRetryJitter.Seed,
			Events = Events.Select(Event => new
			{
				Event.RpcName,
				Event.TargetName,
				Event.RetryCount,
				Event.MaxRetryAttempts,
				TotalDelaySeconds = Math.Round(Event.TotalDelay.TotalSeconds, 3),
				Outcome = Event.Outcome.ToString(),
				Event.FinalStatusCode,
				RetryAfterSeconds = Event.RetryAfterElapsedTime.HasValue
					? Math.Round(Event.RetryAfterElapsedTime.Value.TotalSeconds, 3)
					: (double?)null,
				Triggers = Event.Triggers.Select(Trigger => Trigger.ToString()).ToArray(),
				StatusCodes = Event.StatusCodes.ToArray(),
				ErrorCodes = Event.ErrorCodes.ToArray(),
				Event.MatchedRuleName,
				Event.LastExceptionMessage,
			}).ToArray(),
		};

		return Newtonsoft.Json.JsonConvert.SerializeObject(Payload, Newtonsoft.Json.Formatting.Indented);
	}

	/// <summary>
	/// Writes <see cref="BuildSummary"/> to the Gauntlet log. No-op when nothing was retried.
	/// Exhausted retries and budget overruns are logged as warnings; everything else as info.
	/// </summary>
	public static void LogSummary()
	{
		string? Summary = BuildSummary();
		if (Summary is null)
		{
			return;
		}

		// Cancelled is deliberately excluded - the caller gave up, which is not evidence of a defect.
		bool bUnhealthy = RecordedEvents.Any(Event =>
				Event.Outcome == RpcRetryOutcome.Exhausted || Event.Outcome == RpcRetryOutcome.Failed)
			|| GetTotalRetryCount() > RetryBudgetWarningThreshold;

		if (bUnhealthy)
		{
			Log.Warning(Summary);
		}
		else
		{
			Log.Info(Summary);
		}
	}
}
