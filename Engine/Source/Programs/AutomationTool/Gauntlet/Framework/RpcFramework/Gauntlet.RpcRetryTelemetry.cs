// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

	private static readonly ConcurrentQueue<PhaseRetryEvent> RecordedPhaseEvents = new ConcurrentQueue<PhaseRetryEvent>();

	/// <summary>
	/// Total RPC retries beyond which the run is unhealthy even if it passes. Phase retries are not counted.
	/// Counted PROCESS-WIDE, not per test, so under <c>-parallel=N</c> it trips roughly N times sooner than a
	/// per-test budget.
	/// </summary>
	public static int RetryBudgetWarningThreshold { get; set; } = 20;

	/// <summary>Records a completed retry event. Called by the executor; not intended for direct use.</summary>
	internal static void Record(RpcRetryEvent InEvent)
	{
		ArgumentNullException.ThrowIfNull(InEvent);

		RecordedEvents.Enqueue(InEvent);
	}

	/// <summary>Records a finished phase-level retry loop for the "Phase Retries" section of the summary.</summary>
	public static void RecordPhaseRetry(PhaseRetryEvent InEvent)
	{
		ArgumentNullException.ThrowIfNull(InEvent);

		RecordedPhaseEvents.Enqueue(InEvent);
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

		while (RecordedPhaseEvents.TryDequeue(out _))
		{
		}
	}

	/// <summary>
	/// Renders a human-readable summary, or null when nothing was retried. Emit it even on a passing
	/// test - a retry on a green run is the signal that would otherwise be lost. RPC retries and
	/// phase-level retries get separate sections; a section with nothing to report is left out.
	/// </summary>
	public static string? BuildSummary()
	{
		RpcRetryEvent[] Events = RecordedEvents.ToArray();
		PhaseRetryEvent[] PhaseEvents = RecordedPhaseEvents.ToArray();
		if (Events.Length == 0 && PhaseEvents.Length == 0)
		{
			return null;
		}

		System.Text.StringBuilder Builder = new System.Text.StringBuilder();
		if (Events.Length > 0)
		{
			AppendRpcSummary(Builder, Events);
		}

		if (PhaseEvents.Length > 0)
		{
			AppendPhaseSummary(Builder, PhaseEvents);
		}

		return Builder.ToString().TrimEnd();
	}

	private static void AppendRpcSummary(System.Text.StringBuilder Builder, RpcRetryEvent[] Events)
	{
		int TotalRetries = Events.Sum(Event => Event.RetryCount);
		int Recovered = Events.Count(Event => Event.Outcome == RpcRetryOutcome.Recovered);
		int Exhausted = Events.Count(Event => Event.Outcome == RpcRetryOutcome.Exhausted);
		int Failed = Events.Count(Event => Event.Outcome == RpcRetryOutcome.Failed);
		int Cancelled = Events.Count(Event => Event.Outcome == RpcRetryOutcome.Cancelled);
		TimeSpan TotalDelay = TimeSpan.FromTicks(Events.Sum(Event => Event.TotalDelay.Ticks));

		string FailedPart = Failed > 0 ? $", {Failed} failed" : string.Empty;
		string CancelledPart = Cancelled > 0 ? $", {Cancelled} cancelled" : string.Empty;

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

			// A recovered retry swallows its exception, so this line is the only place the reason
			// survives. Message only - a stack per group would bury the counts this summary is for.
			Exception? LastException = Group.Select(Event => Event.LastException).LastOrDefault(Ex => Ex is not null);
			string ErrorPart = LastException is not null ? $", last error: {LastException.Message}" : string.Empty;

			Builder.AppendLine($"  {Group.Key}: {GroupRetries} retries over {Group.Count()} call(s){ErrorPart}{Flag}");
		}

		if (TotalRetries > RetryBudgetWarningThreshold)
		{
			Builder.AppendLine($"  WARNING: retry budget exceeded ({TotalRetries} > {RetryBudgetWarningThreshold}). "
				+ "This run leaned on retry heavily and should be treated as unhealthy even if it passed.");
		}
	}

	private static void AppendPhaseSummary(System.Text.StringBuilder Builder, PhaseRetryEvent[] Events)
	{
		int TotalRetries = Events.Sum(Event => Event.RetryCount);
		int Recovered = Events.Count(Event => Event.Outcome == RpcRetryOutcome.Recovered);
		int Exhausted = Events.Count(Event => Event.Outcome == RpcRetryOutcome.Exhausted);
		int Failed = Events.Count(Event => Event.Outcome == RpcRetryOutcome.Failed);
		int Cancelled = Events.Count(Event => Event.Outcome == RpcRetryOutcome.Cancelled);
		TimeSpan TotalDelay = TimeSpan.FromTicks(Events.Sum(Event => Event.TotalDelay.Ticks));

		string FailedPart = Failed > 0 ? $", {Failed} failed" : string.Empty;
		string CancelledPart = Cancelled > 0 ? $", {Cancelled} cancelled" : string.Empty;

		Builder.AppendLine($"Phase Retries: {TotalRetries} across {Events.Length} run(s) - "
			+ $"{Recovered} recovered, {Exhausted} exhausted{FailedPart}{CancelledPart}, "
			+ $"{TotalDelay.TotalSeconds:F1}s spent waiting");

		foreach (IGrouping<string, PhaseRetryEvent> Group in Events.GroupBy(Event => Event.Label).OrderByDescending(Group => Group.Sum(Event => Event.RetryCount)))
		{
			int GroupRetries = Group.Sum(Event => Event.RetryCount);
			int GroupExhausted = Group.Count(Event => Event.Outcome == RpcRetryOutcome.Exhausted);
			int GroupFailed = Group.Count(Event => Event.Outcome == RpcRetryOutcome.Failed);

			string Flag = GroupExhausted > 0
				? $"  <-- {GroupExhausted} EXHAUSTED, INVESTIGATION REQUESTED"
				: GroupFailed > 0
					? $"  <-- {GroupFailed} failed with retries still available"
					: string.Empty;

			string? Cause = Group.Select(Event => Event.Cause).LastOrDefault(EventCause => !string.IsNullOrEmpty(EventCause));
			string CausePart = Cause is not null ? $", cause: {Cause}" : string.Empty;

			Builder.AppendLine($"  {Group.Key}: {GroupRetries} retries over {Group.Count()} run(s){CausePart}{Flag}");
		}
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
			|| RecordedPhaseEvents.Any(Event =>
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
