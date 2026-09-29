// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Math/IntRect.h"
#include "RenderGraphFwd.h"
#include "Selection/DynamicMeshSelectionTriangleVisibilityPass.h"

namespace UE::Geometry
{

struct FDynamicMeshSelectableRegionTestInputs
{
	int32 NumSelectables = 0;

	FIntRect RegionBounds;

	bool bIncludeOccluded = false;
};

void AddDynamicMeshSelectableVertexRegionTestPass(
	FRDGBuilder& InOutGraphBuilder,
	const FDynamicMeshSelectableRegionTestInputs& InRegionTestInputs,
	const FDynamicMeshSelectionVisibilityBuffer& InVisibilityBuffer,
	FRDGBufferRef OutSelectableInRegionMask);

void AddDynamicMeshSelectableEdgeRegionTestPass(
	FRDGBuilder& InOutGraphBuilder,
	const FDynamicMeshSelectableRegionTestInputs& InRegionTestInputs,
	const FDynamicMeshSelectionVisibilityBuffer& InVisibilityBuffer,
	bool bInSelectableIndexIsLineIndex,
	FRDGBufferRef InSelectableEdgePerLine,
	FRDGBufferRef OutSelectableInRegionMask);

void AddDynamicMeshSelectableFaceRegionTestPass(
	FRDGBuilder& InOutGraphBuilder,
	const FDynamicMeshSelectableRegionTestInputs& InRegionTestInputs,
	const FDynamicMeshSelectionVisibilityBuffer& InVisibilityBuffer,
	bool bInSelectableFaceIndexIsTriangleIndex,
	FRDGBufferRef InSelectableFacePerTriangle,
	FRDGBufferRef OutSelectableInRegionMask);

}
