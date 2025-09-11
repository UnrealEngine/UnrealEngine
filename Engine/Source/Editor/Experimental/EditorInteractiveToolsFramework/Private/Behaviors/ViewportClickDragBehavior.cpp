// Copyright Epic Games, Inc. All Rights Reserved.

#include "Behaviors/ViewportClickDragBehavior.h"

void UViewportClickDragBehavior::SetDragConfirmedPriority(FInputCapturePriority InDragConfirmedPriority)
{
	DragConfirmedPriority = InDragConfirmedPriority;
}

FInputCapturePriority UViewportClickDragBehavior::GetPriority()
{
	if (const float* TraveledDistance = MouseTraveledDistance.GetPtrOrNull())
	{
		if (*TraveledDistance > ClickDistanceThreshold)
		{
			return DragConfirmedPriority;
		}
		return Super::GetPriority();
	}
	return NoCapturePriority;
}

FInputCaptureRequest UViewportClickDragBehavior::WantsCapture(const FInputDeviceState& InInputState)
{
	bInClickDrag = false;	// should never be true here, but weird things can happen w/ focus

	if (InInputState.IsFromDevice(EInputDevices::Mouse) && !HasButtonsDown(InInputState))
	{
		// We don't want this event, reset state
		MouseTraveledDistance = TOptional<float>();
		return FInputCaptureRequest::Ignore();
	}
	
	const bool bAnyButtonsPressed = AreAnyButtonsPressed(InInputState);
	const bool bModifiersValid = ModifierCheckFunc == nullptr || ModifierCheckFunc(InInputState);
	
	if (ModifierMode == EModifierMode::Continuous && !bModifiersValid)
	{
		return FInputCaptureRequest::Ignore();
	}
	
	if (!MouseTraveledDistance.IsSet())
	{
		if (!bAnyButtonsPressed && TriggerMode == ETriggerMode::Press)
		{
			return FInputCaptureRequest::Ignore();
		}
		if (bAnyButtonsPressed && ModifierMode == EModifierMode::OnInitialPress && !bModifiersValid)
		{
			return FInputCaptureRequest::Ignore();
		}
	}
	
	if (!MouseTraveledDistance.IsSet() && bAnyButtonsPressed)
	{
		// Traveled distance is 0.0f if mouse was just pressed
		MouseTraveledDistance = 0.0f;

		// Cache button down location
		MouseDownPosition = InInputState.Mouse.Position2D;
	}
	else
	{
		MouseTraveledDistance = static_cast<float>(FVector2D::Distance(InInputState.Mouse.Position2D, MouseDownPosition));
	}

	const FInputRayHit HitResult = CanBeginClickDragSequence(GetDeviceRay(InInputState));
	if (!HitResult.bHit)
	{
		return FInputCaptureRequest::Ignore();
	}
	
	return FInputCaptureRequest::Begin(this, EInputCaptureSide::Any, HitResult.HitDepth);
}

void UViewportClickDragBehavior::ForceEndCapture(const FInputCaptureData& CaptureData)
{
	MouseTraveledDistance = TOptional<float>();
}

bool UViewportClickDragBehavior::HasButtonsDown(const FInputDeviceState& InInput)
{
	if (InInput.IsFromDevice(EInputDevices::Mouse)) 
	{
		ActiveDevice = EInputDevices::Mouse;

		const FDeviceButtonState& Left = InInput.Mouse.Left;
		const FDeviceButtonState& Middle = InInput.Mouse.Middle;
		const FDeviceButtonState& Right = InInput.Mouse.Right;
		
		if (bRequireAllButtons)
		{
			return (!HandlesLeftMouseButton() || Left.bDown)
				&& (!HandlesMiddleMouseButton() || Middle.bDown)
				&& (!HandlesRightMouseButton() || Right.bDown);
		}

		return (HandlesLeftMouseButton() && Left.bDown)
				|| (HandlesMiddleMouseButton() && Middle.bDown)
				|| (HandlesRightMouseButton() && Right.bDown);
	}

	return false;
}

bool UViewportClickDragBehavior::AreAnyButtonsPressed(const FInputDeviceState& InInput)
{
	if (InInput.IsFromDevice(EInputDevices::Mouse)) 
	{
		ActiveDevice = EInputDevices::Mouse;

		const FDeviceButtonState& Left = InInput.Mouse.Left;
		const FDeviceButtonState& Middle = InInput.Mouse.Middle;
		const FDeviceButtonState& Right = InInput.Mouse.Right;

		return (HandlesLeftMouseButton() && Left.bPressed)
			|| (HandlesMiddleMouseButton() && Middle.bPressed)
			|| (HandlesRightMouseButton() && Right.bPressed);
	}

	return false;
}
