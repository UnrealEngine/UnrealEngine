// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "HAL/Event.h"
#include "HAL/IConsoleManager.h"
#include "Misc/Optional.h"
#include "Tasks/TaskTiming.h"

// Frame pacing diagnostics (Insights bookmarks, per-stage logs)
#define UE_FRAME_PACING_EXTRA_LOGS (UE_TASK_TIMING_ENABLE && !UE_BUILD_SHIPPING)

#if UE_TASK_TIMING_ENABLE

namespace UE::FramePacing
{
	struct FPacingTarget
	{
		// When the frame should start, in FPlatformTime::Cycles64() cycles.
		int64 TargetStart = 0;

		// Forecast time the frame should be ready for display, in FPlatformTime::Cycles64() cycles.
		int64 Deadline = 0;

		// The achievable frame period, in cycles.
		uint64 Period = 0;

	#if UE_FRAME_PACING_EXTRA_LOGS
		uint64 FrameCounter = 0;

		// The counter of the previous frame used as the pacing anchor.
		uint64 AnchorFrame = 0;

		RHI_API void EmitPacingBookmarks() const;
	#endif
	};

	// Given the current frame number and time (FPlatformTime::Seconds()), computes the optimal time to start the frame.
	extern RHI_API TOptional<FPacingTarget> GetPacingTarget(uint64 FrameCounter);

	// Game delta time for FrameCounter in seconds: the step from the previous frame's deadline to its own, with any jump beyond the period
	// repaid over several frames. Target is null when the pacer does not drive the frame, which returns WallClockDelta. Game thread only.
	extern RHI_API double ComputeDeltaTime(uint64 FrameCounter, const FPacingTarget* Target, double WallClockDelta);

	// Blocks the calling thread until the timeout expires, or a new pacing anchor is published.
	extern RHI_API void Wait(const FTimespan& Timeout);

	// Called by platform RHIs to report that the UE::Tasks::Timing frame FrameSerial is complete.
	// bDeadlineFlips: every flip in the frame was timed from its deadline (vsync off) rather than observed on the display,
	// so the frame's swapchain start says how late it was, but nothing about the display's phase.
	extern RHI_API void CloseFrame(uint64 FrameSerial, bool bDeadlineFlips);

	// Slack of the most recently processed frame; written by the pacer, read by stat unit.
	extern RHI_API uint64 GSlackTime;

	// Delta time of the most recently displayed frame minus the interval the display showed it for, in seconds; read by stat unit.
	extern RHI_API double GJitterTime;

	// Set by a platform RHI whose frame timing writes GInputLatencyTime from its flips, so generic flip tracking leaves it alone.
	extern RHI_API std::atomic<bool> GInputLatencyFromFrameTiming;
}

#endif // UE_TASK_TIMING_ENABLE
