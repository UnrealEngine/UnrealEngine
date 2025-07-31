// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ViewportInteraction.h"
#include "BaseBehaviors/BehaviorTargetInterfaces.h"
#include "ViewportCameraSpeedMouseWheelInteraction.generated.h"

/**
 *
 */
UCLASS()
class EDITORINTERACTIVETOOLSFRAMEWORK_API UViewportCameraSpeedMouseWheelInteraction
	: public UViewportInteraction
	, public IMouseWheelBehaviorTarget
{
	GENERATED_BODY()
public:

	UViewportCameraSpeedMouseWheelInteraction();

	//~ Begin IMouseWheelBehaviorTarget
	virtual FInputRayHit ShouldRespondToMouseWheel(const FInputDeviceRay& CurrentPos) override;
	virtual void OnMouseWheelScrollUp(const FInputDeviceRay& CurrentPos) override;
	virtual void OnMouseWheelScrollDown(const FInputDeviceRay& CurrentPos) override;
	//~ Begin IMouseWheelBehaviorTarget

	/**
 * Increments the current camera speed using the specified change factor, e.g. Speed += Speed * UpdateFactor
 * @param InUpdateFactor positive or negative factor
 */
	void UpdateCameraSpeed(float InUpdateFactor) const;
};
