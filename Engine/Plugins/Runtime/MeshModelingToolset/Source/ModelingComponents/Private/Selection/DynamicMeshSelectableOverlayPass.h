// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Math/Transform.h"
#include "RenderGraphFwd.h"
#include "Selection/DynamicMeshSelectables.h"
#include "Selection/DynamicMeshSelectionTriangleVisibilityPass.h"
#include "Selection/GeometrySelectionVisualizer.h"

class FSceneView;

namespace UE::Geometry
{

struct FDynamicMeshSelectableOverlayInputs
{
	FDynamicMeshSelectableBitMaskGPUPtr SelectionMask;
	FDynamicMeshSelectableBitMaskGPUPtr HoverMask;

	FGeometrySelectionVisualizerStyle Style;
	FTransform LocalToWorld = FTransform::Identity;

	FDynamicMeshSelectionVisibilityBuffer VisibilityBuffer;
	FRDGBufferRef VisibleSelectableMask = nullptr;

	FRDGTextureRef OverlayColor = nullptr;
	FRDGTextureRef OverlayDepth = nullptr;
	FRDGTextureRef SceneDepth = nullptr;
};

void AddDynamicMeshSelectablePointOverlayPass(
	FRDGBuilder& GraphBuilder,
	const FSceneView& View,
	const FDynamicMeshSelectableOverlayInputs& Inputs,
	FRDGBufferRef RenderablePositions,
	FRDGBufferRef SelectablePerRenderable);

}
