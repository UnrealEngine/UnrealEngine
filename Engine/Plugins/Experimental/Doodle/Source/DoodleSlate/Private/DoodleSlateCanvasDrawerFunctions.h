// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/ContainersFwd.h"
#include "HAL/Platform.h"
#include "Math/IntRect.h"
#include "Math/MathFwd.h"
#include "RenderGraphUtils.h"

class FBatchedElements;
class FRDGBuilder;
class FRDGTexture;
class FSceneView;
enum ESimpleElementBlendMode : int;
struct FMeshPassProcessorRenderState;

namespace UE::Doodle
{

struct FGeometryScene;
struct FSlateSceneDrawParams;

/** Gets the MSAA sample count to use */
uint16 GetMSAASampleCount();

/** Determines whether wireframes should be drawn by the drawers instead. */
bool IsDebugWireframeEnabled();

/** Gets the display gamma of the engine. */
float GetDisplayGamma();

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

/**
 * Gets how many primitives starting at the given one fit in a single batch.
 * Always at least one, so that a large primitive is still drawn rather than dropped, warning through the given flag when that happens.
 */
int32 GetBatchPrimitiveCount(const FGeometryScene& InGeometryScene, int32 InFirstPrimitive, bool& bInOutWarnedLargePrimitive);

/** Warns through the given flag if the primitive at the given index cannot fit a batch on its own, for drawers that never batch it with another. */
void WarnIfPrimitiveExceedsBatch(const FGeometryScene& InGeometryScene, int32 InPrimitiveIndex, bool& bInOutWarnedLargePrimitive);

/**
 * Adds the triangles of a run of primitives into the given batched elements, rebased so the run's vertices start at zero.
 * The run has to come from GetBatchPrimitiveCount, which keeps it within one batch unless a single primitive cannot fit one.
 */
void AddPrimitives_RenderThread(FBatchedElements* InBatchedElements, const FGeometryScene& InGeometryScene, const FSlateSceneDrawParams& InDrawParams, ESimpleElementBlendMode InBlendMode, int32 InFirstPrimitive, int32 InPrimitiveCount);

/** Adds the triangles of the geometry scene as lines (wireframe) into the given batched elements */
void AddPrimitivesWireframe_RenderThread(FBatchedElements* InBatchedElements, const FGeometryScene& InGeometryScene, const FSlateSceneDrawParams& InDrawParams);

/**
 * Gets how many of the selected primitives starting at the given one fit in a single batch.
 * Always at least one, so that a large primitive is still drawn rather than dropped, warning through the given flag when that happens.
 */
int32 GetBatchSelectedCount(const FGeometryScene& InGeometryScene, TConstArrayView<int32> InSelectedPrimitives, int32 InFirstSelected, bool& bInOutWarnedLargePrimitive);

/**
 * Adds the triangles of a run of selected primitives into the given batched elements, packed so the run's vertices start at zero.
 * The run has to come from GetBatchSelectedCount, which keeps it within one batch unless a single primitive cannot fit one.
 */
void AddSelectedPrimitives_RenderThread(FBatchedElements* InBatchedElements, const FGeometryScene& InGeometryScene, const FSlateSceneDrawParams& InDrawParams, TConstArrayView<int32> InSelectedPrimitives, int32 InFirstSelected, int32 InSelectedCount);

} // UE::Doodle
