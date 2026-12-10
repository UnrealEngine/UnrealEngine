// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "LinearModel/LinearModelTypes.h"
#include "Math/Vector2D.h"

#define UE_API TEXTURESYNTHESISCORE_API

namespace UE::TextureSynthesis::LinearModel
{
/** The per-character parameters at one v_ui[0]. */
struct FCalibration
{
	float GainLF = 1.0f;
	float GainHF = 1.0f;
	float RednessHF = 0.0f;
	float SaturationHF = 1.0f;
	float YellownessLF = 0.0f;
};

/** A piecewise linear parameter at X: AtZero at 0, Baseline at VUiChr0, AtOne at 1, with the reference results' float operations. */
UE_API float InterpolatePiecewise(const FPiecewiseParam& Param, float X, float VUiChr0, float Baseline);

/** The five calibrated parameters at VUi0, the request's untransformed v_ui[0]. */
UE_API FCalibration GetCalibration(const FCharacterParams& Character, float VUi0);

/** Flips v_ui[0] for AxisTransform 1 and 3, v_ui[1] for 2 and 3; AxisTransform is 0 to 3 (checked at load). */
UE_API FVector2f ApplyAxisTransform(const FVector2f& VUi, int32 AxisTransform);

/** The model coefficients v of a v_ui. VUi is finite and within 0 to 1 (checked by FLinearModel). */
UE_API FVector2f VUiToV(const FModelParams& Params, const FModelArrays& Arrays, const FVector2f& VUi);

/** The skin tone mu + T * v, encoded sRGB, unclamped. */
UE_API FVector3f SkinToneOfV(const FModelArrays& Arrays, const FVector2f& V);
}

#undef UE_API
