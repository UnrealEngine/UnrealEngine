// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "MouseWheelBehavior.h"
#include "MouseWheelModifierInputBehavior.generated.h"

/**
 * 
 */
UCLASS()
class INTERACTIVETOOLSFRAMEWORK_API UMouseWheelModifierInputBehavior : public UMouseWheelInputBehavior
{
	GENERATED_BODY()

public:
	virtual FInputCaptureRequest WantsCapture(const FInputDeviceState& InputState) override;
};
