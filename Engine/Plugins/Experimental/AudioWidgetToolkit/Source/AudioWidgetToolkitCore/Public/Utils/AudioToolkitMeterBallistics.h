// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Math/UnrealMathUtility.h"

// One-pole easing shared by the meter's envelope smoothing and its peak fall. The time step is a parameter rather than
// read from a clock, so callers measure it and tests drive it.
namespace UE::Audio::WidgetToolkit::MeterBallistics
{
	// Fraction of the remaining distance an ease with time constant InTimeConstantMs covers in InDeltaSeconds
	// (about 63% per time constant). A time constant of 0 or less returns 1, a jump to the target.
	inline float ComputeEasingCoefficient(float InDeltaSeconds, float InTimeConstantMs)
	{
		return (InTimeConstantMs <= 0.0f) ? 1.0f : 1.0f - FMath::Exp(-InDeltaSeconds / (InTimeConstantMs * 0.001f));
	}

	// Eases InCurrent toward InTarget over InDeltaSeconds: with the attack time while rising, the release time while falling.
	inline float ApplyAttackRelease(float InCurrent, float InTarget, float InDeltaSeconds, float InAttackTimeMs, float InReleaseTimeMs)
	{
		const float TimeConstantMs = (InTarget > InCurrent) ? InAttackTimeMs : InReleaseTimeMs;

		return FMath::Lerp(InCurrent, InTarget, ComputeEasingCoefficient(InDeltaSeconds, TimeConstantMs));
	}
}
