// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Tools/TattooBuilder/CharacterTattooBuilderSurfaceData.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CharacterTattooBuilderSurfaceData)

void UCharacterTattooBuilderSurfaceData::GetResourceSizeEx(FResourceSizeEx& CumulativeResourceSize)
{
	Super::GetResourceSizeEx(CumulativeResourceSize);
	if (CumulativeResourceSize.GetResourceSizeMode() == EResourceSizeMode::Exclusive)
	{
		CumulativeResourceSize.AddDedicatedSystemMemoryBytes(
			TransferSourceUVs.GetAllocatedSize() + TransferTargetUVs.GetAllocatedSize() + AmbiguousTargetRegions.GetAllocatedSize()
			+ GuideEdges.GetAllocatedSize() + AuthoringTriangleUVs.GetAllocatedSize()
			+ Positions.GetAllocatedSize() + Normals.GetAllocatedSize() + UV0s.GetAllocatedSize() + RenderVertexIndices.GetAllocatedSize()
			+ Indices.GetAllocatedSize() + TriangleIds.GetAllocatedSize() + Adjacency.GetAllocatedSize() + AdjacencyCorners.GetAllocatedSize()
			+ TriangleFlags.GetAllocatedSize() + ComponentIds.GetAllocatedSize() + BoundaryEdges.GetAllocatedSize());
	}
}
