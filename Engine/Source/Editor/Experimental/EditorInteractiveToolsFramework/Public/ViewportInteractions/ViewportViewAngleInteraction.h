// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ViewportDragInteraction.h"

#include "ViewportViewAngleInteraction.generated.h"

/**
 * Implements the RMB + Drag interaction used to change the current Camera View angle
 */
UCLASS(Transient)
class EDITORINTERACTIVETOOLSFRAMEWORK_API UViewportViewAngleInteraction
	: public UViewportDragInteraction
{
	GENERATED_BODY()

public:
	UViewportViewAngleInteraction();

	//~ Begin IClickDragBehaviorTarget
	virtual FInputRayHit CanBeginClickDragSequence(const FInputDeviceRay& InPressPos) override;
	virtual void OnClickPress(const FInputDeviceRay& PressPos) override;
	virtual void OnClickRelease(const FInputDeviceRay& ReleasePos) override;
	//~ End IClickDragBehaviorTarget

	//~ Begin UViewportDragInteraction
	virtual void OnDragDelta(float InMouseDeltaX, float InMouseDeltaY) override;
	virtual FDeviceButtonState GetActiveMouseButtonState(const FInputDeviceState& Input) override;
	//~ End UViewportDragInteraction

	//~ Begin IModifierToggleBehaviorTarget
	virtual void OnUpdateModifierState(int ModifierID, bool bIsOn) override;
	//~ End IModifierToggleBehaviorTarget
};
