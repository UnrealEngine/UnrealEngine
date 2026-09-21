// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ArrayView.h"
#include "Containers/ContainersFwd.h"
#include "HAL/Platform.h"
#include "Math/Color.h"
#include "Math/IntRect.h"
#include "Math/MathFwd.h"
#include "RenderGraphUtils.h"
#include "Templates/SharedPointer.h"

class FBatchedElements;
class FRDGBuilder;
class FRDGTexture;
class FRHIBlendState;
class FRHIDepthStencilState;
class FSceneView;
struct FMeshPassProcessorRenderState;

namespace UE::Doodle
{

struct FGeometryScene;
struct FSlateSceneDrawParams;

/** Geometry data for a render pass. */
struct FGeometryDraw
{
	FGeometryDraw() = default;

	explicit FGeometryDraw(TSharedRef<const FGeometryScene> InGeometryScene)
		: GeometryScene(MoveTemp(InGeometryScene))
	{
	}

	/** Vertices of the geometry. */
	TConstArrayView<FVector2f> Vertices;

	/** Vertex colors, parallel to vertices */
	TConstArrayView<FLinearColor> Colors;

	/** Triangle indices into vertices */
	TConstArrayView<int32> Indices;

	/** Multiplier on Colors */
	FLinearColor ColorScale = FLinearColor::White;

	/** Added to the scaled color. A zero ColorScale with an offset ignores Colors for a constant. */
	FLinearColor ColorOffset = FLinearColor::Transparent;

private:
	/** Keeps alive the geometry scene the vertex and color views address. The geometry scene data must be immutable. */
	TSharedPtr<const FGeometryScene> GeometryScene;
};

/** Pipeline state a geometry pass draws with. */
struct FGeometryRenderState
{
	FRHIBlendState* BlendState = nullptr;
	FRHIDepthStencilState* DepthStencilState = nullptr;
	uint32 StencilRef = 0;
};

/** Gets the MSAA sample count to use */
uint16 GetMSAASampleCount();

/** Determines whether wireframes should be drawn by the drawers instead. */
bool IsDebugWireframeEnabled();

/** Gets the display gamma of the engine. */
float GetDisplayGamma();

/**
 * Gets the blend state the scene draws with.
 * Alpha has to be written when the result is composited into the output rather than drawn straight into it.
 */
FRHIBlendState* GetSceneBlendState(bool bInWriteAlpha);

/** Creates the multisampled scene color a drawer renders into, cleared to transparent. */
FRDGTexture* CreateSceneColorMSAA(FRDGBuilder& InGraphBuilder, FRDGTexture* InOutputTexture, uint16 InMSAASampleCount);

/** Allocates the proxy view FBatchedElements draws with */
FSceneView* CreateProxySceneView(FRDGBuilder& InGraphBuilder, const FSlateSceneDrawParams& InDrawParams);

/** Creates the depth stencil a multisampled pass binds, or null when MSAA Sample Count <= 1 */
FRDGTexture* CreateMSAACoverageStencil(FRDGBuilder& InGraphBuilder, FRDGTexture* InTargetTexture, uint16 InMSAASampleCount);

/** Adds a raster pass drawing the given batched elements into the target, binding the given depth stencil if any. */
void AddBatchedElementsPass_RenderThread(FRDGBuilder& InGraphBuilder
	, FRDGEventName&& InPassName
	, FBatchedElements* InBatchedElements
	, FRDGTexture* InTargetTexture
	, FRDGTexture* InStencilTexture
	, const FMeshPassProcessorRenderState& InRenderState
	, const FSceneView* InView
	, const FSlateSceneDrawParams& InDrawParams
	, float InGamma);

/** Resolves the multisampled scene color in a pixel shader and composites it over the given output texture, in a single pass. */
void AddMSAACompositePass_RenderThread(FRDGBuilder& InGraphBuilder, FRDGTexture* InSceneColorMSAA, FRDGTexture* InOutputTexture, const FSlateSceneDrawParams& InDrawParams);

/** Resolves a multisampled single channel mask in a pixel shader, returning the single sampled texture to read it from. */
FRDGTexture* AddMSAAMaskResolvePass_RenderThread(FRDGBuilder& InGraphBuilder, FRDGTexture* InMaskMSAA, const FSlateSceneDrawParams& InDrawParams);

/** Adds the triangles of the geometry scene as lines (wireframe) into the given batched elements */
void AddPrimitivesWireframe_RenderThread(FBatchedElements* InBatchedElements, const FGeometryScene& InGeometryScene, const FSlateSceneDrawParams& InDrawParams);

/** Returns the triangle indices of the scene as a flat array view. */
TConstArrayView<int32> GetSceneIndices(const FGeometryScene& InGeometryScene);

/** Returns the triangle indices of a primitive as a flat array view. */
TConstArrayView<int32> GetPrimitiveIndices(const FGeometryScene& InGeometryScene, int32 InPrimitiveIndex);

/**
 * Gathers only the given primitives into a draw, packing their vertices together and rebasing their indices.
 * The array allocations are tied to the graph.
 * Invalid primitive indices are skipped, so the result can be empty.
 */
FGeometryDraw BuildGeometryDraw(FRDGBuilder& InGraphBuilder, const FGeometryScene& InGeometryScene, TConstArrayView<int32> InPrimitiveIndices);

/** Adds a raster pass drawing the given geometry into the target, binding the given depth stencil if any. */
void AddGeometryPass_RenderThread(FRDGBuilder& InGraphBuilder
	, FRDGEventName&& InPassName
	, const FGeometryDraw& InDraw
	, FRDGTexture* InTargetTexture
	, FRDGTexture* InStencilTexture
	, const FGeometryRenderState& InRenderState
	, const FSlateSceneDrawParams& InDrawParams
	, float InGamma);

} // UE::Doodle
