// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DoodleScene.h"
#include "DoodleSlateCanvasDrawer.h"
#include "DoodleSlateCanvasMarquee.h"
#include "DoodleView.h"
#include "Geometry/DoodleGeoScene.h"
#include "Tools/DoodleSlateTool.h"
#include "Widgets/SLeafWidget.h"

#define UE_API DOODLESLATE_API

namespace UE::Doodle
{

/** Slate elements scene data to draw the scene */
struct FSlateSceneInstance
{
	/** Drawer for the geometry scene */
	TSharedPtr<FSlateCanvasDrawer> CanvasDrawer;

	/** Copy of the source scene with view transform applied */
	FDoodleScene ViewScene;

	/** All the geometry primitives to draw */
	FGeometryPrimitives GeometryPrimitives;

	/**
	 * Generated geometry scene containing the triangles and vertices.
	 * Immutable so that it can be safely shared with the canvas drawer.
	 */
	TSharedRef<const FGeometryScene> GeometryScene = MakeShared<FGeometryScene>();

	/** Caches the geometry scene primitives to skip geometry building on primitives that have not changed. */
	FGeometryCache GeometryCache;

	/** Transform the last geometry was built through, or unset if not yet built */
	TOptional<FViewTransform> GeometryTransform;

	/** Last draw parameters used for this instance. Used to determine whether the view point of the scene has changed. */
	FSlateSceneDrawParams DrawParams;

	/** Change id of the scene. Used to determine whether the structure of the scene has changed. */
	mutable TOptional<FGuid> SceneChangeId;

	/** Bounding box of the selection in the space the geometry was built in, or invalid if there is no selection */
	FBox2f SelectionBoundingBox;
};

/** Slate widget to view or draw a doodle scene */
class SSlateCanvas : public SLeafWidget
{
public:
	using Super = SLeafWidget;

	SLATE_BEGIN_ARGS(SSlateCanvas) {}
		SLATE_EVENT(TDelegate<const FDoodleScene*()>, GetScene)
		SLATE_EVENT(TDelegate<void(FText, TFunctionRef<bool(FDoodleScene&)>)>, OnModifyScene)
		SLATE_EVENT(FSimpleDelegate, OnBeginMoveSelection)
		SLATE_EVENT(FSimpleDelegate, OnEndMoveSelection)
		SLATE_ATTRIBUTE(FVector2f, DesiredSize);
		SLATE_ATTRIBUTE(ESizeMode, SizeMode);
		SLATE_ATTRIBUTE(FLinearColor, SelectionColor)
	SLATE_END_ARGS()

	UE_API virtual ~SSlateCanvas() override;

	UE_API void Construct(const FArguments& InArgs);

	/** Returns whether this canvas is currently in 'cinematic' mode. */
	bool IsCinematicMode() const
	{
		return bCinematicMode;
	}

	/** Sets this canvas to be in 'cinematic' mode or not. Cinematic mode disables drawing cursor and selection outlines. */
	UE_API void SetCinematicMode(bool bInCinematicMode);

	/** Sets a new tool as current */
	UE_API void SetCurrentTool(FSlateTool&& InTool);

	/** Sets the settings the tool should use. Only updates on tool start. */
	UE_API void SetToolSettings(FSlateToolSettings InSettings);

	/** Delete selected primitives */
	UE_API void RemoveSelectedPrimitives();

protected:
	//~ Begin SWidget
	UE_API virtual int32 OnPaint(const FPaintArgs& InArgs, const FGeometry& InAllottedGeometry, const FSlateRect& InCullingRect, FSlateWindowElementList& OutDrawElements, int32 InLayerId, const FWidgetStyle& InWidgetStyle, bool bInParentEnabled) const override;
	UE_API virtual FVector2D ComputeDesiredSize(float InLayoutScaleMultiplier) const override;
	UE_API virtual FReply OnMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	UE_API virtual void OnMouseEnter(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	UE_API virtual FReply OnMouseMove(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	UE_API virtual FReply OnMouseButtonUp(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	UE_API virtual void OnMouseCaptureLost(const FCaptureLostEvent& InCaptureLostEvent) override;
	UE_API virtual FCursorReply OnCursorQuery(const FGeometry& InGeometry, const FPointerEvent& InCursorEvent) const override;
	//~ End SWidget

private:
	enum class ESelectionBehavior : uint8
	{
		Set,
		Append,
		Remove,
	};
	enum class ESelectionHitTest : uint8
	{
		/**
		 * Overlap test will only get the first selection overlapping (highest draw order)
		 * instead of all the overlapping primitives. Only used for point selections.
		 */
		Single,
		Multi,
	};
	/**
	 * Returns the selection behavior to use given a mouse event.
	 * E.g. Holding CTRL returns Append, holding ALT returns Remove. Holding both just gets the first one handled (i.e. CTRL)
	 */
	static ESelectionBehavior GetSelectionBehavior(const FPointerEvent& InMouseEvent);

	/** Returns true if a given mouse event should be considered by this widget */
	bool ShouldProcessMouseEvent(const FPointerEvent& InMouseEvent) const;

	/** Updates the last known cursor position from the given pointer event */
	void UpdateCursorPosition(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent);

	/** Called to handle selection on mouse button down */
	FReply OnSelectionMouseButtonDown(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent);

	/** Called to handle selection on mouse move */
	FReply OnSelectionMouseMove(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent);

	/** Called to handle selection on mouse button up */
	FReply OnSelectionMouseButtonUp(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent);

	/** Returns true if the selections are being moved/translated */
	bool IsMovingSelection() const;

	/** Called to begin moving/translating the selections*/
	void BeginMoveSelection();

	/** Called when moving/translating the selections has ended */
	void EndMoveSelection();

	/** Modifies the selected primitive(s) that overlap the selection hit box. */
	void ModifySelection(FBox2f InSelectionHitBox, ESelectionBehavior InBehavior, ESelectionHitTest InHitTest);

	/** Called to modify the scene */
	void ModifyScene(FText InDescription, TFunctionRef<bool(FDoodleScene&)> InFunc);

	/** Resets the draw order to be the maximum draw order in the given scene */
	void ResetDrawOrder();

	/** Determines whether a custom cursor should be drawn */
	bool ShouldPaintCustomCursor() const;

	/** Paints a circular cursor to indicate brush color and size */
	void PaintCustomCursor(const FGeometry& InAllottedGeometry, FSlateWindowElementList& OutDrawElements, int32 InLayerId) const;

	/** Gets the size mode for drawing the canvas into the viewport space */
	ESizeMode GetSizeMode() const;

	FViewTransform MakeViewTransform(const FGeometry& InGeometry, const FDoodleScene& InScene) const;

	/** Transforms a screen space point into view box space */
	FVector2f GetViewBoxPoint(const FGeometry& InGeometry, FVector2d InScreenPosition) const;

	/** Makes the context for the draw tools */
	FSlateToolContext MakeToolContext(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent);

	/** Returns the scene draw params based on the given geometry and culling rect. */
	FSlateSceneDrawParams MakeDrawParams(const FGeometry& InGeometry, const FSlateRect& InCullingRect) const;

	/** Returns a pointer to the source scene (const) that is provided */
	const FDoodleScene* GetScene() const;

	/** Resets the preview primitives data */
	void ResetPreviewScene();

	/** Called to update the preview scene view box to match the source's */
	void UpdatePreviewScene();

	/** Delegate to retrieve the scene this widget uses */
	TDelegate<const FDoodleScene*()> GetSceneDelegate;

	/** Called when modifying the scene */
	TDelegate<void(FText, TFunctionRef<bool(FDoodleScene&)>)> OnModifyScene;

	/** Desired size of the canvas */
	TAttribute<FVector2f> DesiredSize;

	/** Size mode of the canvas */
	TAttribute<ESizeMode> SizeMode;

	/** Color of the selection outline */
	TAttribute<FLinearColor> SelectionColor;

	/** The latest tool that was set */
	FSlateTool CurrentTool;

	/** Marquee for selection */
	FSlateCanvasMarquee SelectionMarquee;

	/** Contains the data to draw the scene (cached geometry, etc.) */
	mutable FSlateSceneInstance Instance;

	/** Temporary scene to draw the primitives from the active tool until commit, where they're moved to the actual scene data */
	FDoodleScene PreviewScene;

	/** Contains the data to draw the preview scene (cached geometry, etc.) */
	mutable FSlateSceneInstance PreviewInstance;

	/** Tool settings to use */
	FSlateToolSettings ToolSettings;

	/** Ids of the currently selected primitives, rendered with a selection outline. */
	TSet<FGuid> SelectedIds;

	/** Last known cursor position in this widget's local space, used when drawing the brush cursor */
	FVector2f CursorPosition = FVector2f::ZeroVector;

	/** Local-space position where the current selection press started, used to detect a marquee drag */
	FVector2f SelectionStartPosition = FVector2f::ZeroVector;

	/** Delegate called when selections start being moved */
	FSimpleDelegate OnBeginMoveSelection;

	/** Delegate called when selection movement has ended*/
	FSimpleDelegate OnEndMoveSelection;

	/** Set to true when the move selection should be done when mouse dragging */
	bool bPendingMoveSelections = false;

	/** Determines whether selections are currently being moved/translated*/
	bool bMovingSelections = false;

	/**
	 * Sets whether we're in 'cinematic' mode (e.g. during a capture).
	 * This disables painting cursor, and selection outline.
	 */
	bool bCinematicMode = false;

	/** Draw-order counter incremented when drawing a primitive */
	uint32 CurrentDrawOrder = 0;
};

} // UE::Doodle

#undef UE_API
