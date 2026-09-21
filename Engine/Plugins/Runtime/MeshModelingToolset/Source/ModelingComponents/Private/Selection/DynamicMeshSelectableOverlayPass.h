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

	FTransform LocalToWorld = FTransform::Identity;
	FGeometrySelectionVisualizerStyle Style;

	FDynamicMeshSelectionVisibilityBuffer VisibilityBuffer;
	FRDGBufferRef VisibleSelectableMask = nullptr;

	FRDGTextureRef SceneDepth = nullptr;
};

float GetDynamicMeshSelectableMaxPointSizePixels();

void AddDynamicMeshSelectablePointOverlayPass(
	FRDGBuilder& GraphBuilder,
	const FSceneView& View,
	const FDynamicMeshSelectableOverlayInputs& Inputs,
	FRDGTextureRef OverlayLayer,
	FRDGBufferRef RenderablePositions,
	FRDGBufferRef SelectablePerRenderable);

void AddDynamicMeshSelectableLineOverlayPass(
	FRDGBuilder& GraphBuilder,
	const FSceneView& View,
	const FDynamicMeshSelectableOverlayInputs& Inputs,
	FRDGTextureRef OverlayLayer,
	FRDGBufferRef RenderablePositions,
	FRDGBufferRef SelectablePerRenderable,
	bool bUseSelection = true);

void AddDynamicMeshSelectableFaceOverlayPass(
	FRDGBuilder& GraphBuilder,
	const FSceneView& View,
	const FDynamicMeshSelectableOverlayInputs& Inputs,
	FRDGTextureRef OverlayLayer,
	FRDGBufferRef RenderablePositions,
	FRDGBufferRef SelectablePerRenderable);

}
