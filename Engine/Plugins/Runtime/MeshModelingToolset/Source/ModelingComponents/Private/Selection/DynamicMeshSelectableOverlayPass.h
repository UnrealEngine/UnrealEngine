// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Math/Transform.h"
#include "RenderGraphFwd.h"
#include "Selection/DynamicMeshSelectables.h"
#include "Selection/DynamicMeshSelectionTriangleVisibilityPass.h"
#include "Selection/GeometrySelectionVisualizer.h"
#include "Selections/GeometrySelection.h"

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
	FDynamicMeshSelectionSurfaceDepth SurfaceDepth;

	FRDGTextureRef SceneDepth = nullptr;
};

enum class EDynamicMeshSelectableLineSelectionRule : uint8
{
	AnySelectable,
	AllSelectables
};

void SetDynamicMeshSelectableDisplaySizes(float InPointSizeUnscaledPixels, float InLineWidthUnscaledPixels);
float GetDynamicMeshSelectableMaxPointSizePixels(const FDynamicMeshSelectionPixelSpace& InPixelSpace);
float GetDynamicMeshSelectableLineWidthPixels(const FDynamicMeshSelectionPixelSpace& InPixelSpace);

void AddDynamicMeshSelectablePointOverlayPass(
	FRDGBuilder& InOutGraphBuilder,
	const FSceneView& InView,
	const FDynamicMeshSelectableOverlayInputs& InOverlayInputs,
	FRDGTextureRef InOutOverlayLayer,
	FRDGBufferRef InVertexPositionPerPoint,
	FRDGBufferRef InVisibleSelectableMask);

void AddDynamicMeshSelectableLineOverlayPass(
	FRDGBuilder& InOutGraphBuilder,
	const FSceneView& InView,
	const FDynamicMeshSelectableOverlayInputs& InOverlayInputs,
	FRDGTextureRef InOutOverlayLayer,
	FRDGBufferRef InVertexPositionPairPerLine,
	FRDGBufferRef InVertexIDPairPerLine,
	bool bInSelectableIndexIsLineIndex,
	FRDGBufferRef InSelectablesPerLine,
	uint32 InNumSelectablesPerLine,
	EDynamicMeshSelectableLineSelectionRule InSelectionRule);

void AddDynamicMeshSelectableTriangleOverlayPass(
	FRDGBuilder& InOutGraphBuilder,
	const FSceneView& InView,
	const FDynamicMeshSelectableOverlayInputs& InOverlayInputs,
	FRDGTextureRef InOutOverlayLayer,
	FRDGBufferRef InVertexPositionsPerTriangleCorner,
	bool bInSelectableFaceIndexIsTriangleIndex,
	FRDGBufferRef InSelectableFacePerTriangle);

FDynamicMeshSelectableBitMaskGPURef AddDynamicMeshSelectableApplyMarqueePreviewPass(
	FRDGBuilder& InOutGraphBuilder,
	const FSceneView& InView,
	const FDynamicMeshSelectableBitMaskGPU& InSelectionMask,
	const FDynamicMeshSelectableBitMaskGPU& InSelectableInRegionMask,
	EGeometrySelectionChangeType InChangeType);

}
