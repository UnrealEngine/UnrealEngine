// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"

class UWorld;

/** A client that cannot keep up, its network time scale pinned at a limit or its game thread slow, eases its resim decisions until it recovers: the variable frame's slow-client relaxation (cadence.Perf.*). */
struct FCadenceSlowClientRelaxation
{
	/** Engaged: the skip tolerances scale by cadence.Perf.SlowSkipScale. */
	bool bEngaged = false;

	/** Advances the pinned, slow-frame and quiet clocks by one client frame of OuterDt, then engages or releases; each transition logs once, naming FrameNumber. ForwardFrameSeconds is the game thread's own time for the frame before, without the resim it ran: what a slow frame is judged by. */
	CADENCE_API void Update(const UWorld& World, float OuterDt, double ForwardFrameSeconds, uint64 FrameNumber);

	/** The factor on cadence.Resim.SkipWithinCm and .SkipWithinDeg: cadence.Perf.SlowSkipScale while engaged, else 1. */
	CADENCE_API double SkipToleranceScale() const;

	/** Not engaged, every clock at 0: the state an engagement starts from. */
	CADENCE_API void Reset();
	/** A paused frame: the wall clock since the last update is the pause, not a frame, so the next update starts its clock afresh. */
	CADENCE_API void NotePaused();

private:
	/** Real time of the last update, so the clocks advance by the longer of a frame's world delta and its wall-clock length: a fixed timestep hides an overrun from the delta alone. 0 before the first update. */
	double LastUpdateRealSeconds = 0.0;
	double PinnedSeconds = 0.0;
	double SlowFrameSeconds = 0.0;
	double QuietSeconds = 0.0;
};
