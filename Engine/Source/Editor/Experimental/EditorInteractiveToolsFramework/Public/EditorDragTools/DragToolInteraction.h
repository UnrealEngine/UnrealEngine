// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "BaseBehaviors/BehaviorTargetInterfaces.h"
#include "Editor.h"
#include "Behaviors/ViewportClickDragBehavior.h"
#include "ViewportInteractions/ViewportInteraction.h"

#include "DragToolInteraction.generated.h"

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
DECLARE_MULTICAST_DELEGATE(FOnOnViewportChangeToolToggleDelegate)

/**
 * Returns true if ITF-based drag tools should be used.
 * If an ITF version of a drag tool is not available yet, legacy will be used.
 */
EDITORINTERACTIVETOOLSFRAMEWORK_API bool UseEditorDragTools();
EDITORINTERACTIVETOOLSFRAMEWORK_API bool IsViewportChangeToolEnabled();

EDITORINTERACTIVETOOLSFRAMEWORK_API FOnEditorDragToolsToggleDelegate& OnEditorDragToolsActivated();
EDITORINTERACTIVETOOLSFRAMEWORK_API FOnEditorDragToolsToggleDelegate& OnEditorDragToolsDeactivated();

EDITORINTERACTIVETOOLSFRAMEWORK_API FOnOnViewportChangeToolToggleDelegate& OnViewportChangeToolActivated();
EDITORINTERACTIVETOOLSFRAMEWORK_API FOnOnViewportChangeToolToggleDelegate& OnViewportChangeToolDeactivated();

// In case New TRS Gizmos are enabled, we need Mouse Drag + Key modifier Drag Tools Behaviors to be processed before
// the Gizmo ones, and also before viewport interactions - otherwise Drag Behaviors will never be triggered. See:
// * UTransformGizmo::SetupBehaviors()			[DEFAULT_GIZMO_PRIORITY]
// * UTransformGizmo::SetupIndirectBehaviors()	[DEFAULT_GIZMO_PRIORITY - 1]

static constexpr int HANDLED_BEFORE_VIEWPORT_INTERACTIONS =
	UE::Editor::ViewportInteractions::VIEWPORT_INTERACTIONS_DEFAULT_PRIORITY - 1;

// Conversely, tools which are activated with just mouse buttons input (no key modifiers, mouse drag behavior only) need to be processed after Gizmo Behaviors
static constexpr int HANDLED_AFTER_GIZMO_PRIORITY = FInputCapturePriority::DEFAULT_GIZMO_PRIORITY + 1;

static constexpr int DRAG_TOOLS_DEFAULT_PRIORITY = HANDLED_BEFORE_VIEWPORT_INTERACTIONS - 10;
static constexpr int DRAG_TOOLS_LOW_PRIORITY = HANDLED_BEFORE_VIEWPORT_INTERACTIONS - 1;

static constexpr int DUPLICATE_SELECTION_PRIORITY = DRAG_TOOLS_DEFAULT_PRIORITY;
static constexpr int FRUSTUM_SELECT_PRIORITY = DRAG_TOOLS_DEFAULT_PRIORITY;
static constexpr int VIEWPORT_CHANGE_PRIORITY = DRAG_TOOLS_DEFAULT_PRIORITY;
static constexpr int BOX_SELECT_PRIORITY = HANDLED_AFTER_GIZMO_PRIORITY;
static constexpr int MEASURE_PRIORITY = DRAG_TOOLS_LOW_PRIORITY;

} // namespace UE::Editor::DragTools

/**
 * The base class that all drag tools inherit from.
 * The drag tools implement special behaviors for the user clicking and dragging in a viewport.
 */
UCLASS(MinimalAPI, Transient)
class UDragToolInteraction : public UViewportInteraction, public IViewportClickDragBehaviorTarget
{
	GENERATED_BODY()

public:
	UDragToolInteraction();

	virtual void Initialize(UViewportInteractionsBehaviorSource* const InViewportInteractionsBehaviorSource) override;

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

	virtual void OnDragStart(const FInputDeviceRay& InDragStartPos) override {}
	virtual void OnDrag(const FInputDeviceRay& InDragPos) override {}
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
