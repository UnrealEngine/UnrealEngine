// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ViewportDragInteraction.h"

#include "ViewportPanInteraction.generated.h"

class UViewportInteractionsBehaviorSource;

/**
 * Implements the LMB + Drag Horizontal plane move + Yaw interaction
 */
UCLASS(Transient)
class EDITORINTERACTIVETOOLSFRAMEWORK_API UViewportPanInteraction : public UViewportDragInteraction
{
	GENERATED_BODY()

public:
	UViewportPanInteraction();

	//~ Begin IClickDragBehaviorTarget
	virtual FInputRayHit CanBeginClickDragSequence(const FInputDeviceRay& InPressPos) override;
	virtual void OnClickPress(const FInputDeviceRay& PressPos) override;
	virtual void OnClickRelease(const FInputDeviceRay& ReleasePos) override;
	//~ End IClickDragBehaviorTarget

	//~ Begin UViewportDragInteraction
	virtual void OnDragDelta(float InMouseDeltaX, float InMouseDeltaY) override;
	virtual FDeviceButtonState GetActiveMouseButtonState(const FInputDeviceState& Input) override;
	//~ End UViewportDragInteraction

private:
	// Pan direction can be inverted e.g. with a key modifier
	bool bMultiButtonPanInteraction = false;
};
