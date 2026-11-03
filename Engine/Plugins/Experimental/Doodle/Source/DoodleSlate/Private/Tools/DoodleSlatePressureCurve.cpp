// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/DoodleSlatePressureCurve.h"
#include "Math/UnrealMathUtility.h"

namespace UE::Doodle
{

float EvaluatePressureCurve(ESlatePressureCurve InCurve, float InPressure)
{
	const float Pressure = FMath::Clamp(InPressure, 0.f, 1.f);

	switch (InCurve)
	{
	case ESlatePressureCurve::Linear:
		return FMath::Lerp(MinStrokeScale, MaxStrokeScale, Pressure);

	case ESlatePressureCurve::None:
	default:
		break;
	}

	return 1.f;
}

} // UE::Doodle
