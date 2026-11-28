// Copyright Epic Games, Inc. All Rights Reserved.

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
	inline float StepBrushRadius(const float InRadius, const int32 InDirection)
	{
		const float NewRadius = (InDirection > 0) ? InRadius * GBrushRadiusStepScale : InRadius / GBrushRadiusStepScale;
		return FMath::Clamp(NewRadius, GBrushRadiusStepMin, GBrushRadiusStepMax);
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
