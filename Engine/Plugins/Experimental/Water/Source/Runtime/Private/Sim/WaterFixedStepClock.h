// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AssertionMacros.h"

/** Fixed-step scheduling independent of storage. A stage supplies its rate and catch-up limit. */
struct FWaterFixedStepClock
{
	/** Drop fractional time on a history reset, without advancing twice if another family already scheduled this frame. */
	void Reset() { AccumulatedTime = 0.0; }

	int32 Accumulate(uint64 FrameNumber, double DeltaTime, double StepTime, int32 MaxSteps)
	{
		check(StepTime > 0.0 && MaxSteps > 0);
		if (LastFrame == FrameNumber)
		{
			return 0;
		}

		LastFrame = FrameNumber;
		AccumulatedTime += FMath::Max(0.0, DeltaTime);
		const double WholeSteps = FMath::FloorToDouble(AccumulatedTime / StepTime);
		const int32 Steps = static_cast<int32>(FMath::Min(WholeSteps, static_cast<double>(MaxSteps)));
		// Drop excess whole steps after a hitch; clamp subtraction round-off to keep the remainder nonnegative.
		AccumulatedTime = FMath::Max(0.0, AccumulatedTime - WholeSteps * StepTime);
		return Steps;
	}

private:
	double AccumulatedTime = 0.0;
	uint64 LastFrame = MAX_uint64;
};
