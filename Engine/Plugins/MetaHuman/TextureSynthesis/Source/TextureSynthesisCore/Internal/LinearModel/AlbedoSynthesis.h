// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "LinearModel/LinearModelTypes.h"
#include "LinearModel/SkinToneModel.h"
#include "Math/Color.h"
#include "Math/Vector2D.h"

#define UE_API TEXTURESYNTHESISCORE_API

namespace UE::TextureSynthesis::LinearModel
{
/** One neutral albedo request, with the values derived from its v_ui. */
struct FAlbedoRequest
{
	int32 HFIndex = 0;
	/** VUiToV of the request's v_ui. */
	FVector2f V = FVector2f::ZeroVector;
	/** GetCalibration of the character at the request's v_ui[0]. */
	FCalibration Calibration;
	/** SkinToneOfV(V): the offset that the LF resize adds. */
	FVector3f SkinTone = FVector3f::ZeroVector;
};

/**
 * The neutral albedo of one request: Resolution^2 BGRA pixels, alpha 255, row-major. NumThreads 0 or less synthesizes on
 * the calling thread. The caller validates (as FLinearModel does): Params and Arrays come from a successful
 * LoadModelData, Request.HFIndex is within the model's characters, and OutBGRA has Resolution^2 pixels; this function
 * only asserts that in builds with checkSlow.
 */
UE_API void SynthesizeNeutralAlbedo(const FModelParams& Params, const FModelArrays& Arrays, const FAlbedoRequest& Request, int32 NumThreads, TArrayView<FColor> OutBGRA);
}

#undef UE_API
