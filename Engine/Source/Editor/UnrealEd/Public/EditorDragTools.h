// Copyright Epic Games, Inc. All Rights Reserved.


#pragma once

#include "BaseBehaviors/BehaviorTargetInterfaces.h"
#include "CoreMinimal.h"
#include "Editor.h"

class FCanvas;
class FEditorModeTools;
class FEditorViewportClient;
class FPrimitiveDrawInterface;
class FSceneView;
class FUICommandInfo;

/**
 * ITF related helper functions
 */
namespace UE::DragTools
{
/**
 * Returns true if ITF-based drag tools should be used.
 * If an ITF version of a drag tool is not available yet, legacy will be used.
 */
UNREALED_API bool UseITFTools();

/** Register/Activate available ITF-based drag tools for default ed mode ("Selection Mode") */
void RegisterDragTools(FEditorViewportClient* InViewportClient);

/** Deregisters/Deactivates ITF-based drag tools for default ed mode ("Selection Mode") */
void UnregisterDragTools(FEditorViewportClient* InViewportClient);

} // namespace UE::DragTools

/**
 * The base class that all drag tools inherit from.
 * The drag tools implement special behaviors for the user clicking and dragging in a viewport.
 *
 * Inheriting from IClickDragBehaviorTarget so that Drag Tools logic can be shared between legacy and ITF usage of the same tools
 */
class FDragTool : public IClickDragBehaviorTarget
{
public:
	UNREALED_API FDragTool(FEditorModeTools* InModeTools);
	virtual ~FDragTool() {}

	/**
	 * Updates the drag tool's end location with the specified delta.  The end location is
	 * snapped to the editor constraints if bUseSnapping is true.
	 *
	 * @param	InDelta		A delta of mouse movement.
	 */
	UNREALED_API virtual void AddDelta( const FVector& InDelta );

	/**
	 * Starts a mouse drag behavior.  The start location is snapped to the editor constraints if bUseSnapping is true.
	 *
	 * @param	InViewportClient	The viewport client in which the drag event occurred.
	 * @param	InStart				Where the mouse was when the drag started.
	 */
	UNREALED_API virtual void StartDrag(FEditorViewportClient* InViewportClient, const FVector& InStartWorld, const FVector2D& InStartScreen);

	/**
	 * Ends a mouse drag behavior (the user has let go of the mouse button).
	 */
	UNREALED_API virtual void EndDrag();
	virtual void Render3D(const FSceneView* View,FPrimitiveDrawInterface* PDI) {}
	virtual void Render(const FSceneView* View,FCanvas* Canvas) {}

	/**
	 * Rendering stub for 2D viewport drag tools.
	 */
	virtual void Render( FCanvas* Canvas ) {}

	/** @return true if we are dragging */
	bool IsDragging() const { return bIsDragging; }

	/** Does this drag tool need to have the mouse movement converted to the viewport orientation? */
	bool bConvertDelta;

	//~ Begin IModifierToggleBehaviorTarget
	virtual void OnUpdateModifierState(int InModifierID, bool bInIsOn) override;
	//~ End IModifierToggleBehaviorTarget

	//~ Begin IClickDragBehaviorTarget
	virtual FInputRayHit CanBeginClickDragSequence(const FInputDeviceRay& InPressPos) override
	{
		return FInputRayHit();
	}

	virtual void OnClickPress(const FInputDeviceRay& InPressPos) override
	{
	}

	virtual void OnClickDrag(const FInputDeviceRay& InDragPos) override
	{
	}

	virtual void OnClickRelease(const FInputDeviceRay& InReleasePos) override
	{
	}

	virtual void OnTerminateDragSequence() override
	{
	}
	//~ End IClickDragBehaviorTarget

	bool IsActivationChordPressed(const FInputChord& InChord) const;

	DECLARE_MULTICAST_DELEGATE(FOnToolStateChange);
	FOnToolStateChange& OnActivateTool() { return OnToolActivatedDelegate; }
	FOnToolStateChange& OnDeactivateTool() { return OnToolDeactivatedDelegate; }

protected:
	FEditorModeTools* ModeTools;

	/** The start/end location of the current drag. */
	FVector Start, End, EndWk;

	/** If true, the drag tool wants to be passed grid snapped values. */
	bool bUseSnapping;

	/** These flags store the state of various buttons that were pressed when the drag was started. */
	bool bAltDown;
	bool bShiftDown;
	bool bControlDown;
	bool bLeftMouseButtonDown;
	bool bRightMouseButtonDown;
	bool bMiddleMouseButtonDown;
	/** True if we are dragging */
	bool bIsDragging;

	FOnToolStateChange OnToolActivatedDelegate;
	FOnToolStateChange OnToolDeactivatedDelegate;
};
