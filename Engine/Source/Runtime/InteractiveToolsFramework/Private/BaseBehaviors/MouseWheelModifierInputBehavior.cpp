// Copyright Epic Games, Inc. All Rights Reserved.

#include "BaseBehaviors/MouseWheelModifierInputBehavior.h"

FInputCaptureRequest UMouseWheelModifierInputBehavior::WantsCapture(const FInputDeviceState& InputState)
{
	if (InputState.Mouse.WheelDelta != 0 && (ModifierCheckFunc == nullptr || ModifierCheckFunc(InputState)))
	{
		if (InputState.Mouse.WheelDelta > 0)
		{
			Target->OnMouseWheelScrollUp(InputState);
		}
		else
		{
			Target->OnMouseWheelScrollDown(InputState);
		}
	}

	return FInputCaptureRequest::Ignore();
}
