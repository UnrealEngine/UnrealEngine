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

	FIntRect RegionBounds;

	bool bIncludeOccluded = false;
};

void AddDynamicMeshSelectableVertexVisibilityPass(
	FRDGBuilder& InOutGraphBuilder,
	const FDynamicMeshSelectableVisibilityInputs& InVisibilityInputs,
	const FDynamicMeshSelectionVisibilityBuffer& InVisibilityBuffer,
	FRDGBufferRef OutVisibleSelectableMask);

}
