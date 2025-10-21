// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Editor.h"
#include "Behaviors/ViewportClickDragBehavior.h"
#include "ViewportInteractions/ViewportInteraction.h"

#include "DragToolInteraction.generated.h"

#define UE_API EDITORINTERACTIVETOOLSFRAMEWORK_API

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
UE_API bool UseEditorDragTools();
UE_API bool IsViewportChangeToolEnabled();

UE_API FOnEditorDragToolsToggleDelegate& OnEditorDragToolsActivated();
UE_API FOnEditorDragToolsToggleDelegate& OnEditorDragToolsDeactivated();

UE_API FOnOnViewportChangeToolToggleDelegate& OnViewportChangeToolActivated();
UE_API FOnOnViewportChangeToolToggleDelegate& OnViewportChangeToolDeactivated();

// In case New TRS Gizmos are enabled, we need Mouse Drag + Key modifier Drag Tools Behaviors to be processed before
// the Gizmo ones, and also before viewport interactions - otherwise Drag Behaviors will never be triggered. See:
// * UTransformGizmo::SetupBehaviors()			[DEFAULT_GIZMO_PRIORITY]
// * UTransformGizmo::SetupIndirectBehaviors()	[DEFAULT_GIZMO_PRIORITY - 1]

static constexpr int HANDLED_BEFORE_VIEWPORT_INTERACTIONS =
	UE::Editor::ViewportInteractions::VIEWPORT_INTERACTIONS_DEFAULT_PRIORITY - 1;

// Conversely, tools which are activated with just mouse buttons input (no key modifiers, mouse drag behavior only) need to be processed after Gizmo Behaviors
static constexpr int HANDLED_AFTER_GIZMO_PRIORITY = FInputCapturePriority::DEFAULT_GIZMO_PRIORITY + 1;

static constexpr int DUPLICATE_SELECTION_PRIORITY = ViewportInteractions::DRAG_TOOLS_DEFAULT_PRIORITY;
static constexpr int FRUSTUM_SELECT_PRIORITY = ViewportInteractions::DRAG_TOOLS_DEFAULT_PRIORITY;
static constexpr int VIEWPORT_CHANGE_PRIORITY = ViewportInteractions::DRAG_TOOLS_DEFAULT_PRIORITY;
static constexpr int BOX_SELECT_PRIORITY = HANDLED_AFTER_GIZMO_PRIORITY;
static constexpr int MEASURE_PRIORITY = ViewportInteractions::DRAG_TOOLS_DEFAULT_PRIORITY;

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

	UE_API virtual void Initialize(UViewportInteractionsBehaviorSource* const InViewportInteractionsBehaviorSource) override;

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

	UE_API virtual void OnDragStart(const FInputDeviceRay& InDragStartPos) override {}
	UE_API virtual void OnDrag(const FInputDeviceRay& InDragPos) override {}
	UE_API virtual void OnDragEnd(const FInputDeviceRay& InDragEndPos) override;
	UE_API virtual void OnForceEndCapture() override;
	UE_API virtual void OnTerminateDragSequence() override;
	UE_API virtual void OnStateUpdated(const FInputDeviceState& InInputDeviceState) override;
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

#undef UE_API
