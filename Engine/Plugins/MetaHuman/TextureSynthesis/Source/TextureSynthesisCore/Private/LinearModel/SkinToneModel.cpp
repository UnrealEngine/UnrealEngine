// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "LinearModel/SkinToneModel.h"

#include "Math/UnrealMathUtility.h"

#include <float.h>
#include <math.h>

namespace UE::TextureSynthesis::LinearModel
{
namespace SkinToneModelPrivate
{
/** FLT_EPSILON as the reference results use it, not UE_SMALL_NUMBER or IsNearlyEqual. */
bool AreFloatsEqual(float A, float B)
{
	return fabsf(A - B) < FLT_EPSILON;
}

/** (1 - X) * AtZero + X * AtOne. Not FMath::Lerp, which computes A + X * (B - A) and rounds differently. */
float Interpolate(float AtZero, float AtOne, float X)
{
	return (1.0f - X) * AtZero + X * AtOne;
}
}

float InterpolatePiecewise(const FPiecewiseParam& Param, float X, float VUiChr0, float Baseline)
{
	using namespace SkinToneModelPrivate;

	// The character test comes first: VUiChr0 may be exactly 0 or 1, and then neither division below is reached.
	if (AreFloatsEqual(X, VUiChr0))
	{
		return Baseline;
	}
	if (AreFloatsEqual(X, 0.0f))
	{
		return Param.AtZero;
	}
	if (AreFloatsEqual(X, 1.0f))
	{
		return Param.AtOne;
	}
	if (X < VUiChr0)
	{
		return Interpolate(Param.AtZero, Baseline, X / VUiChr0);
	}
	return Interpolate(Baseline, Param.AtOne, (X - VUiChr0) / (1.0f - VUiChr0));
}

FCalibration GetCalibration(const FCharacterParams& Character, float VUi0)
{
	FCalibration Calibration;
	Calibration.GainLF = InterpolatePiecewise(Character.GainLF, VUi0, Character.VUiChr0, 1.0f);
	Calibration.GainHF = InterpolatePiecewise(Character.GainHF, VUi0, Character.VUiChr0, 1.0f);
	Calibration.RednessHF = InterpolatePiecewise(Character.RednessHF, VUi0, Character.VUiChr0, 0.0f);
	Calibration.SaturationHF = InterpolatePiecewise(Character.SaturationHF, VUi0, Character.VUiChr0, 1.0f);
	Calibration.YellownessLF = InterpolatePiecewise(Character.YellownessLF, VUi0, Character.VUiChr0, 0.0f);
	return Calibration;
}

FVector2f ApplyAxisTransform(const FVector2f& VUi, int32 AxisTransform)
{
	FVector2f Transformed = VUi;
	if (AxisTransform == 1 || AxisTransform == 3)
	{
		Transformed.X = 1.0f - Transformed.X;
	}
	if (AxisTransform == 2 || AxisTransform == 3)
	{
		Transformed.Y = 1.0f - Transformed.Y;
	}
	return Transformed;
}

FVector2f VUiToV(const FModelParams& Params, const FModelArrays& Arrays, const FVector2f& VUi)
{
	const FVector2f Transformed = ApplyAxisTransform(VUi, Params.VUiAxisTransform);

	const float V0 = Params.V0RangeMin + Transformed.X * (Params.V0RangeMax - Params.V0RangeMin);

	// The row position is a double product ((rows - 1.0) * x), truncated; a float product picks another row at some
	// boundaries. The clamp only guards memory: it never changes the row for a VUi within 0 to 1.
	const double RowPosition = (static_cast<double>(Arrays.NumV1Ranges) - 1.0) * static_cast<double>(Transformed.X);
	const int64 Row = FMath::Clamp<int64>(static_cast<int32>(RowPosition), 0, Arrays.NumV1Ranges - 1);
	const float V1Min = Arrays.V1Ranges[Row * 2];
	const float V1Max = Arrays.V1Ranges[Row * 2 + 1];
	const float V1 = V1Min + Transformed.Y * (V1Max - V1Min);

	return FVector2f(V0, V1);
}

FVector3f SkinToneOfV(const FModelArrays& Arrays, const FVector2f& V)
{
	// Eigen evaluates mu + T * v as dst = mu; dst += (0 + T0 * v0) + T1 * v1. The left-to-right sum
	// (mu + T0 * v0) + T1 * v1 rounds differently; the 0 + keeps the reference result for a -0 product.
	FVector3f SkinTone;
	for (int32 Channel = 0; Channel < 3; ++Channel)
	{
		const float Product = (0.0f + Arrays.PcaT[Channel * 2] * V.X) + Arrays.PcaT[Channel * 2 + 1] * V.Y;
		SkinTone[Channel] = Arrays.PcaMu[Channel] + Product;
	}
	return SkinTone;
}
}
