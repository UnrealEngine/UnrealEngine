// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "HAL/Platform.h"
#include "Math/IntVector.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "Sampling/TextureSeamErasure.h"
#include "Templates/SharedPointer.h"

namespace UE::MeshPartition
{

/** Seam erasure for one channel UV layout and raster resolution */
struct FChannelSeamErasure
{
	Geometry::FTextureSeamErasure Solver;
	/** Texel coordinates in solver order. X is in the low 16 bits, Y in the high 16 bits. */
	TArray<uint32> PackedTexels;
	/** UV elements and weights that interpolate each texel's baked value. Unused slots have weight 0. */
	TArray<FIntVector3> SampleElements;
	TArray<FVector3f> SampleWeights;
};

/**
 * Builds and factorizes seam erasure for a channel UV layout.
 * @param InIndices Triangle list of UV elements.
 * @param InUVs UV element positions in the [0,1] texture domain.
 * @param InElementVertices Mesh vertex of each UV element. Seam sides are paired by their mesh vertices.
 * @return null if channels can't render, the layout has no seams, or the factorization would be too expensive.
 */
TSharedPtr<const FChannelSeamErasure> BuildChannelSeamErasure(
	TConstArrayView<int32> InIndices,
	TConstArrayView<FVector2f> InUVs,
	TConstArrayView<int32> InElementVertices,
	FUint32Vector2 InResolution);

/**
 * Computes the erased texel values of every channel page.
 * @param InChannels Per-vertex channel values, InVertexCount per page.
 * @param InUVElementToVertexID Index into a page of InChannels for each UV element.
 * @param OutValues Erased values, PackedTexels.Num() per page.
 */
void SolveChannelSeams(
	const FChannelSeamErasure& InErasure,
	TConstArrayView<float> InChannels,
	int32 InVertexCount,
	TConstArrayView<int32> InUVElementToVertexID,
	TArray<float>& OutValues);

} // namespace UE::MeshPartition
