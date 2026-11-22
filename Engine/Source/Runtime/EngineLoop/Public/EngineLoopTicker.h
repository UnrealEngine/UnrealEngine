// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"

#define UE_API ENGINELOOP_API

namespace UE::EngineLoop
{

/** Minimal frame counter that accumulates delta time and counts frames. */
class FEngineLoopTicker
{
public:
	/** Advances the loop by one frame. Negative deltas are clamped to zero. */
	UE_API void Tick(double DeltaSeconds);

	/** Resets the frame count and elapsed time. */
	UE_API void Reset();

	UE_API uint64 GetFrameCount() const;
	UE_API double GetElapsedSeconds() const;

	/** Average frame time in seconds, or zero when no frames have ticked. */
	UE_API double GetAverageFrameSeconds() const;

private:
	uint64 FrameCount = 0;
	double ElapsedSeconds = 0.0;
};

} // namespace UE::EngineLoop

#undef UE_API
