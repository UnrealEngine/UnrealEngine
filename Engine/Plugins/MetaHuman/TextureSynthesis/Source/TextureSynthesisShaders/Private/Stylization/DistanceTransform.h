// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "HAL/Platform.h"
#include "Math/IntPoint.h"

/**
 * Exact Euclidean distance transform of a binary image. Ports scipy.ndimage.distance_transform_edt as the Stylization
 * App's lip_colour.py LipCoverage uses it: for every texel where Mask is nonzero, the distance from its center to the
 * center of the nearest texel where Mask is zero. Squared distances are exact integers, computed with Felzenszwalb and
 * Huttenlocher's separable lower-envelope algorithm in integer arithmetic; the result is their square root in double,
 * which is what scipy returns.
 */
namespace UE::TextureSynthesis::Stylization
{
/** OutDistance gets one value per texel, row-major. Texels where Mask is zero get 0. If no texel is zero, the others get infinity. */
void ExactDistanceTransform(TConstArrayView<uint8> Mask, FIntPoint Size, TArray<double>& OutDistance);
}
