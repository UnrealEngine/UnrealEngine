// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

#define UE_API MAINLOOP_API

namespace UE::MainLoop
{

/** Minimal frame counter that accumulates delta time and counts frames. */
class FMainLoopTicker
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

} // namespace UE::MainLoop

#undef UE_API
