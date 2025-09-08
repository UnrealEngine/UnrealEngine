// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "BaseBehaviors/BehaviorTargetInterfaces.h"
#include "ViewportInteraction.h"

#include "ViewportDragInteraction.generated.h"

#define UE_API EDITORINTERACTIVETOOLSFRAMEWORK_API

class UClickDragInputBehavior;
class USingleClickOrDragInputBehavior;
class USingleDoubleClickOrDragBehavior;
class UViewportClickDragBehavior;

/**
 * A base class which can be used to implement interactions based on mouse drag actions
 */
UCLASS(MinimalAPI, Transient, Abstract)
class UViewportDragInteraction
	: public UViewportInteraction
	, public IClickDragBehaviorTarget
{
	GENERATED_BODY()
public:
	UE_API UViewportDragInteraction();

	//~ Begin IClickDragBehaviorTarget
	UE_API virtual FInputRayHit CanBeginClickDragSequence(const FInputDeviceRay& InPressPos) override;
	UE_API virtual void OnClickPress(const FInputDeviceRay& InPressPos) override;
	UE_API virtual void OnClickDrag(const FInputDeviceRay& InDragPos) override;
	UE_API virtual void OnClickRelease(const FInputDeviceRay& InReleasePos) override;
	virtual void OnTerminateDragSequence() override {};
	//~ End IClickDragBehaviorTarget

	//~ Begin IModifierToggleBehaviorTarget
	UE_API virtual void OnForceEndCapture() override;
	//~ End IModifierToggleBehaviorTarget

	//~ Begin FViewportInputToolBase
	UE_API virtual void Initialize(UViewportInteractionsBehaviorSource* const InViewportInteractionsBehaviorSource) override;
	//~ End FViewportInputToolBase

	virtual void OnDragDelta(float InMouseDeltaX, float InMouseDeltaY)
	{
	}

	virtual bool CanBeActivated(const FInputDeviceState& InInputDeviceState = FInputDeviceState()) const
	{
		return IsEnabled();
	}

protected:
	/**
	 * Returns the state of the mouse button currently used by this Interaction. Left mouse by default, override for other buttons.
	 */
	UE_API virtual FDeviceButtonState GetActiveMouseButtonState(const FInputDeviceState& Input);

	UE_API void EnableButton(const FKey& InButton) const;

	TWeakObjectPtr<UViewportClickDragBehavior> ViewportClickDragBehavior;

	bool bIsDragging;
	int32 MouseX;
	int32 MouseY;
};

#undef UE_API
