// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "BaseBehaviors/BehaviorTargetInterfaces.h"
#include "Editor.h"
#include "ToolContextInterfaces.h"
#include "Behaviors/ViewportClickDragBehavior.h"

class IEditorViewportClientProxy;
struct FWorldSelectionElementArgs;
class FCanvas;
class FEditorModeTools;
class FEditorViewportClient;
class FPrimitiveDrawInterface;
class FSceneView;
class FUICommandInfo;

/**
 * ITF related helper functions
 */
namespace UE::Editor::DragTools
{

DECLARE_MULTICAST_DELEGATE(FOnEditorDragToolsToggleDelegate)

/**
 * Returns true if ITF-based drag tools should be used.
 * If an ITF version of a drag tool is not available yet, legacy will be used.
 */
EDITORINTERACTIVETOOLSFRAMEWORK_API bool UseEditorDragTools();

EDITORINTERACTIVETOOLSFRAMEWORK_API FOnEditorDragToolsToggleDelegate& OnEditorDragToolsActivated();
EDITORINTERACTIVETOOLSFRAMEWORK_API FOnEditorDragToolsToggleDelegate& OnEditorDragToolsDeactivated();

constexpr int ShiftKeyMod = 1;
constexpr int AltKeyMod = 2;
constexpr int CtrlKeyMod = 3;

} // namespace UE::Editor::DragTools

/**
 * The base class that all drag tools inherit from.
 * The drag tools implement special behaviors for the user clicking and dragging in a viewport.
 */
class FEditorDragToolBehaviorTarget : public IViewportClickDragBehaviorTarget
{
public:
	FEditorDragToolBehaviorTarget(FEditorViewportClient* InEditorViewportClient);

	virtual void Render(const FSceneView* InView, FCanvas* InCanvas, EViewInteractionState InInteractionState)
	{
	}

	/**
	 * Rendering stub for 2D viewport drag tools.
	 */
	virtual void Render(FCanvas* Canvas)
	{
	}

	/** @return true if we are dragging */
	bool IsDragging() const
	{
		return bIsDragging;
	}

	/** Does this drag tool need to have the mouse movement converted to the viewport orientation? */
	bool bConvertDelta;

	//~ Begin IViewportClickDragBehaviorTarget
	virtual FInputRayHit CanBeginClickDragSequence(const FInputDeviceRay& InPressPos) override
	{
		return FInputRayHit();
	}

	virtual void OnDragStart(const FInputDeviceRay& InDragStartPos) override
	{
	}

	virtual void OnDrag(const FInputDeviceRay& InDragPos) override
	{
	}

	virtual void OnDragEnd(const FInputDeviceRay& InDragEndPos) override;

	virtual void OnForceEndCapture() override;

	virtual void OnTerminateDragSequence() override;

	virtual void OnStateUpdated(const FInputDeviceState& InInputDeviceState) override;
	//~ End IViewportClickDragBehaviorTarget

	DECLARE_MULTICAST_DELEGATE(FOnToolStateChange);
	FOnToolStateChange& OnActivateTool()
	{
		return OnToolActivatedDelegate;
	}
	FOnToolStateChange& OnDeactivateTool()
	{
		return OnToolDeactivatedDelegate;
	}

protected:
	virtual TArray<FEditorModeID> GetUnsupportedModes() { return {}; }

	bool IsCurrentModeSupported();

	UToolsContextCursorAPI* GetCursorAPI() const;

	FEditorModeTools* ModeTools;

	/** The start/end location of the current drag. */
	FVector Start, End;

	/** If true, the drag tool wants to be passed grid snapped values. */
	bool bUseSnapping;

	FInputDeviceState InputState;
	bool bIsDragging;

	FOnToolStateChange OnToolActivatedDelegate;
	FOnToolStateChange OnToolDeactivatedDelegate;

	IEditorViewportClientProxy* EditorViewportClientProxy;
};
