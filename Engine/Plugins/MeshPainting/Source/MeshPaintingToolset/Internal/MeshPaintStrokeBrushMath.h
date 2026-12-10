// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Math/UnrealMathUtility.h"

/** Steps of the brush hotkeys and the first radius of the stroke based paint tools. */
namespace UE::MeshPaintingToolset
{
	inline constexpr float GBrushRadiusStepScale = 1.1f;
	inline constexpr float GBrushRadiusStepMin = 1.0f;
	inline constexpr float GBrushRadiusStepMax = 50000.0f;
	inline constexpr float GBrushUnitStep = 0.02f;
	inline constexpr double GInitialBrushRadiusFraction = 0.125;
	inline constexpr double GInitialBrushRadiusMin = 1.0;
	inline constexpr double GInitialBrushRadiusMax = 1000.0;

	/** Radius after one radius hotkey press. A positive direction grows it. */
	inline float StepBrushRadius(const float InRadius, const int32 InDirection, const float InMaxRadius = GBrushRadiusStepMax, const float InMinRadius = GBrushRadiusStepMin)
	{
		const float NewRadius = (InDirection > 0) ? InRadius * GBrushRadiusStepScale : InRadius / GBrushRadiusStepScale;
		return FMath::Clamp(NewRadius, InMinRadius, InMaxRadius);
	}

	/** The largest of 1, 2 or 5 times a power of ten that is not above InValue. 0 for a value that is not above 0. */
	inline double RoundDownToNiceValue(const double InValue)
	{
		if (!(InValue > 0.0))
		{
			return 0.0;
		}
		double PowerOfTen = FMath::Pow(10.0, FMath::FloorToDouble(FMath::LogX(10.0, InValue)));
		double Mantissa = InValue / PowerOfTen;
		// The logarithm of a power of ten can round to either side, LogX(10, 1000) is 2.9999..., so bring the mantissa back into 1 to 10.
		if (Mantissa >= 10.0 - 1.e-9)
		{
			PowerOfTen *= 10.0;
			Mantissa /= 10.0;
		}
		else if (Mantissa < 1.0)
		{
			PowerOfTen /= 10.0;
			Mantissa *= 10.0;
		}
		// The small margin keeps a nice value whose logarithm rounds down a little from turning into the step below it.
		const double NiceMantissa = (Mantissa >= 5.0 - 1.e-9) ? 5.0 : (Mantissa >= 2.0 - 1.e-9) ? 2.0 : 1.0;
		return NiceMantissa * PowerOfTen;
	}

	/** Strength after one strength hotkey press. A positive direction raises it. */
	inline float StepBrushStrength(const float InStrength, const int32 InDirection)
	{
		const float Step = (InDirection > 0) ? GBrushUnitStep : -GBrushUnitStep;
		return FMath::Clamp(InStrength + Step, 0.0f, 1.0f);
	}

	/** Hardness after one falloff hotkey press. A positive direction makes the brush softer. */
	inline float StepBrushSoftness(const float InHardness, const int32 InSofterDirection)
	{
		// A softer brush is one with more falloff, which is less hardness.
		const float Step = (InSofterDirection > 0) ? -GBrushUnitStep : GBrushUnitStep;
		return FMath::Clamp(InHardness + Step, 0.0f, 1.0f);
	}

	/** Radius given to a brush that has none saved, from the largest dimension of the paint targets. */
	inline float ComputeInitialBrushRadius(const double InMaxTargetDimension)
	{
		// About what the relative brush size of 0.25 of the engine brush tools gave.
		return (float)FMath::Clamp(InMaxTargetDimension * GInitialBrushRadiusFraction, GInitialBrushRadiusMin, GInitialBrushRadiusMax);
	}
}
