// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "EngineLoopTicker.h"

#define UE_API ENGINELOOP_API

namespace UE::EngineLoop
{

// When the loop should stop. Zero means no limit.
struct FEngineLoopLimits
{
	double MaxSeconds = 0.0;
	uint64 MaxFrames = 0;

	// Reads -seconds= and -benchmarkseconds=, and sets the fixed delta time from -fps=. MaxFrames is MaxSeconds in
	// fixed steps and only means something when benchmarking.
	UE_API static FEngineLoopLimits ReadCommandLine(const TCHAR* CommandLine);

	// True once more than MaxFrames frames or more than MaxSeconds seconds have been ticked.
	UE_API bool IsReached(const FEngineLoopTicker& Ticker) const;
};

// Flushes what other threads have logged, then waits for the flush of two frames ago. Game thread only.
UE_API void FlushThreadedLogs();

} // namespace UE::EngineLoop

#undef UE_API
