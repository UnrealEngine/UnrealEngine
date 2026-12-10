// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Utils/AudioToolkitMeterPeakHold.h"

#include "Math/UnrealMathUtility.h"
#include "Utils/AudioToolkitMeterBallistics.h"

namespace UE::Audio::WidgetToolkit
{
	float FAudioToolkitMeterPeakHold::Update(float InLevel, float InDeltaSeconds, float InHoldTimeMs, float InFallTimeMs)
	{
		if (InLevel >= Peak)
		{
			Peak = InLevel;
			HoldRemainingSeconds = FMath::Max(InHoldTimeMs, 0.0f) * 0.001f;
		}
		else
		{
			// The part of this step past the end of the hold goes to the fall, so the peak holds for the hold time exactly.
			const float FallSeconds = FMath::Max(InDeltaSeconds - HoldRemainingSeconds, 0.0f);
			HoldRemainingSeconds = FMath::Max(HoldRemainingSeconds - InDeltaSeconds, 0.0f);

			if (FallSeconds > 0.0f)
			{
				// Eases toward the level rather than toward zero; the max absorbs float rounding at the end of the fall.
				const float Coefficient = MeterBallistics::ComputeEasingCoefficient(FallSeconds, InFallTimeMs);

				Peak = FMath::Max(FMath::Lerp(Peak, InLevel, Coefficient), InLevel);
			}
		}

		return Peak;
	}

	void FAudioToolkitMeterPeakHold::Reset()
	{
		Peak = 0.0f;
		HoldRemainingSeconds = 0.0f;
	}
}
