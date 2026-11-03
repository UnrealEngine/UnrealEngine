// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/Platform.h"

#define UE_API DOODLESLATE_API

namespace UE::Doodle
{

/** Curve mapping pressure to stroke scale, a multiple of the brush size */
enum class ESlatePressureCurve : uint8
{
	None,
	Linear,
};

/** Stroke scale at zero pressure, so light strokes never vanish */
inline constexpr float MinStrokeScale = 0.1f;

/** Stroke scale at full pressure */
inline constexpr float MaxStrokeScale = 1.5f;

/** Returns the stroke scale for the pressure (0 to 1) on the given curve, or 1 for None */
UE_API float EvaluatePressureCurve(ESlatePressureCurve InCurve, float InPressure);

} // UE::Doodle

#undef UE_API
