// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Math/IntRect.h"
#include "RenderGraphFwd.h"
#include "Selection/DynamicMeshSelectionTriangleVisibilityPass.h"

namespace UE::Geometry
{

struct FDynamicMeshSelectableVisibilityInputs
{
	int32 NumSelectables = 0;

	FIntRect RegionRect;
	bool bHitBackFaces = true;
};

void AddDynamicMeshSelectableTriangleCornerVisibilityPass(
	FRDGBuilder& GraphBuilder,
	const FDynamicMeshSelectableVisibilityInputs& Inputs,
	const FDynamicMeshSelectionVisibilityBuffer& VisibilityBuffer,
	FRDGBufferRef MeshPositions,
	FRDGBufferRef TriangleVertices,
	FRDGBufferRef SelectablePerTriangleCorner,
	FRDGBufferRef OutputBuffer);

}
