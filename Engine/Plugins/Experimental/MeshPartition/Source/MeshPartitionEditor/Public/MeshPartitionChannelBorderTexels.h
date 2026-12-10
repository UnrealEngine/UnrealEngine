// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "HAL/Platform.h"
#include "Math/MathFwd.h"
#include "Math/IntVector.h"
#include "Misc/CoreMiscDefines.h"

#define UE_API MESHPARTITIONEDITOR_API

namespace UE::MeshPartition
{

/** A channel texel near a UV island edge, paired with the closest point on that edge. */
struct FChannelBorderTexelSample
{
	/** Texel X in the low 16 bits, Y in the high 16 bits */
	uint32 PackedTexel = 0;
	/** UV elements at the ends of the island edge */
	int32 ElementA = INDEX_NONE;
	int32 ElementB = INDEX_NONE;
	/** Position of the closest point along the edge, from ElementA (0) to ElementB (1) */
	float EdgeParam = 0.0f;
};

/**
 * Pairs every texel whose center is within two texels of a UV island edge with the closest point on an island edge.
 * Island edges are edges used by a single triangle.
 * @param InIndices Triangle list of UV element indices.
 * @param InUVs UV element positions in the [0,1] texture domain.
 * @param InResolution Texture resolution the texels refer to.
 * @return One sample per texel, sorted by texel.
 */
UE_API TArray<FChannelBorderTexelSample> FindChannelBorderTexels(TConstArrayView<int32> InIndices, TConstArrayView<FVector2f> InUVs, FUint32Vector2 InResolution);

} // namespace UE::MeshPartition

#undef UE_API
