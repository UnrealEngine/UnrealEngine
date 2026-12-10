// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "HAL/Event.h"
#include "HAL/IConsoleManager.h"
#include "Misc/Optional.h"
#include "Tasks/TaskTiming.h"

// Frame pacing diagnostics (Insights bookmarks, per-stage logs)
#define UE_FRAME_PACING_EXTRA_LOGS (UE_TASK_TIMING_ENABLE && !UE_BUILD_SHIPPING)

namespace UE::FramePacing
{
	// Cvars the frame pacer supersedes. Read them with ReadCvarWithOverride: while the pacer drives the frame (r.FramePacing.Mode 2)
	// they read as the values it needs, whatever they are set to, so configs need no change when it is turned on.
	enum class EPacingCvar
	{
		GTSyncType,          // r.GTSyncType: -2 while pacing
		FinishCurrentFrame,  // r.FinishCurrentFrame: -1 while pacing
		OneFrameThreadLag,   // r.OneFrameThreadLag: 1 while pacing
	};

	// The cvar's value, or its pacing value while the pacer drives the frame. Without task timing, always the cvar's value. Any thread.
	extern RHI_API int32 ReadCvarWithOverride(EPacingCvar Cvar);
}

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

	// Given the current frame number, computes the optimal time to start the frame. Dynamic slack takes the first call for a frame as the
	// moment the game thread was ready to start it, so make that call as soon as it is.
	extern RHI_API TOptional<FPacingTarget> GetPacingTarget(uint64 FrameCounter);

	// Game delta time for FrameCounter in seconds: the step from the previous frame's deadline to its own, with any jump beyond the period
	// repaid over several frames. Target is null when the pacer does not drive the frame, which returns WallClockDelta. Game thread only.
	extern RHI_API double ComputeDeltaTime(uint64 FrameCounter, const FPacingTarget* Target, double WallClockDelta);

	// Blocks the calling thread until the timeout expires, or a new pacing anchor is published.
	extern RHI_API void Wait(const FTimespan& Timeout);

	// Called by platform RHIs to report that the UE::Tasks::Timing frame FrameSerial is complete.
	// bDeadlineFlips: every flip in the frame was timed from its deadline (vsync off) rather than observed on the display,
	// so the frame's swapchain start says how late it was, but nothing about the display's phase.
	// Deadline: the flip deadline the frame was given, if the pacer placed it (FRHIPresentArgsWithStats::DeadlineCycles).
	extern RHI_API void CloseFrame(uint64 FrameSerial, bool bDeadlineFlips, TOptional<uint64> Deadline);

	// Slack of the most recently processed frame; written by the pacer, read by stat unit.
	extern RHI_API uint64 GSlackTime;

	// Delta time of the most recently displayed frame minus the interval the display showed it for, in seconds; read by stat unit.
	extern RHI_API double GJitterTime;

	// Frames given a flip deadline that flipped more than a small tolerance (LateToleranceMs in RHIFramePacing.cpp) after it.
	// Written by the frame timing thread, read by stat unit, reset by r.FramePacing.ResetLateFrames.
	extern RHI_API std::atomic<uint64> GLateFrames;

	// Set by a platform RHI whose frame timing writes GInputLatencyTime from its flips, so generic flip tracking leaves it alone.
	extern RHI_API std::atomic<bool> GInputLatencyFromFrameTiming;
}

#endif // UE_TASK_TIMING_ENABLE
