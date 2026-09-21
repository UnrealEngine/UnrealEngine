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
};

void AddDynamicMeshSelectableVertexVisibilityPass(
	FRDGBuilder& GraphBuilder,
	const FDynamicMeshSelectableVisibilityInputs& Inputs,
	const FDynamicMeshSelectionVisibilityBuffer& VisibilityBuffer,
	FRDGBufferRef VertexPositionPerPoint,
	FRDGBufferRef SelectableVertexPerPoint,
	FRDGBufferRef OutputBuffer);

}
