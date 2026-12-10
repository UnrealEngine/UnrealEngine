// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "MainLoopTicker.h"

#define UE_API MAINLOOP_API

namespace UE::MainLoop
{

// When the loop should stop. Zero means no limit.
struct FMainLoopLimits
{
	double MaxSeconds = 0.0;
	uint64 MaxFrames = 0;

	// Reads -seconds= and -benchmarkseconds=, and sets the fixed delta time from -fps=. MaxFrames is MaxSeconds in
	// fixed steps and only means something when benchmarking.
	UE_API static FMainLoopLimits ReadCommandLine(const TCHAR* CommandLine);

	// True once more than MaxFrames frames or more than MaxSeconds seconds have been ticked.
	UE_API bool IsReached(const FMainLoopTicker& Ticker) const;
};

// Flushes what other threads have logged, then waits for the flush of two frames ago. Game thread only.
UE_API void FlushThreadedLogs();

} // namespace UE::MainLoop

#undef UE_API
