// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "DoodleScene.h"
#include "DoodleView.h"
#include "Geometry/DoodleGeoScene.h"
#include "Math/IntRect.h"
#include "Math/Vector2D.h"
#include "Rendering/RenderingCommon.h"
#include "Templates/SharedPointer.h"

#define UE_API DOODLESLATE_API

class FBatchedElements;
class FRDGTexture;
enum ESimpleElementBlendMode : int;

namespace UE::Doodle
{

struct FGeometryBuilder;

/** Parameters needed to draw a scene to an output. */
struct FSlateSceneDrawParams
{
	UE_API bool Equals(const FSlateSceneDrawParams& InOther) const;

	/** Absolute (window-space) pixel rect the scene is drawn into. Maps to the canvas viewport. */
	FIntRect CanvasRect;

	/** Absolute pixel rect drawing is clipped to (canvas rect intersected with the culling rect). */
	FIntRect ClippingRect;

	/** The draw viewport in canvas pixels (local widget size scaled by the layout/DPI scale). */
	FViewport Viewport;

	/** Layout scale to apply when rendering the scene into the CanvasRect space. */
	float DPIScale = 1.f;

	/** Uniform scale to apply to the geometry */
	float GeometryScale = 1.f;

	/** Offset in viewport space to apply to the geometry, after GeometryScale */
	FVector2f GeometryOffset = FVector2f::ZeroVector;

	/** Color for the outline of the selected primitives */
	FLinearColor SelectionOutlineColor = FLinearColor::White;

	/** Thickness for the selection outline border */
	int32 SelectionOutlineThickness = 1;

	/** Determines whether selection should be drawn */
	bool bDrawSelectionOutline = true;

	/** How the scene's view box should be sized into the viewport. */
	ESizeMode SizeMode = ESizeMode::Stretch;
};

class FSlateCanvasDrawer : public ICustomSlateElement, public TSharedFromThis<FSlateCanvasDrawer>
{
public:
	UE_API FSlateCanvasDrawer();

	UE_API void SetDrawParams_RenderThread(FSlateSceneDrawParams InDrawParams);
	UE_API void SetGeometryScene_RenderThread(TSharedRef<const FGeometryScene> InGeometryScene);
	UE_API void SetSelectedPrimitives_RenderThread(TArray<int32> InSelectedPrimitives);

	//~ Begin ICustomSlateElement
	UE_API virtual void Draw_RenderThread(FRDGBuilder& InGraphBuilder, const FDrawPassInputs& InInputs) override;
	//~ End ICustomSlateElement

private:
	/** Adds the triangles of the scene as lines (wireframe) into the given batched elements */
	void AddPrimitivesWireframe_RenderThread(FBatchedElements* InBatchedElements);

	/**
	 * Returns how many primitives starting at the given one fit in a single batch.
	 * Always at least one, so that a large primitive is still drawn rather than dropped.
	 */
	int32 GetBatchPrimitiveCount(int32 InFirstPrimitive);

	/**
	 * Adds the triangles of a run of primitives into the given batched elements, rebased so the run's vertices start at zero.
	 * The run has to come from GetBatchPrimitiveCount, which keeps it within one batch unless a single primitive cannot fit one.
	 */
	void AddPrimitives_RenderThread(FBatchedElements* InBatchedElements, ESimpleElementBlendMode InBlendMode, int32 InFirstPrimitive, int32 InPrimitiveCount);

	/**
	 * Returns how many of the selected primitives starting at the given one fit in a single batch.
	 * Always at least one, so that a large primitive is still drawn rather than dropped.
	 */
	int32 GetBatchSelectedCount(int32 InFirstSelected);

	/**
	 * Adds the triangles of a run of selected primitives into the given batched elements, packed so the run's vertices start at zero.
	 * The run has to come from GetBatchSelectedCount, which keeps it within one batch unless a single primitive cannot fit one.
	 */
	void AddSelectedPrimitives_RenderThread(FBatchedElements* InBatchedElements, int32 InFirstSelected, int32 InSelectedCount);

	/**
	 * Warns that the primitive at the given index needs more of a batch than one can address, though it is drawn anyway.
	 * Only fires a log once on the first such primitive.
	 */
	void WarnLargePrimitive(int32 InPrimitiveIndex);

	/** Adds the render passes to draw an outline on the selected primitives */
	void AddSelectionOutlinePass_RenderThread(FRDGBuilder& InGraphBuilder, FRDGTexture* InOutputTexture, uint16 InMSAASampleCount);

	/** Render thread copy of how the draw should be performed */
	FSlateSceneDrawParams DrawParams;

	/** Immutable ref to the geometry scene to draw. */
	TSharedRef<const FGeometryScene> GeometryScene;

	/** Render thread copy of the selected geometry primitive indices */
	TArray<int32> SelectedPrimitives;

	/** Set to true while geometry scene is being accessed */
	bool bGeometrySceneGuard = false;

	/** Determines if a warning was already emitted to avoid spamming the log for a large primitive that cannot fit in a batch (still drawn).  */
	bool bWarnedLargePrimitive = false;
};

} // UE::Doodle

#undef UE_API
