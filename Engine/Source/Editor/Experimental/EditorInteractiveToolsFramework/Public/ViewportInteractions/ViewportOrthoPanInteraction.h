// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ViewportDragInteraction.h"

#include "ViewportOrthoPanInteraction.generated.h"

/**
 * Implements panning for orthographic views. Holding Alt or Shift inverts the panning direction.
 */
UCLASS()
class EDITORINTERACTIVETOOLSFRAMEWORK_API UViewportOrthoPanInteraction : public UViewportDragInteraction
{
	GENERATED_BODY()

public:
	UViewportOrthoPanInteraction();

	//~ Begin IClickDragBehaviorTarget
	virtual FInputRayHit CanBeginClickDragSequence(const FInputDeviceRay& InPressPos) override;
	virtual void OnClickPress(const FInputDeviceRay& PressPos) override;
	virtual void OnClickRelease(const FInputDeviceRay& ReleasePos) override;
	//~ End IClickDragBehaviorTarget

	//~ Begin UViewportDragInteraction
	virtual void OnDragDelta(float InMouseDeltaX, float InMouseDeltaY) override;
	virtual FDeviceButtonState GetActiveMouseButtonState(const FInputDeviceState& Input) override;
	//~ End UViewportDragInteraction

	virtual bool CanBeActivated(const FInputDeviceState& InInputDeviceState = FInputDeviceState()) const override;
};
