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
class FRenderTarget;
enum ESimpleElementBlendMode : int;

namespace UE::Doodle
{

struct FGeometryScene;
struct FSlateSceneDrawParams;

/** Gets the MSAA sample count to use */
uint16 GetMSAASampleCount();

/** Determines whether wireframes should be drawn by the drawers instead. */
bool IsDebugWireframeEnabled();

/** Allocates a render target on the graph that points an FCanvas at the given RDG texture. */
FRenderTarget* CreateCanvasRenderTarget(FRDGBuilder& InGraphBuilder, FRDGTexture* InTexture, FIntRect InRect);

/** Creates the multisampled scene color a drawer renders into, cleared to transparent. */
FRDGTextureMSAA CreateSceneColorMSAA(FRDGBuilder& InGraphBuilder, FRDGTexture* InOutputTexture, uint16 InMSAASampleCount);

/** Resolves the multisampled scene color and composites it over the given output texture. */
void AddMSAACompositePasses_RenderThread(FRDGBuilder& InGraphBuilder, const FRDGTextureMSAA& InSceneColorMSAA, FRDGTexture* InOutputTexture, const FSlateSceneDrawParams& InDrawParams);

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
