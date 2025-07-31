// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ViewportDragInteraction.h"

#include "ViewportMoveYawInteraction.generated.h"

class UViewportInteractionsBehaviorSource;

/**
 * Implements the LMB + Drag Horizontal plane move + Yaw interaction
 */
UCLASS(Transient)
class EDITORINTERACTIVETOOLSFRAMEWORK_API UViewportMoveYawInteraction
	: public UViewportDragInteraction
{
	GENERATED_BODY()

public:
	UViewportMoveYawInteraction();

	//~ Begin IClickDragBehaviorTarget
	virtual FInputRayHit CanBeginClickDragSequence(const FInputDeviceRay& InPressPos) override;
	virtual void OnClickPress(const FInputDeviceRay& PressPos) override;
	virtual void OnClickRelease(const FInputDeviceRay& ReleasePos) override;
	//~ End IClickDragBehaviorTarget

	//~ Begin UViewportDragInteraction
	virtual void OnDragDelta(float InMouseDeltaX, float InMouseDeltaY) override;
	virtual FDeviceButtonState GetActiveMouseButtonState(const FInputDeviceState& Input) override;
	virtual bool CanBeActivated(const FInputDeviceState& InInputDeviceState = FInputDeviceState()) const override;
	//~ End UViewportDragInteraction
};
