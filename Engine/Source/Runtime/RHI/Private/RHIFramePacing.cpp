// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RHIFramePacing.h"
#include "Algo/BinarySearch.h"
#include "Algo/Sort.h"
#include "Containers/RingBuffer.h"
#include "ProfilingDebugging/MiscTrace.h"

#if UE_TASK_TIMING_ENABLE

namespace UE::FramePacing
{
	DEFINE_LOG_CATEGORY_STATIC(LogFramePacing, Display, All);

	uint64 GSlackTime = 0;
	double GJitterTime = 0.0;
	std::atomic<bool> GInputLatencyFromFrameTiming = false;
	std::atomic<uint64> GLateFrames = 0;

	// A frame counts as late if it flipped more than this long after its deadline. Flips observed on the display (vsync on) jitter by less
	// than this, and a vsync-on miss is a whole refresh late. A vsync-off flip is timed from its deadline, so an on-time one lands exactly on it.
	static constexpr double LateToleranceMs = 0.5;

	static FAutoConsoleCommand CmdFramePacingResetLateFrames(
		TEXT("r.FramePacing.ResetLateFrames"),
		TEXT("Logs the number of late frames shown by stat unit (frames that flipped after their deadline), then resets it to zero."),
		FConsoleCommandDelegate::CreateLambda([]()
		{
			UE_LOGF(LogFramePacing, Display, "[FramePacing] Late frames: %llu, reset to 0", GLateFrames.exchange(0, std::memory_order_relaxed));
		})
	);

	enum class EMode
	{
		Disabled,
		ComputeOnly,
		Enabled
	};
	TAutoConsoleVariable<int32> CVarFramePacingMode(
		TEXT("r.FramePacing.Mode"),
		0,
		TEXT("Controls the frame pacing system, which throttles the frame start to drive measured pipeline slack toward 'r.FramePacing.Slack.Target'.")
		TEXT(" 0 - Disabled.")
		TEXT(" 1 - Compute Only: Slack and work times are measured from the frame DAG and output to stats, but pacing is not active.")
		TEXT(" 2 - Enabled: Pacing is active."),
		ECVF_RenderThreadSafe
	);
	EMode GetMode()
	{
		switch (CVarFramePacingMode.GetValueOnAnyThread())
		{
		default:
		case 0: return EMode::Disabled;
		case 1: return EMode::ComputeOnly;
		case 2: return EMode::Enabled;
		}
	}

	TAutoConsoleVariable<float> CVarFramePacingSlackTarget(
		TEXT("r.FramePacing.Slack.Target"),
		-1.0f,
		TEXT("Desired pipeline slack in milliseconds. The top-of-pipe game thread throttle is adjusted such that work completes ")
		TEXT("just-in-time for the next flip deadline, minus this amount of 'slack' time. Larger slack values increase input latency ")
		TEXT("but allow for better hitch absorption. ")
		TEXT("Negative: dynamic, learned from how much slack recent frames needed, and capped at the reachable slack (the slack a frame gets ")
		TEXT("by starting as soon as the game thread is ready for it). See r.FramePacing.Slack.*."),
		ECVF_RenderThreadSafe
	);

	TAutoConsoleVariable<float> CVarFramePacingSlackWindow(
		TEXT("r.FramePacing.Slack.WindowMs"),
		60000.0f,
		TEXT("Dynamic slack: how much history, in milliseconds, the target is learned from."),
		ECVF_RenderThreadSafe
	);

	TAutoConsoleVariable<float> CVarFramePacingSlackPercentile(
		TEXT("r.FramePacing.Slack.Percentile"),
		0.995f,
		TEXT("Dynamic slack: the percentile, as a fraction from 0 to 1, of the slack recent frames needed (over r.FramePacing.Slack.WindowMs) ")
		TEXT("that the estimate covers, e.g. 0.995 for all but the worst 0.5%. Those worst frames are treated as hitches, which the target ")
		TEXT("does not try to cover."),
		ECVF_RenderThreadSafe
	);

	TAutoConsoleVariable<float> CVarFramePacingSlackMargin(
		TEXT("r.FramePacing.Slack.MarginMs"),
		1.0f,
		TEXT("Dynamic slack: milliseconds always added on top of the estimate (the r.FramePacing.Slack.Percentile of the slack recent frames ")
		TEXT("needed, plus, with vsync on, how early the display was seen to take the image before the flip). It covers frames where the ")
		TEXT("estimate is slightly wrong: a frame needing a little more ")
		TEXT("than the percentile, and anything that is not measured. The sum is then capped at the reachable slack, floored at ")
		TEXT("r.FramePacing.Slack.MinMs and capped at r.FramePacing.Slack.MaxMs. Until enough frames have been seen, the target is the margin ")
		TEXT("alone, still limited by MinMs and MaxMs."),
		ECVF_RenderThreadSafe
	);

	TAutoConsoleVariable<float> CVarFramePacingSlackMin(
		TEXT("r.FramePacing.Slack.MinMs"),
		0.0f,
		TEXT("Dynamic slack: fixed floor on the target in milliseconds, applied after the margin and the reachable cap, so it can hold the ")
		TEXT("target above the reachable slack. Only r.FramePacing.Slack.MaxMs can take the target below it."),
		ECVF_RenderThreadSafe
	);

	TAutoConsoleVariable<float> CVarFramePacingSlackMax(
		TEXT("r.FramePacing.Slack.MaxMs"),
		20.0f,
		TEXT("Dynamic slack: safety ceiling on the target in milliseconds, applied last. Needed because the reachable cap does not bound the ")
		TEXT("target by itself: the reachable slack rises as the target rises, until the game thread reaches the limit of how far ahead it may run."),
		ECVF_RenderThreadSafe
	);

	TAutoConsoleVariable<float> CVarFramePacingMaxPeriod(
		TEXT("r.FramePacing.MaxPeriod"),
		100.0f,
		TEXT("Ceiling on the commanded frame period, in milliseconds. Bounds how long a single frame can be made to wait."),
		ECVF_RenderThreadSafe
	);

	TAutoConsoleVariable<float> CVarFramePacingPeriodRiseRate(
		TEXT("r.FramePacing.PeriodRiseRate"),
		0.125f,
		TEXT("Fraction of the gap the commanded period closes per frame when the measured period (the slowest stage's recurrence) rises. ")
		TEXT("One estimate is kept across all stages. Falls are taken immediately: a pipeline that got faster must not keep being paced to its old ")
		TEXT("cost, whereas noise upward is the direction that caps the frame rate, so it is approached slowly. 1 disables the asymmetry. ")
		TEXT("When the display is the slowest stage its period is taken at once in either direction, since it is set rather than measured."),
		ECVF_RenderThreadSafe
	);

	TAutoConsoleVariable<bool> CVarFramePacingDeltaTime(
		TEXT("r.FramePacing.DeltaTime"),
		true,
		TEXT("When the frame pacer drives the frame, game delta time is the step between consecutive frame deadlines rather than the wall-clock ")
		TEXT("time between frame starts, with any jump beyond the frame period (a missed deadline) repaid over several frames."),
		ECVF_RenderThreadSafe
	);

	TAutoConsoleVariable<float> CVarFramePacingDeltaTimeRepayTime(
		TEXT("r.FramePacing.DeltaTime.RepayTimeMs"),
		50.0f,
		TEXT("Time constant, in milliseconds, for repaying the gap between game time and the frame deadlines."),
		ECVF_RenderThreadSafe
	);

	TAutoConsoleVariable<float> CVarFramePacingDeltaTimeMaxRepayRate(
		TEXT("r.FramePacing.DeltaTime.MaxRepayRate"),
		0.1f,
		TEXT("Largest fraction of the frame period added to or taken from one frame's delta time while repaying that gap."),
		ECVF_RenderThreadSafe
	);

	TAutoConsoleVariable<float> CVarFramePacingDeltaTimeDeadband(
		TEXT("r.FramePacing.DeltaTime.DeadbandMs"),
		0.5f,
		TEXT("A gap below this many milliseconds is not repaid. Covers the jitter of deadlines placed from observed flips (vsync on)."),
		ECVF_RenderThreadSafe
	);

#if UE_FRAME_PACING_EXTRA_LOGS
	TAutoConsoleVariable<bool> CVarFramePacingLogStages(
		TEXT("r.FramePacing.LogStages"),
		false,
		TEXT("Diagnostic. Writes one line per frame to the debug output giving each stage's recurrence, ")
		TEXT("occupancy and slack, plus which stage is currently the slowest. Also writes one line per frame measured by dynamic slack ")
		TEXT("(see FDynamicSlack)."),
		ECVF_RenderThreadSafe
	);

	TAutoConsoleVariable<bool> CVarFramePacingInsightsAnchorBookmarks(
		TEXT("r.FramePacing.Insights.AnchorBookmarks"),
		false,
		TEXT("Diagnostic. Outputs Unreal Insights bookmarks for the anchor points used for frame pacing."),
		ECVF_RenderThreadSafe
	);
#endif

	FEvent& GetPacingEvent()
	{
		static FEventRef Event{ EEventMode::AutoReset };
		return *Event.Get();
	}

	void Wait(const FTimespan& Timeout)
	{
		GetPacingEvent().Wait(Timeout, /* bIgnoreThreadIdleStats */ true);
	}

	// A point in time that frame pacing uses to extrapolate future frame starts. Times are FPlatformTime::Cycles64().
	struct FPacingAnchor
	{
		// When the frame's image was flipped to the display: the start of its swapchain node.
		uint64 AnchorStart = 0;
		uint64 FrameNumber = 0;

		// The pacer's filtered frame period, in cycles. It is the display's refresh period when the display is the slowest stage.
		uint64 Period = 0;

		// The work on the frame's critical path from its root to the flip, not counting the flip node itself.
		uint64 LeadWork = 0;

		// The idle gaps between consecutive nodes on that path, summed (an overlap counts as a zero gap).
		uint64 Slack = 0;

		// When the last work on the critical path before the flip finished, never after AnchorStart. AnchorStart - WorkEnd is the final gap
		// counted in Slack: the idle time between that work and the flip.
		uint64 WorkEnd = 0;

		// The anchor frame's flips were timed from its deadline: AnchorStart is that deadline unless the frame was late.
		bool bDeadlineFlips = false;
	};

	// The deadlines and plans given to recent frames, so a frame can follow the one before it, and dynamic slack can measure a frame
	// against its plan. Times are FPlatformTime::Cycles64(). Game thread only, like GLastReadPacingAnchor.
	struct FIssuedDeadline
	{
		uint64 FrameCounter = MAX_uint64;
		int64  Deadline = 0;

		// Running total of how far deadlines have been moved off a chain of one period per frame, up to and including this one.
		int64  Shift = 0;

		// The target slack the frame was placed with, in cycles.
		int64  TargetSlack = 0;

		// When the frame was told to start.
		int64  TargetStart = 0;

		// When the game thread was ready to start the frame: its first request for a target.
		int64  ReadyTime = 0;
	};
	FIssuedDeadline GIssuedDeadlines[UE::Tasks::Timing::FrameRingDepth];

	std::atomic<TOptional<FPacingAnchor>*> GNextPacingAnchor;
	TOptional<FPacingAnchor> GLastReadPacingAnchor;

	static int64 MsToCycles(double Ms)
	{
		return int64((Ms / 1000.0) / FPlatformTime::GetSecondsPerCycle64());
	}

#if UE_FRAME_PACING_EXTRA_LOGS
	static double CyclesToMs(int64 Cycles)
	{
		return double(Cycles) * FPlatformTime::GetSecondsPerCycle64() * 1000.0;
	}
#endif

	// Dynamic slack (r.FramePacing.Slack.Target < 0): the target slack is learned from how much slack recent frames needed.
	//
	// Each frame given a deadline is measured against its plan once its flip is known. The plan was to start the frame at TargetStart
	// and finish its work at PlannedFinish = Deadline - TargetSlack.
	//  - Overrun: how much later than planned the work finished (negative if earlier).
	//  - SlackConsumed: how much of the target the frame used up: how late it started, plus how much longer its work ran than planned.
	//    This is the overrun less IdleWaits, the idle gaps on the frame's critical path before its work finished (all of the anchor's
	//    Slack except the final gap to the flip). They do not count: they are waits on something off the path, so a later start would
	//    have shrunk them rather than delayed the work.
	//  - UnusualOverrun: how much later than usual (TypicalOverrun) the work finished. This catches stalls that the critical path shows as
	//    idle gaps rather than work, such as a thread busy with another frame's work.
	//  - Needed: the larger of SlackConsumed and UnusualOverrun, the slack this frame needed. Once TypicalOverrun is known, that is
	//    SlackConsumed plus however much IdleWaits exceeded TypicalOverrun: idle gaps count only beyond the usual overrun. Before that,
	//    Needed is SlackConsumed floored at 0.
	//  - SlackIfUnpaced: the slack the frame would have had if it started as soon as the game thread was ready (ReadyTime) instead of at
	//    TargetStart, i.e. TargetSlack + (TargetStart - ReadyTime). Starting frames earlier makes the game thread ready earlier, so this
	//    rises with the target, up to the limit on how far ahead the game thread may run.
	//
	// Over the frames of the last r.FramePacing.Slack.WindowMs:
	//    Estimate  = the r.FramePacing.Slack.Percentile of Needed + LatchLead
	//    Reachable = the median SlackIfUnpaced, at least 0
	//    Target    = min(Estimate + r.FramePacing.Slack.MarginMs, Reachable), floored at r.FramePacing.Slack.MinMs, capped at r.FramePacing.Slack.MaxMs
	// A target above Reachable cannot be delivered: the frame starts as soon as the game thread is ready, which is later than planned. That
	// late start would count as slack consumed and push the estimate up further; capping the target at Reachable breaks this loop.
	//
	// LatchLead: with vsync on, the display takes the image a little before the flip is reported. A frame that finished before its deadline
	// but still missed its flip shows the display took the image at least (Deadline - WorkEnd) before the flip it missed, which was due at
	// the deadline. The largest such lead of the last LatchMemoryMs is part of the estimate.
	//
	// Game thread only, like GIssuedDeadlines.
	class FDynamicSlack
	{
	public:
		// Records a frame given a deadline, once its flip is known, and updates the estimate.
		void AddFrame(FPacingAnchor const& Anchor, FIssuedDeadline const& Issued);

		// The target slack for the next frames, in cycles. Until the window first reaches MinFrames frames, it is the margin, still limited
		// by MinMs and MaxMs. If the window later drops below MinFrames, the last Estimate and Reachable are reused. MarginMs, MinMs and
		// MaxMs are read on every call. MaxMs is applied last, so it wins if MinMs > MaxMs (which FMath::Clamp would not do).
		int64 GetTarget() const
		{
			const int64 Margin   = MsToCycles(FMath::Max(CVarFramePacingSlackMargin.GetValueOnAnyThread(), 0.0f));
			const int64 MinSlack = MsToCycles(FMath::Max(CVarFramePacingSlackMin.GetValueOnAnyThread(), 0.0f));
			const int64 MaxSlack = MsToCycles(FMath::Max(CVarFramePacingSlackMax.GetValueOnAnyThread(), 0.0f));

			const int64 Target = Estimate.IsSet() ? FMath::Min(*Estimate + Margin, Reachable) : Margin;
			return FMath::Min(FMath::Max(Target, MinSlack), MaxSlack);
		}

	private:
		// No estimate is made from fewer frames than this.
		static constexpr int32 MinFrames = 30;

		// TypicalOverrun = the TypicalOverrunPercentile of Overrun among the frames that flipped in the last TypicalOverrunMs, or the newest
		// MinTypicalFrames frames if that is more. It is short so that it follows a change of target: raising the target makes frames start
		// earlier, but when idle gaps on the critical path soak up the earlier start, the work still finishes at the same time, so every
		// frame's overrun rises by the change. TypicalOverrun catches up within a fraction of a second, so UnusualOverrun does not take that
		// shift for a stall. Likewise a pattern that hits more than 1 - TypicalOverrunPercentile of the frames, such as frames missing every
		// second flip because the GPU cannot keep up (which no slack fixes), moves TypicalOverrun, so UnusualOverrun does not flag it.
		static constexpr double TypicalOverrunMs         = 1000.0;
		static constexpr double TypicalOverrunPercentile = 0.8;
		static constexpr int32  MinTypicalFrames         = 9;

		// When more than this fraction of the frames TypicalOverrun is taken from missed their flip, misses are a steady pattern rather than
		// hitches, and say nothing about the latch lead. Equal to 1 - TypicalOverrunPercentile, since a pattern hitting more frames than that
		// also moves TypicalOverrun.
		static constexpr double SteadyMissFraction = 1.0 - TypicalOverrunPercentile;

		// A frame missed its flip if it flipped more than this fraction of the pacing period (FPacingAnchor::Period) after its deadline.
		// When the display sets the period, that means it missed a refresh. Coarser than LateToleranceMs, which stat unit uses to count
		// late frames.
		static constexpr double MissedFlipPeriods = 0.5;

		// Latch observations are kept this long whatever the window: the latch lead belongs to the display rather than the workload, and only
		// a miss reveals it, so forgetting it would cost another miss to relearn. Each is clamped to MaxLatchLeadPeriods of the pacing period.
		// A real latch lead is far shorter, so the clamp only limits how much a miss with another cause (one the checks in AddFrame let through,
		// such as a display mode change) can add to the estimate.
		static constexpr double LatchMemoryMs       = 60000.0;
		static constexpr double MaxLatchLeadPeriods = 0.25;

		struct FFrame
		{
			int64 FlipTime       = 0;
			int64 Needed         = 0;
			int64 SlackIfUnpaced = 0;
			int64 Overrun        = 0;
			bool  bMissedFlip    = false;
		};

		struct FLatchObservation
		{
			int64 FlipTime = 0;
			int64 Lead     = 0;
		};

		void UpdateEstimate();

		// The value Fraction of the way through Sorted, which is in ascending order (the index rounded down).
		static int64 Percentile(TArray<int64> const& Sorted, double Fraction)
		{
			return Sorted[int32(Fraction * double(Sorted.Num() - 1))];
		}

		// Insert into, or remove from, an array kept in ascending order: a binary search, then a shift of the values after that point.
		// RemoveSorted expects Value to be in Sorted.
		static void InsertSorted(TArray<int64>& Sorted, int64 Value)
		{
			Sorted.Insert(Value, Algo::UpperBound(Sorted, Value));
		}
		static void RemoveSorted(TArray<int64>& Sorted, int64 Value)
		{
			const int32 Index = Algo::LowerBound(Sorted, Value);
			checkSlow(Sorted.IsValidIndex(Index) && Sorted[Index] == Value);
			Sorted.RemoveAt(Index, EAllowShrinking::No);
		}

		// Oldest first.
		TRingBuffer<FFrame> Frames;
		TRingBuffer<FLatchObservation> Latches;
		TArray<int64> Scratch;

		// The Needed and SlackIfUnpaced of the frames in Frames, each in ascending order. They are updated as frames enter and leave the
		// window, so their percentiles are read directly instead of sorting the whole window every frame.
		TArray<int64> SortedNeeded;
		TArray<int64> SortedSlackIfUnpaced;

		// The previous frame recorded missed its flip, so a miss now may only be queued behind it.
		bool bPreviousMissedFlip = false;

		// Misses are a steady pattern (see SteadyMissFraction). Computed by the previous UpdateEstimate, so AddFrame judges each frame by
		// the frames before it.
		bool bSteadyMisses = false;

		// Unset until enough frames have been seen.
		TOptional<int64> TypicalOverrun;
		TOptional<int64> Estimate;
		int64 Reachable = 0;

		// Part of the estimate, kept for the log.
		int64 LatchLead = 0;
	};
	FDynamicSlack GDynamicSlack;

	void FDynamicSlack::AddFrame(FPacingAnchor const& Anchor, FIssuedDeadline const& Issued)
	{
		const int64 FlipTime = int64(Anchor.AnchorStart);
		const int64 WorkEnd  = int64(Anchor.WorkEnd);
		const double Period  = double(Anchor.Period);

		const int64 Lateness       = FlipTime - Issued.Deadline;
		const int64 PlannedFinish  = Issued.Deadline - Issued.TargetSlack;
		const int64 Overrun        = WorkEnd - PlannedFinish;
		const int64 IdleWaits      = int64(Anchor.Slack) - (FlipTime - WorkEnd);   // Slack less its final gap, to the flip
		const int64 SlackConsumed  = Overrun - IdleWaits;
		const int64 UnusualOverrun = TypicalOverrun.IsSet() ? Overrun - *TypicalOverrun : 0;
		const int64 Needed         = FMath::Max(SlackConsumed, UnusualOverrun);
		const int64 PlannedWait    = Issued.TargetStart - Issued.ReadyTime;
		const int64 SlackIfUnpaced = Issued.TargetSlack + PlannedWait;
		const bool  bMissedFlip    = Anchor.Period > 0 && Lateness > int64(MissedFlipPeriods * Period);

		// A latch observation: a frame that missed its flip although its work finished before the deadline. Only a first miss counts (frames
		// queued behind a miss flip late too), only while misses are not a steady pattern, and only from a frame that finished at least as late
		// as usual (one that finished early and still missed was held up by something else, such as a display mode change).
		const int64 FinishLead              = Issued.Deadline - WorkEnd;
		const bool  bFirstMiss              = bMissedFlip && !bPreviousMissedFlip && !bSteadyMisses;
		const bool  bFinishedBeforeDeadline = FinishLead > 0;
		const bool  bFinishedAsLateAsUsual  = TypicalOverrun.IsSet() && Overrun >= *TypicalOverrun;
		if (bFirstMiss && bFinishedBeforeDeadline && bFinishedAsLateAsUsual)
		{
			Latches.Add({ FlipTime, FMath::Min(FinishLead, int64(MaxLatchLeadPeriods * Period)) });
		}
		bPreviousMissedFlip = bMissedFlip;

		Frames.Add({ FlipTime, Needed, SlackIfUnpaced, Overrun, bMissedFlip });
		InsertSorted(SortedNeeded, Needed);
		InsertSorted(SortedSlackIfUnpaced, SlackIfUnpaced);
		const int64 WindowStart = FlipTime - MsToCycles(FMath::Max(CVarFramePacingSlackWindow.GetValueOnAnyThread(), 1.0f));

		// The window always keeps the frame just added, so Frames is never empty here.
		while (Frames.First().FlipTime < WindowStart)
		{
			RemoveSorted(SortedNeeded, Frames.First().Needed);
			RemoveSorted(SortedSlackIfUnpaced, Frames.First().SlackIfUnpaced);
			Frames.PopFront();
		}
		const int64 LatchMemoryStart = FlipTime - MsToCycles(LatchMemoryMs);
		while (!Latches.IsEmpty() && Latches.First().FlipTime < LatchMemoryStart)
		{
			Latches.PopFront();
		}

		if (Frames.Num() >= MinFrames)
		{
			UpdateEstimate();
		}

	#if UE_FRAME_PACING_EXTRA_LOGS
		if (CVarFramePacingLogStages.GetValueOnAnyThread())
		{
			// F: the frame number. The rest are in milliseconds. Given: the target slack the frame was placed with. Late: how long after its
			// deadline it flipped. Overrun, Unusual (UnusualOverrun), Needed: as above. Consumed: SlackConsumed. Unpaced: SlackIfUnpaced.
			// Wait: how long the game thread was planned to wait for the frame's start (negative: it was ready only after the planned start).
			// Unusual is measured against Typical as it was before this frame. Typical (TypicalOverrun), Latch (LatchLead), Estimate and
			// Reachable are the latest values (updated by this frame unless the window holds fewer than MinFrames frames), and print 0 until
			// enough frames have been seen. Next: the target dynamic slack would give (GetTarget()), printed but not used when
			// r.FramePacing.Slack.Target >= 0.
			UE_LOGF(LogFramePacing, Display, "[FramePacing] Slack F: %6llu Given: %6.2f Late: %6.2f Overrun: %6.2f Consumed: %6.2f Unusual: %6.2f Needed: %6.2f Unpaced: %6.2f Wait: %6.2f Typical: %6.2f Latch: %6.2f Estimate: %6.2f Reachable: %6.2f Next: %6.2f",
				Anchor.FrameNumber, CyclesToMs(Issued.TargetSlack), CyclesToMs(Lateness), CyclesToMs(Overrun), CyclesToMs(SlackConsumed),
				CyclesToMs(UnusualOverrun), CyclesToMs(Needed), CyclesToMs(SlackIfUnpaced), CyclesToMs(PlannedWait), CyclesToMs(TypicalOverrun.Get(0)),
				CyclesToMs(LatchLead), CyclesToMs(Estimate.Get(0)), CyclesToMs(Reachable), CyclesToMs(GetTarget()));
		}
	#endif
	}

	void FDynamicSlack::UpdateEstimate()
	{
		const int64 NeededAtPercentile = Percentile(SortedNeeded, FMath::Clamp(CVarFramePacingSlackPercentile.GetValueOnAnyThread(), 0.0f, 1.0f));

		// The median (the upper of the two middle values for an even count), so a game thread hitch that delays one frame's start does
		// not lower it.
		Reachable = FMath::Max<int64>(SortedSlackIfUnpaced[SortedSlackIfUnpaced.Num() / 2], 0);

		// TypicalOverrun, used to judge the frames that follow: from the frames of the last TypicalOverrunMs, and at least MinTypicalFrames.
		const int64 TypicalStart = Frames.Last().FlipTime - MsToCycles(TypicalOverrunMs);
		Scratch.Reset();
		int32 NumMissed = 0;
		for (int32 At = Frames.Num() - 1; At >= 0 && (Frames[At].FlipTime >= TypicalStart || Scratch.Num() < MinTypicalFrames); --At)
		{
			Scratch.Add(Frames[At].Overrun);
			NumMissed += Frames[At].bMissedFlip ? 1 : 0;
		}
		bSteadyMisses  = double(NumMissed) > SteadyMissFraction * double(Scratch.Num());

		// Scratch holds only a short part of the window (TypicalOverrunMs, or MinTypicalFrames frames), so sorting it each time is cheap.
		Algo::Sort(Scratch);
		TypicalOverrun = Percentile(Scratch, TypicalOverrunPercentile);

		LatchLead = 0;
		for (FLatchObservation const& Latch : Latches)
		{
			LatchLead = FMath::Max(LatchLead, Latch.Lead);
		}

		Estimate = NeededAtPercentile + LatchLead;
	}

	void PublishPacingAnchor(TOptional<FPacingAnchor> Anchor)
	{
		TOptional<FPacingAnchor>* NewValue = new TOptional<FPacingAnchor>(Anchor);
		if (TOptional<FPacingAnchor>* OldValue = GNextPacingAnchor.exchange(NewValue, std::memory_order_release))
		{
			delete OldValue;
		}

		GetPacingEvent().Trigger();
	}

	TOptional<FPacingAnchor> ReadPacingAnchor()
	{
		TOptional<FPacingAnchor>* NewValue = GNextPacingAnchor.exchange(nullptr, std::memory_order_acquire);
		if (NewValue)
		{
			// Runs once per new anchor, even though GetPacingTarget calls this several times per frame. Only a frame GetPacingTarget gave
			// a deadline has a plan to measure against. Recorded with a fixed target too, so switching to dynamic slack starts from recent
			// frames. A frame whose anchor was replaced by a newer one before this read is not recorded.
			if (NewValue->IsSet())
			{
				FPacingAnchor const& Anchor = NewValue->GetValue();
				FIssuedDeadline const& Issued = GIssuedDeadlines[Anchor.FrameNumber % UE::Tasks::Timing::FrameRingDepth];
				if (Issued.FrameCounter == Anchor.FrameNumber)
				{
					GDynamicSlack.AddFrame(Anchor, Issued);
				}
			}

			GLastReadPacingAnchor = *NewValue;
			delete NewValue;
		}

		return GLastReadPacingAnchor;
	}

	TOptional<FPacingTarget> GetPacingTarget(uint64 FrameCounter)
	{
		TOptional<FPacingAnchor> Anchor = ReadPacingAnchor();

		// Written here because stat unit reads it on this thread; zeroed rather than frozen when there is no anchor.
		GSlackTime = Anchor.IsSet() ? Anchor->Slack : 0;

		if (!Anchor.IsSet() || GetMode() != EMode::Enabled)
		{
			return NullOpt;
		}

		const int64 FramesAhead = int64(FrameCounter) - int64(Anchor->FrameNumber);
		if (FramesAhead <= 0)
		{
			return NullOpt;
		}

		const float SlackTargetMs = CVarFramePacingSlackTarget.GetValueOnAnyThread();
		const int64 TargetSlack   = SlackTargetMs >= 0.0f ? MsToCycles(SlackTargetMs) : GDynamicSlack.GetTarget();
		const int64 Period = int64(Anchor->Period);

		// Placed straight from the anchor by default, which suits flips observed on the display: they carry its phase.
		int64 Deadline = int64(Anchor->AnchorStart) + FramesAhead * Period;
		int64 Shift = 0;

		FIssuedDeadline const& Previous = GIssuedDeadlines[(FrameCounter - 1) % UE::Tasks::Timing::FrameRingDepth];
		FIssuedDeadline const& Anchored = GIssuedDeadlines[Anchor->FrameNumber % UE::Tasks::Timing::FrameRingDepth];

		if (Previous.FrameCounter == FrameCounter - 1)
		{
			const int64 Chained = Previous.Deadline + Period;

			// A frame timed from its own deadline reports that deadline back unless it was late, so it carries no phase. Placing frames from it
			// would make each depend only on the frame FramesAhead before it, splitting them into that many chains that never correct each other.
			// Follow the previous frame instead, pushed back by any lateness of the anchor's frame not already absorbed since its deadline was given.
			if (Anchor->bDeadlineFlips && Anchored.FrameCounter == Anchor->FrameNumber)
			{
				const int64 Lateness = int64(Anchor->AnchorStart) - Anchored.Deadline;
				Deadline = Chained + FMath::Max<int64>(Lateness - (Previous.Shift - Anchored.Shift), 0);
			}

			Shift = Previous.Shift + (Deadline - Chained);
		}

		// Rewritten by each call for the same frame, so it ends up holding the deadline and plan the frame was given; ReadyTime is kept from
		// the first call.
		FIssuedDeadline& Issued = GIssuedDeadlines[FrameCounter % UE::Tasks::Timing::FrameRingDepth];
		const int64 TargetStart = Deadline - int64(Anchor->LeadWork) - TargetSlack;
		const int64 ReadyTime   = Issued.FrameCounter == FrameCounter ? Issued.ReadyTime : int64(FPlatformTime::Cycles64());
		Issued = {
			.FrameCounter = FrameCounter,
			.Deadline     = Deadline,
			.Shift        = Shift,
			.TargetSlack  = TargetSlack,
			.TargetStart  = TargetStart,
			.ReadyTime    = ReadyTime,
		};

		FPacingTarget Target;
		Target.TargetStart = TargetStart;
		Target.Deadline = Deadline;
		Target.Period = Anchor->Period;

	#if UE_FRAME_PACING_EXTRA_LOGS
		Target.FrameCounter = FrameCounter;
		Target.AnchorFrame = Anchor->FrameNumber;
	#endif

		return Target;
	}

	double ComputeDeltaTime(uint64 FrameCounter, const FPacingTarget* Target, double WallClockDelta)
	{
		static uint64 PrevFrame = MAX_uint64;
		static int64  PrevDeadline = 0;

		// How far game time trails the deadlines, in seconds.
		static double Debt = 0.0;

		double Delta = WallClockDelta;

		if (Target && Target->Period > 0 && PrevFrame == FrameCounter - 1 && CVarFramePacingDeltaTime.GetValueOnAnyThread())
		{
			const double SecondsPerCycle = FPlatformTime::GetSecondsPerCycle64();
			const double Period = double(Target->Period) * SecondsPerCycle;

			Debt += double(Target->Deadline - PrevDeadline) * SecondsPerCycle - Period;
			Delta = Period;

			// Too far off to repay smoothly: a hitch passes through at once, as it would with the wall clock, and game time that ran ahead is forgiven.
			// Half a period past a whole number, so a vsync-on miss of whole refreshes lands clearly on one side.
			if (FMath::Abs(Debt) > FMath::Max(0.05, 3.5 * Period))
			{
				Delta += FMath::Max(Debt, 0.0);
				Debt = 0.0;
			}

			const double RepayTime = FMath::Max(CVarFramePacingDeltaTimeRepayTime.GetValueOnAnyThread(), 0.001f) / 1000.0;
			const double MaxRepay  = FMath::Clamp(CVarFramePacingDeltaTimeMaxRepayRate.GetValueOnAnyThread(), 0.0f, 0.5f) * Period;
			const double Deadband  = FMath::Max(CVarFramePacingDeltaTimeDeadband.GetValueOnAnyThread(), 0.0f) / 1000.0;

			const double Excess = FMath::Sign(Debt) * FMath::Max(FMath::Abs(Debt) - Deadband, 0.0);
			const double Repay  = FMath::Clamp(Excess * (1.0 - FMath::Exp(-Period / RepayTime)), -MaxRepay, MaxRepay);

			Debt  -= Repay;
			Delta += Repay;
		}
		else
		{
			Debt = 0.0;
		}

		PrevFrame    = Target ? FrameCounter : MAX_uint64;
		PrevDeadline = Target ? Target->Deadline : 0;

		// Jitter compares each frame's delta, paced or not, with the interval between its flip and the previous one, once both have been displayed.
		struct FFrameDelta
		{
			uint64 FrameCounter = MAX_uint64;
			double Delta = 0.0;
		};
		static FFrameDelta Deltas[UE::Tasks::Timing::FrameRingDepth];
		static TOptional<FPacingAnchor> PrevAnchor;

		Deltas[FrameCounter % UE::Tasks::Timing::FrameRingDepth] = { FrameCounter, Delta };

		const TOptional<FPacingAnchor>& Anchor = GLastReadPacingAnchor;
		if (!Anchor.IsSet())
		{
			GJitterTime = 0.0;
		}
		else if (PrevAnchor.IsSet() && Anchor->FrameNumber == PrevAnchor->FrameNumber + 1)
		{
			const FFrameDelta& Displayed = Deltas[Anchor->FrameNumber % UE::Tasks::Timing::FrameRingDepth];
			if (Displayed.FrameCounter == Anchor->FrameNumber)
			{
				GJitterTime = Displayed.Delta - double(int64(Anchor->AnchorStart - PrevAnchor->AnchorStart)) * FPlatformTime::GetSecondsPerCycle64();
			}
		}
		PrevAnchor = Anchor;

		return Delta;
	}

	void CloseFrame(uint64 FrameSerial, bool bDeadlineFlips, TOptional<uint64> Deadline)
	{
		struct
		{
			UE::Tasks::Timing::FDecodedFrame DecodedFrame;
			UE::Tasks::Timing::FStagePeriods Periods;
			int64 FilteredPeriod = 0;
			int64 PreviousPeriod = 0;
		} static State;

		TRACE_CPUPROFILER_EVENT_SCOPE(FramePacerWalk);

		using namespace UE::Tasks::Timing;

		const double CyclesPerSecond = 1.0 / FPlatformTime::GetSecondsPerCycle64();
		const int64  MaxPeriod       = int64((CVarFramePacingMaxPeriod.GetValueOnAnyThread() / 1000.0) / FPlatformTime::GetSecondsPerCycle64());
		const float  PeriodRiseRate  = FMath::Clamp(CVarFramePacingPeriodRiseRate.GetValueOnAnyThread(), 0.0f, 1.0f);

		if (GetMode() == EMode::Disabled)
		{
			State.FilteredPeriod = 0;
			PublishPacingAnchor(NullOpt);
			return;
		}

		FDecodedFrame& DecodedFrame = State.DecodedFrame;
		if (!DecodeFrame(FrameSerial, DecodedFrame) || !DecodedFrame.bComplete)
		{
			return;
		}

		FStagePeriods& Periods = State.Periods;
		if (!ensureMsgf(ComputeStagePeriods(DecodedFrame, Periods)
			, TEXT("Failed to compute timing frame stage critical paths (frame serial: %llu)."), FrameSerial))
		{
			return;
		}

		FStage const& Slowest = Periods.Stages[Periods.Slowest];

		int64& FilteredPeriod = State.FilteredPeriod;

		// A frame without a flip has no Present stage to bound the period, so it leaves the estimate alone.
		if (Periods.FrameSink != INDEX_NONE)
		{
			// Clamped so a single long hitch cannot skew the filter below.
			const int64 Period = FMath::Min<uint64>(Slowest.Recurrence, uint64(MaxPeriod));

			if (FilteredPeriod <= 0 || GetStageKind(Slowest.Id) == EStageKind::Present)
			{
				// The display's period comes from its refresh rate or the frame rate cap rather than from noisy work, so it is taken as is.
				FilteredPeriod = Period;
			}
			else
			{
				// Period falls are taken immediately so the frame rate is never held back; rises slowly, and only towards the lesser of this frame
				// and the last, so one noisy or hitched frame cannot cap it.
				const int64 Step = int64(double(FMath::Min(Period, State.PreviousPeriod) - FilteredPeriod) * double(PeriodRiseRate));
				FilteredPeriod = FMath::Min(FilteredPeriod + FMath::Max<int64>(Step, 1), Period);
			}

			State.PreviousPeriod = Period;
		}

		if (Periods.FrameSink != INDEX_NONE && ensureMsgf(Periods.FramePath.Result == ECriticalPathResult::Walked
			, TEXT("Failed to find critical path between root and swapchain nodes (frame serial: %llu, %s)")
			, FrameSerial, LexToString(Periods.FramePath.Result)))
		{
			// FramePath.Work includes the anchor node's duration; lead work stops at the anchor's start.
			uint64 SinkNodeDuration = DecodedFrame.EndCycles[Periods.FrameSink] - DecodedFrame.StartCycles[Periods.FrameSink];

			// The end of the node before the flip on the critical path (Path.Last(1)). The path counts a node that overlaps the flip as a zero
			// gap, so it is taken as ending at the flip. A path of just the flip node has no work before it, so no final gap either.
			const uint64 SinkStart = DecodedFrame.StartCycles[Periods.FrameSink];
			const uint64 WorkEnd   = Periods.FramePath.Path.Num() > 1 ? FMath::Min(DecodedFrame.EndCycles[Periods.FramePath.Path.Last(1)], SinkStart) : SinkStart;

			const FPacingAnchor Anchor
			{
				.AnchorStart = SinkStart,
				.FrameNumber = DecodedFrame.FrameSerial - 1,
				.Period      = uint64(FilteredPeriod),
				.LeadWork    = Periods.FramePath.Work - SinkNodeDuration,
				.Slack       = Periods.FramePath.Slack,
				.WorkEnd     = WorkEnd,
				.bDeadlineFlips = bDeadlineFlips,
			};

			// Counted here, for every frame: the game thread reads only the newest anchor, so it does not see them all.
			if (Deadline.IsSet() && int64(Anchor.AnchorStart) - int64(*Deadline) > MsToCycles(LateToleranceMs))
			{
				GLateFrames.fetch_add(1, std::memory_order_relaxed);
			}

		#if UE_FRAME_PACING_EXTRA_LOGS
			if (CVarFramePacingInsightsAnchorBookmarks.GetValueOnAnyThread())
			{
				TRACE_BOOKMARK_CYCLES(Anchor.AnchorStart, TEXT("A: %llu, LS: %.2f, LW: %.2f, P: %.2f")
					, Anchor.FrameNumber
					, double(Periods.FramePath.Slack * 1000) / CyclesPerSecond
					, double(Periods.FramePath.Work * 1000) / CyclesPerSecond
					, double(Anchor.Period * 1000) / CyclesPerSecond
				);
			}
		#endif

			// Before the trace: the consumer is waiting on the target, not on the diagnostics.
			PublishPacingAnchor(Anchor);

			UE::Tasks::Timing::EmitFramePacingTrace(DecodedFrame, Periods.FramePath);
		}
		else
		{
			// No swapchain node: there were no flips this frame.
			PublishPacingAnchor(NullOpt);
		}

	#if UE_FRAME_PACING_EXTRA_LOGS
		if (CVarFramePacingLogStages.GetValueOnAnyThread())
		{
			FString Output = FString::Printf(TEXT("F: %6llu"), FrameSerial - 1);
			for (FStage const& Current : Periods.Stages)
			{
				Output += FString::Printf(TEXT(" ## %s: R: %6.2f, O:%6.2f, S: %6.2f")
					, GetStageName(Current.Id)
					, double(Current.Recurrence * 1000) / CyclesPerSecond
					, double(Current.Occupancy  * 1000) / CyclesPerSecond
					, double(Current.Slack      * 1000) / CyclesPerSecond
				);
			}

			UE_LOGF(LogFramePacing, Display, "%ls -- S: %ls -- P: %6.2f", *Output, GetStageName(Slowest.Id), double(FilteredPeriod * 1000) / CyclesPerSecond);

			// Logged here, once every thread has finished the frame: the game thread's self-check decodes it mid-write, so its counts read low.
			if ((FrameSerial % 300) == 0)
			{
				UE_LOGF(LogFramePacing, Display, "[FramePacing] frame %llu complete: %d nodes / %d edges | Launch %u StartExisting %u EndTop %u Instant %u InstantNew %u",
					FrameSerial - 1, DecodedFrame.NumNodes(), DecodedFrame.EdgeSources.Num(),
					DecodedFrame.OpCounts[uint32(EOp::Launch)], DecodedFrame.OpCounts[uint32(EOp::StartExisting)], DecodedFrame.OpCounts[uint32(EOp::EndTop)],
					DecodedFrame.OpCounts[uint32(EOp::Instant)], DecodedFrame.OpCounts[uint32(EOp::InstantNew)]);
			}
		}
	#endif

		UE::Tasks::Timing::VerifyFrameClosure(DecodedFrame);
	}

#if UE_FRAME_PACING_EXTRA_LOGS

	void FPacingTarget::EmitPacingBookmarks() const
	{
		if (CVarFramePacingInsightsAnchorBookmarks.GetValueOnAnyThread())
		{
			static int32 Counter = 0;
			if ((++Counter % 10) != 0)
			{
				return;
			}

			const double CyclesPerSecond = 1.0 / FPlatformTime::GetSecondsPerCycle64();

			TRACE_BOOKMARK_CYCLES(Deadline, TEXT("Deadline - C: %llu, A: %llu, P: %.2f")
				, FrameCounter
				, AnchorFrame
				, double(Period * 1000) / CyclesPerSecond
			);

			TRACE_BOOKMARK_CYCLES(TargetStart, TEXT("Target - C: %llu, A: %llu, P: %.2f")
				, FrameCounter
				, AnchorFrame
				, double(Period * 1000) / CyclesPerSecond
			);
		}
	}

#endif // UE_FRAME_PACING_EXTRA_LOGS
}

#endif // UE_TASK_TIMING_ENABLE

namespace UE::FramePacing
{
	int32 ReadCvarWithOverride(EPacingCvar Cvar)
	{
	#if UE_TASK_TIMING_ENABLE
		// The pacer, rather than these syncs, decides when each frame starts, so it wants them as loose as they go.
		if (GetMode() == EMode::Enabled)
		{
			switch (Cvar)
			{
			case EPacingCvar::GTSyncType:         return -2;   // the game thread may run furthest ahead of the RHI thread
			case EPacingCvar::FinishCurrentFrame: return -1;   // no wait for the GPU when presenting
			case EPacingCvar::OneFrameThreadLag:  return 1;    // the render thread may lag a frame behind the game thread
			}
		}
	#endif

		// Each cvar is found by name on its first read: they are defined in other modules (RenderCore, Core). GetValueOnAnyThread gives
		// the game thread's value on the game thread and the render thread's copy elsewhere, as the code that read them directly did.
		switch (Cvar)
		{
		case EPacingCvar::GTSyncType:
		{
			static TConsoleVariableData<int32>* const Value = IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.GTSyncType"));
			return Value->GetValueOnAnyThread();
		}
		case EPacingCvar::FinishCurrentFrame:
		{
			static TConsoleVariableData<int32>* const Value = IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.FinishCurrentFrame"));
			return Value->GetValueOnAnyThread();
		}
		case EPacingCvar::OneFrameThreadLag:
		{
			static TConsoleVariableData<int32>* const Value = IConsoleManager::Get().FindTConsoleVariableDataInt(TEXT("r.OneFrameThreadLag"));
			return Value->GetValueOnAnyThread();
		}
		}

		checkNoEntry();
		return 0;
	}
}
