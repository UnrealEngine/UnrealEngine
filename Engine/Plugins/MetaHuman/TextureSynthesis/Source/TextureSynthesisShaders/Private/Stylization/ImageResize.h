// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "HAL/Platform.h"
#include "Math/IntPoint.h"
#include "Stylization/StylizationTypes.h"

/**
 * OpenCV-exact 8-bit cubic resize. Ports prepare_reprojection_image (compute.py) of the Stylization App, which
 * calls cv2.resize(image, (1024, 1024), interpolation=cv2.INTER_CUBIC) on the 8-bit base stylization: OpenCV's
 * INTER_CUBIC, Keys' cubic with coefficient -0.75, in fixed point. Shader:
 * Shaders/Private/Stylization/ImageResize.usf.
 */
namespace UE::TextureSynthesis::Stylization
{
/** One axis of OpenCV's cubic resize: per output index the first source tap and the four weights scaled by 2048. */
struct FCubicResizeTable
{
	TArray<int32> Start;
	TArray<FIntVector4> Weights;
};

/**
 * OpenCV's table for a cubic resize from InputSize to OutputSize along one axis: fx = (d + 0.5) scale - 0.5 in double
 * then float, sx = floor(fx), the coefficients of interpolateCubic with A = -0.75 in float32, and
 * saturate_cast<short>(coefficient * 2048), which rounds halves to even.
 */
FCubicResizeTable BuildCubicResizeTable(int32 InputSize, int32 OutputSize);

/** cv2.resize INTER_CUBIC of a byte image to OutputSize, byte-exact with OpenCV 5.0. */
FRDGImage AddCubicResizePasses(FRDGBuilder& GraphBuilder, const FRDGImage& InputBytes, FIntPoint OutputSize, const TCHAR* Name);
}
