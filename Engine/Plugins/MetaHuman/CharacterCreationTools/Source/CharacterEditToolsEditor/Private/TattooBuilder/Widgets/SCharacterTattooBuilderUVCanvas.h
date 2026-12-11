// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Input/Reply.h"
#include "Math/Box2D.h"
#include "InputCoreTypes.h"
#include "Math/Vector2D.h"
#include "Rendering/RenderingCommon.h"
#include "Styling/SlateBrush.h"
#include "TattooBuilder/CharacterTattooBuilderState.h"
#include "Tools/TattooBuilder/CharacterEditTattooBuilderTool.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "UObject/WeakObjectPtr.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SLeafWidget.h"

class FCharacterTattooBuilderViewModel;
class FUICommandList;
class UCharacterEditTattooBuilderTool;
class UTexture2D;

namespace UE::CharacterEditToolsEditor::Tattoo
{
	class FArtworkDragDropOp;
}

namespace UE::CharacterEditToolsEditor::Tattoo::Private
{
	class FPanHoldKeyInputProcessor;
}
struct FCharacterTattooBuilderCanvasLabel;

/**
 * The UV canvas of the model's active surface, with nearest-handle picking, resize preserving the grab offset, and atan2(cross, dot)
 * rotation to avoid an angle discontinuity.
 *
 * Geometry: Side = max(1, min(W-32, H-32)) * Zoom, Origin = (LocalSize - Side) / 2 + Pan; UV → local = Origin + UV * Side,
 * V down. Reads the model's working state and the view-model only; edits go through PreviewLayer / Commit / CancelPreview.
 *
 * Input: keys are FCharacterTattooBuilderCommands bound through the canvas command list (remappable in Keyboard Shortcuts);
 * mouse buttons, the pan hold key and the drag modifiers come from the view-model's input settings (config Input).
 *
 * Overlays: the surface config's anatomical labels ("Labels"), the authoring-UV triangle wireframe ("Mesh"), the island
 * guide edges ("Islands") and, when the selected layer is flagged for an ambiguous overlap on the current body, that body's
 * ambiguous regions hatched.
 *
 * Stamp footprints (the model's GetStampFootprints, textured with the artwork, alpha = opacity x feather) interleaved with UV
 * layers in stack order, behind the "Footprints" toggle; a click on a footprint selects its stamp. W/S/A/D (MapTransformCommands)
 * act on the selected layer. Library tiles (UE::CharacterEditToolsEditor::Tattoo::FArtworkDragDropOp) drop onto the atlas as UV layers.
 */
class SCharacterTattooBuilderUVCanvas : public SLeafWidget
{
public:
	/** What a press started. */
	enum class EDragMode : uint8
	{
		None,
		Move,
		Resize,
		Rotate,
		Pan,
	};

	/** Layer-local handle positions: rotate first, then corners and edge midpoints. */
	static constexpr int32 NumHandles = 9;
	static const FVector2D Handles[NumHandles];
	static constexpr int32 RotateHandleIndex = 0;
	/** Where the rotate handle goes when its usual place above the layer would leave the widget (below the bottom edge). */
	static const FVector2D FlippedRotateHandle;
	/** Pick radius in local Slate units (11 px at DPI scale 1; Slate local units already carry the DPI scale). */
	static constexpr double HandlePickRadius = 11.0;

	SLATE_BEGIN_ARGS(SCharacterTattooBuilderUVCanvas) {}
		SLATE_ARGUMENT(TWeakObjectPtr<UCharacterEditTattooBuilderTool>, Model)
		SLATE_ARGUMENT(TSharedPtr<FCharacterTattooBuilderViewModel>, ViewModel)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual ~SCharacterTattooBuilderUVCanvas() override;

	// Geometry (public for tests and the view toolbar).
	double GetSide(const FVector2D& InLocalSize) const;
	FVector2D GetOrigin(const FVector2D& InLocalSize) const;
	FVector2D LocalToUV(const FVector2D& InLocalSize, const FVector2D& InLocal) const;
	FVector2D UVToLocal(const FVector2D& InLocalSize, const FVector2D& InUV) const;
	FVector2D ScreenToUV(const FGeometry& InGeometry, const FVector2D& InScreen) const;

	/** Index into Handles of the nearest handle of InLayer within HandlePickRadius of InLocal, or INDEX_NONE. */
	int32 FindHandleAt(const FVector2D& InLocalSize, const FCharacterTattooBuilderLayer& InLayer, const FVector2D& InLocal) const;
	/**
	 * Layer-local position of handle InIndex as drawn and picked at InLocalSize. The rotate handle sits above the top edge, or
	 * below the bottom edge when the top one would be outside the widget (otherwise unreachable for a layer near the atlas top).
	 */
	FVector2D GetHandle(const FVector2D& InLocalSize, const FCharacterTattooBuilderLayer& InLayer, int32 InIndex) const;
	/** The rotate handle of InLayer is drawn below the layer at InLocalSize (see GetHandle). */
	bool IsRotateHandleFlipped(const FVector2D& InLocalSize, const FCharacterTattooBuilderLayer& InLayer) const;

	EDragMode GetDragMode() const;

	/** One label to draw: index into the labels, the text picked for its group, its centre in authoring UV. */
	struct FLabelLayout
	{
		int32 Label = INDEX_NONE;
		FText Text;
		FVector2D UV = FVector2D::ZeroVector;
	};
	/**
	 * Port of STattooEditor::DrawLabels, config-driven: per label the Long text if it fits Width * InSide * 1.35 (with 10 px
	 * padding), else Short, else none; a group shows only when all its labels fit, at the longest level they share. The only other
	 * additional priority rule is "palm/back beats hand" (group 3 shown hides group 2), inferred without hard-coded group ids: a group
	 * whose labels all nest inside a lower group's labels (UV width span contained, same row) hides that lower group while it shows.
	 * Overlapping groups are otherwise both drawn.
	 */
	static void LayoutLabels(TConstArrayView<FCharacterTattooBuilderCanvasLabel> InLabels, double InSide, TFunctionRef<FVector2D(const FText&)> InMeasure,
		TArray<FLabelLayout>& OutLayout);
	/** LayoutLabels measured with the label font of PaintLabels. */
	static void LayoutLabels(TConstArrayView<FCharacterTattooBuilderCanvasLabel> InLabels, double InSide, TArray<FLabelLayout>& OutLayout);
	/**
	 * Draws the atlas square at InOrigin (local) of InSide pixels: InGuide stretched over it, else a 16 x 16 checkerboard.
	 * Shared with the config's label preview, so it shows the guide as the canvas does. Returns the next free layer.
	 */
	static int32 PaintAtlasBackground(const FSlateBrush* InGuide, const FVector2D& InOrigin, double InSide, const FGeometry& InGeometry,
		FSlateWindowElementList& OutDrawElements, int32 InLayerId);
	/** Draws the UV triangles InTriangles (3 points each) as a faint wireframe over the atlas square at InOrigin. Returns the next free layer. */
	static int32 PaintMeshWireframe(TConstArrayView<FVector2f> InTriangles, const FVector2D& InOrigin, double InSide, const FGeometry& InGeometry,
		FSlateWindowElementList& OutDrawElements, int32 InLayerId);
	/** Draws InLayout (from LayoutLabels at InSide) over the atlas square at InOrigin. Returns the next free layer. */
	static int32 PaintLabels(TConstArrayView<FLabelLayout> InLayout, const FVector2D& InOrigin, double InSide, const FGeometry& InGeometry,
		FSlateWindowElementList& OutDrawElements, int32 InLayerId);
	/** Labels of the active surface as OnPaint lays them out at InLocalSize (empty when "Labels" is off). */
	void GetLabelLayout(const FVector2D& InLocalSize, TArray<FLabelLayout>& OutLayout) const;
	/** Authoring-UV regions drawn hatched: the current body's ambiguous regions while the selected layer is flagged for one. */
	void GetAmbiguousOverlayRegions(TArray<FBox2f>& OutRegions) const;
	/** Authoring-UV triangles of the "Mesh" wireframe (3 corners each; empty when "Mesh" is off or the surface has no data). */
	TConstArrayView<FVector2f> GetMeshTriangles() const;
	/** Stamp footprints of the active surface as the canvas draws them (empty when "Footprints" is off or nothing is ready). */
	void GetFootprints(TArray<FCharacterTattooBuilderStampFootprint>& OutFootprints) const;
	/** The visible stamp whose footprint covers InUV on the active surface (topmost in the stack), or an invalid Id. */
	FGuid FindFootprintAt(const FVector2D& InUV) const;
	/** Tests and benchmarks only: replaces the model's GetStampFootprints as the footprint source when set (null restores it). */
	void SetFootprintSource(TFunction<bool(FName /*Surface*/, TArray<FCharacterTattooBuilderStampFootprint>& /*OutFootprints*/)> InSource);
	/**
	 * Drops the cached footprints and their draw geometry (paint and hit tests read a cache instead of copying the model's
	 * footprints every time). The canvas calls it itself on OnOutputsUpdated, OnStampPreviewReady, view changes, active-surface and
	 * model revision changes; benchmarks call it to measure a rebuild.
	 */
	void InvalidateFootprints();
	/** Number of times the footprint source was asked since construction (tests: the cache is used between changes). */
	int32 GetFootprintQueryCount() const;

	/**
	 * Canvas drop of a library tile: a preset adds AddPresetLayer at InUV (preset defaults), other artwork AddUVLayer centred at
	 * InUV (the preset default width, height from the texture aspect). Selects the new layer. False (error reported) when refused.
	 */
	bool DropArtworkAt(UTexture2D* InArtwork, FName InPresetId, const FVector2D& InUV);
	/** While a library tile hovers over the atlas: its drop ghost centre and size in UV. */
	bool GetDropPreview(FVector2D& OutCenter, FVector2D& OutSize) const;

	/** Zooms by Step^InWheelDelta keeping the UV under InLocal fixed. */
	void ZoomAt(const FVector2D& InLocalSize, const FVector2D& InLocal, float InWheelDelta);
	/** Ends a live drag or pan (Esc): previews are dropped, the pan returns to its start. */
	void CancelGesture();

	//~Begin SWidget interface
	virtual FVector2D ComputeDesiredSize(float) const override;
	virtual bool SupportsKeyboardFocus() const override;
	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
		FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;
	virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseMove(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnMouseWheel(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual void OnMouseCaptureLost(const FCaptureLostEvent& CaptureLostEvent) override;
	virtual FReply OnKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;
	virtual FReply OnKeyUp(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;
	virtual void OnFocusLost(const FFocusEvent& InFocusEvent) override;
	virtual void OnDragEnter(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override;
	virtual void OnDragLeave(const FDragDropEvent& DragDropEvent) override;
	virtual FReply OnDragOver(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override;
	virtual FReply OnDrop(const FGeometry& MyGeometry, const FDragDropEvent& DragDropEvent) override;
	//~End SWidget interface

	/** FCharacterTattooBuilderCommands bound on this canvas: the layer and transform commands, the view toggles, FitView and CancelGesture. */
	const TSharedPtr<FUICommandList>& GetCommandList() const;

private:
	FName GetActiveSurface() const;
	/** The selected layer when it is a visible UV layer of the active surface. */
	bool GetEditableSelection(FCharacterTattooBuilderLayer& OutLayer) const;
	void UpdateDrag(const FVector2D& InUV, const FPointerEvent& InEvent) const;
	void BindCommands();
	void FitActiveView();
	void EndDrag();
	const FSlateBrush* GetTextureBrush(TNotNull<UTexture2D*> InTexture) const;
	void HandleViewChanged();
	void HandleModelOutputChanged();
	/** Drop ghost size in UV of InArtwork / InPresetId (the size DropArtworkAt adds). */
	FVector2D GetDropSize(const UTexture2D* InArtwork, FName InPresetId) const;
	/** Updates the drop ghost for InEvent over InGeometry; true when the operation is ours and over the atlas. */
	bool UpdateDropPreview(const FGeometry& InGeometry, const FDragDropEvent& InEvent);
	/** The drop operation is a library tile of this canvas's session. */
	bool AcceptsDrop(const TSharedPtr<UE::CharacterEditToolsEditor::Tattoo::FArtworkDragDropOp>& InOperation) const;
	/** The footprints of the active surface, refreshed from the source when the cache is stale (empty when "Footprints" is off). */
	const TArray<FCharacterTattooBuilderStampFootprint>& GetCachedFootprints() const;
	/** Outline loops (UV) of cached footprint InIndex, built on first use. */
	const TArray<TArray<FVector2f>>& GetCachedOutline(int32 InIndex) const;
	/** Draws active-surface UV layers and stamp footprints in mixed stack order; returns the next layer id. */
	int32 PaintLayers(const FCharacterTattooBuilderState& InWorking, FName InSurface, const FGeometry& InGeometry, const FVector2D& InOrigin, double InSide,
		FSlateWindowElementList& OutDrawElements, int32 InLayerId) const;

	TWeakObjectPtr<UCharacterEditTattooBuilderTool> Model;
	TSharedPtr<FCharacterTattooBuilderViewModel> ViewModel;
	FDelegateHandle ViewChangedHandle;
	FDelegateHandle OutputsUpdatedHandle;
	FDelegateHandle PreviewReadyHandle;
	FDelegateHandle ChangedHandle;
	FDelegateHandle ModelSelectionChangedHandle;
	TSharedPtr<FUICommandList> CommandList;
	TSharedPtr<UE::CharacterEditToolsEditor::Tattoo::Private::FPanHoldKeyInputProcessor> PanHoldKeyInputProcessor;

	// Gesture state (always from the press snapshot, no drift).
	EDragMode DragMode = EDragMode::None;
	FCharacterTattooBuilderLayer StartLayer;
	FVector2D StartUV = FVector2D::ZeroVector;
	int32 DragHandle = INDEX_NONE;
	FKey PanButton;
	FVector2D PanStartLocal = FVector2D::ZeroVector;
	FVector2D PanAtStart = FVector2D::ZeroVector;
	FName PanSurface;
	/** The input settings' PanHoldKey is held. */
	bool bPanHoldKeyDown = false;

	// Drop ghost (library tile over the atlas).
	TWeakObjectPtr<UTexture2D> DropArtwork;
	FName DropPreset;
	FVector2D DropUV = FVector2D::ZeroVector;

	mutable TMap<TWeakObjectPtr<UTexture2D>, FSlateBrush> Brushes;

	// Footprint cache.
	TFunction<bool(FName, TArray<FCharacterTattooBuilderStampFootprint>&)> FootprintSource;
	mutable TArray<FCharacterTattooBuilderStampFootprint> CachedFootprints;
	mutable TArray<TArray<TArray<FVector2f>>> CachedOutlines;
	mutable TBitArray<> CachedOutlineReady;
	mutable FName CachedFootprintSurface;
	mutable int64 CachedFootprintRevision = INDEX_NONE;
	mutable bool bFootprintsDirty = true;
	/** Bumped on every refresh of CachedFootprints (part of the draw cache key). */
	mutable uint64 FootprintGeneration = 0;
	mutable int32 FootprintQueries = 0;
	/** One textured draw of a footprint (at most FootprintTrianglesPerBatch triangles), in window space. */
	struct FFootprintBatch
	{
		int32 Footprint = INDEX_NONE;
		TArray<FSlateVertex> Vertices;
		TArray<SlateIndex> Indices;
	};
	/** What the cached batches were built for: reused while the footprints, the paint transform, the view and the drawn layers are unchanged. */
	struct FFootprintBatchKey
	{
		uint64 Generation = 0;
		FSlateRenderTransform Transform;
		FVector2f Origin = FVector2f::ZeroVector;
		float Side = 0.f;
		/** Per drawn footprint in draw order: (footprint index, opacity). */
		TArray<TPair<int32, float>> Draws;

		bool operator==(const FFootprintBatchKey& InOther) const;
	};
	mutable FFootprintBatchKey CachedBatchKey;
	mutable TArray<FFootprintBatch> CachedBatches;
	mutable bool bCachedBatchesValid = false;
};

/**
 * The canvas with its view toolbar (surface tabs, "Body texture"/"Islands"/"Mesh"/"Labels" toggles, zoom −/%/+/Fit) above and the
 * "Lock ratio" toggle and hint below. This is what a canvas host places (left panel in v1).
 */
class SCharacterTattooBuilderUVCanvasView : public SCompoundWidget
{
public:
	/**
	 * Minimum layout width while the tool is active: InModel's config Viewport.CanvasMinViewWidth (usable from a
	 * ~380 px left panel; narrower, the toolbar overlaps and the hint wraps), the struct default without a config. A narrower host scrolls the
	 * view horizontally instead of squeezing it.
	 */
	static float GetMinViewWidth(const UCharacterEditTattooBuilderTool* InModel);

	SLATE_BEGIN_ARGS(SCharacterTattooBuilderUVCanvasView) {}
		SLATE_ARGUMENT(TWeakObjectPtr<UCharacterEditTattooBuilderTool>, Model)
		SLATE_ARGUMENT(TSharedPtr<FCharacterTattooBuilderViewModel>, ViewModel)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	TSharedPtr<SCharacterTattooBuilderUVCanvas> GetCanvas() const;

private:
	TSharedRef<SWidget> MakeSurfaceTabs() const;
	void ZoomBy(float InSteps) const;
	/** Runs InCommand through the canvas command list (toolbar toggles share the commands' enable/check state). */
	void ExecuteCanvasCommand(const TSharedPtr<class FUICommandInfo>& InCommand) const;

	TWeakObjectPtr<UCharacterEditTattooBuilderTool> Model;
	TSharedPtr<FCharacterTattooBuilderViewModel> ViewModel;
	TSharedPtr<SCharacterTattooBuilderUVCanvas> Canvas;
};
