// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ViewportDragInteraction.h"

#include "ViewportOrbitInteraction.generated.h"

/**
 * Triggers orbiting around current viewport focus
 */
UCLASS(Transient)
class EDITORINTERACTIVETOOLSFRAMEWORK_API UViewportOrbitInteraction
	: public UViewportDragInteraction
{
	GENERATED_BODY()

public:
	UViewportOrbitInteraction();

	//~ Begin IClickDragBehaviorTarget
	virtual FInputRayHit CanBeginClickDragSequence(const FInputDeviceRay& InPressPos) override;
	virtual void OnClickPress(const FInputDeviceRay& InPressPos) override;
	virtual void OnClickRelease(const FInputDeviceRay& InReleasePos) override;
	//~ End IClickDragBehaviorTarget

	//~ Begin UViewportDragInteraction
	virtual void OnDragDelta(float InMouseDeltaX, float InMouseDeltaY) override;
	virtual bool CanBeActivated(const FInputDeviceState& InInputDeviceState = FInputDeviceState()) const override;
	//~ End UViewportDragInteraction
};
