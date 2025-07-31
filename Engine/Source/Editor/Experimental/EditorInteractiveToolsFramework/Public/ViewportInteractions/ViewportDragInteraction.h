// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "BaseBehaviors/BehaviorTargetInterfaces.h"
#include "ViewportInteraction.h"

#include "ViewportDragInteraction.generated.h"

class UClickDragInputBehavior;
class USingleClickOrDragInputBehavior;

/**
 * A base class which can be used to implement interactions based on mouse drag actions
 */
UCLASS(Transient, Abstract)
class EDITORINTERACTIVETOOLSFRAMEWORK_API UViewportDragInteraction
	: public UViewportInteraction
	, public IClickDragBehaviorTarget
{
	GENERATED_BODY()
public:
	UViewportDragInteraction();

	//~ Begin IClickDragBehaviorTarget
	virtual FInputRayHit CanBeginClickDragSequence(const FInputDeviceRay& InPressPos) override;
	virtual void OnClickPress(const FInputDeviceRay& InPressPos) override;
	virtual void OnClickDrag(const FInputDeviceRay& InDragPos) override;
	virtual void OnClickRelease(const FInputDeviceRay& InReleasePos) override;
	virtual void OnTerminateDragSequence() override {};
	//~ End IClickDragBehaviorTarget

	//~ Begin IModifierToggleBehaviorTarget
	virtual void OnForceEndCapture() override;
	//~ End IModifierToggleBehaviorTarget

	//~ Begin FViewportInputToolBase
	virtual void Initialize(UViewportInteractionsBehaviorSource* const InViewportInteractionsBehaviorSource) override;
	//~ End FViewportInputToolBase

	virtual void OnDragDelta(float InMouseDeltaX, float InMouseDeltaY)
	{
	}

	virtual bool CanBeActivated(const FInputDeviceState& InInputDeviceState = FInputDeviceState()) const
	{
		return IsEnabled();
	}

	/**
	 * Provides a click behavior target to be called when drag interaction fails
	 * @param InClickBehaviorTarget the Click behavior target responding to clicks
	 */
	void SetClickTarget(IClickBehaviorTarget* InClickBehaviorTarget);

protected:

	void SetClickOrDragPriority(int InPriority) const;
	
	/**
	 * Returns the state of the mouse button currently used by this Interaction. Left mouse by default, override for other buttons.
	 */
	virtual FDeviceButtonState GetActiveMouseButtonState(const FInputDeviceState& Input);

	TWeakObjectPtr<USingleClickOrDragInputBehavior> ClickOrDragInputBehavior;

	bool bIsDragging;
	int32 MouseX;
	int32 MouseY;
};
