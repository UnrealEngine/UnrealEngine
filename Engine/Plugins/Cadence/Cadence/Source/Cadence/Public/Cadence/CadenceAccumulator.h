// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Math/UnrealMathUtility.h"

/** What one outer engine frame's worth of wall-clock time turns into. See CadenceComputeSubsteps. */
struct FCadenceSubstepResult
{
	/** Fixed sub-ticks to run this outer frame. Zero on a render-only frame. */
	int32 NumSubticks = 0;

	/** Simulated time carried into the next outer frame. */
	double UnspentTime = 0.0;

	/** Simulated time thrown away because the carry exceeded a full MaxSubsteps frame: sustained overload only, never a transient hitch, so always worth logging. */
	double DiscardedSeconds = 0.0;

	/** True when the backlog exceeded MaxSubsteps this frame. Does NOT imply time was lost - see DiscardedSeconds. */
	bool bClamped = false;
};

/** The Cadence accumulator as a pure function with a unit test: Dilation scales the budget (sub-tick count, never step length) and the carry survives the frame. Caller guarantees FixedDeltaTime > 0 and MaxSubsteps >= 1. */
inline FCadenceSubstepResult CadenceComputeSubsteps(double InUnspentTime, double OuterDt, double Dilation, double FixedDeltaTime, int32 MaxSubsteps)
{
	FCadenceSubstepResult Result;

	Result.UnspentTime = InUnspentTime + OuterDt * Dilation;

	/** A non-finite delta would otherwise poison the carry, and every later frame with it. */
	if (!FMath::IsFinite(Result.UnspentTime))
	{
		Result.UnspentTime = 0.0;
	}

	/** Bounded before the cast: a backlog beyond int32 is undefined, and the wrapped negative count would freeze the accumulator for good. */
	const double WholeSteps = FMath::FloorToDouble(Result.UnspentTime / FixedDeltaTime);
	if (WholeSteps > (double)MaxSubsteps)
	{
		Result.NumSubticks = MaxSubsteps;
		Result.bClamped = true;
	}
	else
	{
		Result.NumSubticks = (int32)FMath::Max(WholeSteps, 0.0);
	}

	if (Result.NumSubticks > 0)
	{
		Result.UnspentTime -= (double)Result.NumSubticks * FixedDeltaTime;
	}

	if (Result.bClamped)
	{
		/** Bound the carry to one full burst instead of zeroing it: a transient hitch then drains with nothing lost, and sustained overload discards only the excess so the backlog cannot spiral. */
		const double MaxCarry = (double)MaxSubsteps * FixedDeltaTime;
		if (Result.UnspentTime > MaxCarry)
		{
			Result.DiscardedSeconds = Result.UnspentTime - MaxCarry;
			Result.UnspentTime = MaxCarry;
		}
	}

	return Result;
}
