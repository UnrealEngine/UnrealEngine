// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/DoodleSlatePressureCurve.h"
#include "Math/UnrealMathUtility.h"

namespace UE::Doodle
{
namespace Private
{
namespace
{

/** Returns the value the pressure maps to on the curve, clamped to the given range. A curve without keys returns its default value, or 1 when it has none. */
float EvaluatePressureCurve(const FRichCurve& InCurve, float InPressure, float InMinValue, float InMaxValue)
{
	const float Value = InCurve.Eval(FMath::Clamp(InPressure, 0.f, 1.f), /*InDefaultValue*/1.f);

	// A curve key that isn't finite keeps the brush size and opacity
	return FMath::IsFinite(Value) ? FMath::Clamp(Value, InMinValue, InMaxValue) : 1.f;
}

} // Anonymous namespace
} // Private

FSlatePressureCurves MakeDefaultPressureCurves()
{
	FSlatePressureCurves Curves;

	Curves.BrushSize.AddKey(0.f, 0.1f);
	Curves.BrushSize.AddKey(1.f, 1.5f);

	Curves.BrushOpacity.AddKey(0.f, 1.f);
	Curves.BrushOpacity.AddKey(1.f, 1.f);

	Curves.EraserSize.AddKey(0.f, 0.1f);
	Curves.EraserSize.AddKey(1.f, 1.5f);

	return Curves;
}

float EvaluatePressureStrokeScale(const FRichCurve& InCurve, float InPressure)
{
	return Private::EvaluatePressureCurve(InCurve, InPressure, MinStrokeScale, MaxStrokeScale);
}

float EvaluatePressureStrokeOpacity(const FRichCurve& InCurve, float InPressure)
{
	return Private::EvaluatePressureCurve(InCurve, InPressure, 0.f, 1.f);
}

} // UE::Doodle
