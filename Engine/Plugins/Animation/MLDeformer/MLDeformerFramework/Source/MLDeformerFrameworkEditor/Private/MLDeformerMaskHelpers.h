// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Containers/ArrayView.h"

class FSkinWeightVertexBuffer;
class FSkeletalMeshLODRenderData;

namespace UE::MLDeformer::MaskHelpers
{
	/** Accumulate seam duplicates in render vertex and influence order, with one writer per imported vertex. */
	void ApplyBoneToMask(
		int32 SkeletonBoneIndex,
		const FSkeletalMeshLODRenderData& LODData,
		const FSkinWeightVertexBuffer& SkinWeightBuffer,
		TConstArrayView<int32> ImportedVertexNumbers,
		TArrayView<float> MaskBuffer,
		int32 MinBatchSize = 5);
}
