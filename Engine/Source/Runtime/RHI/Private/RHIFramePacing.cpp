// Copyright Epic Games, Inc. All Rights Reserved.

#include "RHIFramePacing.h"
#include "ProfilingDebugging/MiscTrace.h"

#if UE_TASK_TIMING_ENABLE

namespace UE::FramePacing
{
	DEFINE_LOG_CATEGORY_STATIC(LogFramePacing, Display, All);

	uint64 GSlackTime = 0;
	double GJitterTime = 0.0;
	std::atomic<bool> GInputLatencyFromFrameTiming = false;

	enum class EMode
	{
		Disabled,
		ComputeOnly,
		Enabled
	};
	TAutoConsoleVariable<int32> CVarFramePacingMode(
		TEXT("r.FramePacing.Mode"),
		0,
		TEXT("Controls the frame pacing system, which throttles the frame start to drive measured pipeline slack toward 'r.FramePacing.TargetSlack'.")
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

	TAutoConsoleVariable<float> CVarFramePacingTargetSlack(
		TEXT("r.FramePacing.TargetSlack"),
		10.0f,
		TEXT("Desired pipeline slack in milliseconds. The top-of-pipe game thread throttle is adjusted such that work completes ")
		TEXT("just-in-time for the next flip deadline, minus this amount of 'slack' time. Larger slack values increase input latency ")
		TEXT("but allows for better hitch absorption."),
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
		TEXT("occupancy and slack, plus which stage is currently the slowest."),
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

	// A point in time that frame pacing uses to extrapolate future frame starts.
	struct FPacingAnchor
	{
		uint64 AnchorStart = 0;
		uint64 FrameNumber = 0;
		uint64 Period = 0;
		uint64 LeadWork = 0;
		uint64 Slack = 0;

		// The anchor frame's flips were timed from its deadline: AnchorStart is that deadline unless the frame was late.
		bool bDeadlineFlips = false;
	};

	// Deadlines given to recent frames, so a frame can follow the one before it. Game thread only, like GLastReadPacingAnchor.
	struct FIssuedDeadline
	{
		uint64 FrameCounter = MAX_uint64;
		int64  Deadline = 0;

		// Running total of how far deadlines have been moved off a chain of one period per frame, up to and including this one.
		int64  Shift = 0;
	};
	FIssuedDeadline GIssuedDeadlines[UE::Tasks::Timing::FrameRingDepth];

	std::atomic<TOptional<FPacingAnchor>*> GNextPacingAnchor;
	TOptional<FPacingAnchor> GLastReadPacingAnchor;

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

		const int64 TargetSlack = int64((CVarFramePacingTargetSlack.GetValueOnAnyThread() / 1000.0) / FPlatformTime::GetSecondsPerCycle64());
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

		// Rewritten by each call for the same frame, so it ends up holding the deadline the frame was given.
		GIssuedDeadlines[FrameCounter % UE::Tasks::Timing::FrameRingDepth] = { FrameCounter, Deadline, Shift };

		FPacingTarget Target;
		Target.TargetStart = Deadline - int64(Anchor->LeadWork) - TargetSlack;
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

	void CloseFrame(uint64 FrameSerial, bool bDeadlineFlips)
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

			const FPacingAnchor Anchor
			{
				.AnchorStart = DecodedFrame.StartCycles[Periods.FrameSink],
				.FrameNumber = DecodedFrame.FrameSerial - 1,
				.Period      = uint64(FilteredPeriod),
				.LeadWork    = Periods.FramePath.Work - SinkNodeDuration,
				.Slack       = Periods.FramePath.Slack,
				.bDeadlineFlips = bDeadlineFlips,
			};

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
