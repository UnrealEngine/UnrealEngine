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
	FDynamicMeshSelectableSoftWeightsGPUPtr SoftWeights;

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
	FRDGBufferRef VertexPositionPerPoint,
	FRDGBufferRef SelectableVertexPerPoint);

void AddDynamicMeshSelectableLineOverlayPass(
	FRDGBuilder& GraphBuilder,
	const FSceneView& View,
	const FDynamicMeshSelectableOverlayInputs& Inputs,
	FRDGTextureRef OverlayLayer,
	FRDGBufferRef VertexPositionPairPerLine,
	FRDGBufferRef SelectableEdgePerLine,
	FRDGBufferRef VertexIDPairPerLine,
	bool bUseSelection = true);

void AddDynamicMeshSelectableTriangleOverlayPass(
	FRDGBuilder& GraphBuilder,
	const FSceneView& View,
	const FDynamicMeshSelectableOverlayInputs& Inputs,
	FRDGTextureRef OverlayLayer,
	FRDGBufferRef VertexPositionsPerTriangleCorner,
	FRDGBufferRef SelectableFacePerTriangle);

}
