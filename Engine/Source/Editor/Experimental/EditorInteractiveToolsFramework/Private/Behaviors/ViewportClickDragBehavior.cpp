// Copyright Epic Games, Inc. All Rights Reserved.

#include "Behaviors/ViewportClickDragBehavior.h"

#include "ViewportInteractions/ViewportInteractionsBehaviorSource.h"

void UViewportClickDragBehavior::Initialize(IViewportClickDragBehaviorTarget* InTarget)
{
	check(InTarget != nullptr);
	Target = InTarget;
}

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
	if (InInputState.IsFromDevice(EInputDevices::Mouse) && !HasButtonsDown(InInputState))
	{
		MouseTraveledDistance = TOptional<float>();
		return FInputCaptureRequest::Ignore();
	}
	
	const bool bAnyButtonsPressed = AreAnyButtonsPressed(InInputState);
	const bool bModifiersValid = IsModifiersStateValid(InInputState);
	
	if (ModifierMode == EModifierMode::Continuous && !bModifiersValid)
	{
		MouseTraveledDistance = TOptional<float>();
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
		// Make sure behavior knows we are not dragging yet
		bDragging = false;

		// Traveled distance is 0.0f if mouse was just pressed
		MouseTraveledDistance = 0.0f;

		// Cache button down location
		MouseDownPosition = InInputState.Mouse.Position2D;
	}
	else
	{
		MouseTraveledDistance = static_cast<float>(FVector2D::Distance(InInputState.Mouse.Position2D, MouseDownPosition));
	}

	const FInputRayHit HitResult = Target->CanBeginClickDragSequence(GetDeviceRay(InInputState));
	if (!HitResult.bHit)
	{
		return FInputCaptureRequest::Ignore();
	}
	
	return FInputCaptureRequest::Begin(this, EInputCaptureSide::Any, HitResult.HitDepth);
}

FInputCaptureUpdate UViewportClickDragBehavior::BeginCapture(const FInputDeviceState& InputState, EInputCaptureSide eSide)
{
	if (Target)
	{
		Target->OnBeginCapture(GetDeviceRay(InputState));
	}

	OnStateUpdatedInternal(InputState);
	return FInputCaptureUpdate::Begin(this, EInputCaptureSide::Any);
}

FInputCaptureUpdate UViewportClickDragBehavior::UpdateCapture(const FInputDeviceState& InputState, const FInputCaptureData& CaptureData)
{
	// This happens when a keyboard event is routed to the active mouse capture for updating modifier states
	// The behavior should always continue here so that subsequent mouse updates can end capture more correctly	
	if (!InputState.IsFromDevice(EInputDevices::Mouse))
	{
		return FInputCaptureUpdate::Continue();
	}

	MouseTraveledDistance = static_cast<float>(FVector2D::Distance(InputState.Mouse.Position2D, MouseDownPosition));

	if (!bDragging)
	{
		if (const float* TraveledDistance = MouseTraveledDistance.GetPtrOrNull())
		{
			if (*TraveledDistance > ClickDistanceThreshold)
			{
				OnDragStartInternal(InputState);

				// Do not start drag until ClickDistanceThreshold has been reached
				bDragging = true;
			}
		}
	}

	if (bDragging)
	{
		OnClickDragInternal(InputState, CaptureData);
	}

	// Make sure modifiers are still in a valid state if mode is continuous
	const bool bPassesModifiersCheck = ModifierMode == EModifierMode::Continuous ? IsModifiersStateValid(InputState) : true;
	const bool bPassesMouseButtonsCheck = InputState.InputDevice == EInputDevices::Mouse ? HasButtonsDown(InputState) : true;

	if (DidAnyButtonChangeState(InputState))
	{
		OnStateUpdatedInternal(InputState);
	}

	if (!bPassesMouseButtonsCheck || !bPassesModifiersCheck)
	{
		OnDragEndInternal(InputState, CaptureData);
		MouseTraveledDistance = TOptional<float>();
		bDragging = false;
		return FInputCaptureUpdate::End();
	}

	return FInputCaptureUpdate::Continue();
}

void UViewportClickDragBehavior::ForceEndCapture(const FInputCaptureData& CaptureData)
{
	MouseTraveledDistance = TOptional<float>();

	if (bDragging)
	{
		bDragging = false;
		OnDragEndInternal(FInputDeviceState(), CaptureData);
	}
}

void UViewportClickDragBehavior::EnableButton(const FKey& InButton)
{
	if (InButton.IsMouseButton() && !ActiveMouseButtons.Contains(InButton))
	{
		ActiveMouseButtons.Add(InButton);
	}
}

void UViewportClickDragBehavior::DisableButton(const FKey& InButton)
{
	if (InButton.IsMouseButton() && ActiveMouseButtons.Contains(InButton))
	{
		ActiveMouseButtons.Remove(InButton);
	}
}

bool UViewportClickDragBehavior::AreAnyButtonsReleased(const FInputDeviceState& InInput)
{
	if (InInput.IsFromDevice(EInputDevices::Mouse))
	{
		const FDeviceButtonState& Left = InInput.Mouse.Left;
		const FDeviceButtonState& Middle = InInput.Mouse.Middle;
		const FDeviceButtonState& Right = InInput.Mouse.Right;

		const bool bLeftReleased = IsLeftButtonActive() && Left.bReleased;
		const bool bMiddleReleased = IsMiddleButtonActive() && Middle.bReleased;
		const bool bRightReleased = IsRightButtonActive() && Right.bReleased;

		return bLeftReleased || bMiddleReleased || bRightReleased;
	}

	return false;
}

bool UViewportClickDragBehavior::DidAnyButtonChangeState(const FInputDeviceState& InInput) const
{
	if (InInput.IsFromDevice(EInputDevices::Mouse))
	{
		const FDeviceButtonState& Left = InInput.Mouse.Left;
		const FDeviceButtonState& Middle = InInput.Mouse.Middle;
		const FDeviceButtonState& Right = InInput.Mouse.Right;

		const bool bLeftChanged = IsLeftButtonActive() && (Left.bPressed || Left.bReleased);
		const bool bMiddleChanged = IsMiddleButtonActive() && (Middle.bPressed || Middle.bReleased);
		const bool bRightChanged = IsRightButtonActive() && (Right.bPressed || Right.bReleased);

		return bLeftChanged || bMiddleChanged || bRightChanged;
	}
	return false;
}

bool UViewportClickDragBehavior::IsModifiersStateValid(const FInputDeviceState& InInputState) const
{
	return ModifierCheckFunc == nullptr || ModifierCheckFunc(InInputState);
}

bool UViewportClickDragBehavior::HasButtonsDown(const FInputDeviceState& InInput)
{
	if (InInput.IsFromDevice(EInputDevices::Mouse)) 
	{
		const FDeviceButtonState& Left = InInput.Mouse.Left;
		const FDeviceButtonState& Middle = InInput.Mouse.Middle;
		const FDeviceButtonState& Right = InInput.Mouse.Right;
		
		if (bRequireAllButtons)
		{
			return (!IsLeftButtonActive() || Left.bDown)
				&& (!IsMiddleButtonActive() || Middle.bDown)
				&& (!IsRightButtonActive() || Right.bDown);
		}

		return (IsLeftButtonActive() && Left.bDown)
				|| (IsMiddleButtonActive() && Middle.bDown)
				|| (IsRightButtonActive() && Right.bDown);
	}

	return false;
}

bool UViewportClickDragBehavior::AreAnyButtonsPressed(const FInputDeviceState& InInput)
{
	if (InInput.IsFromDevice(EInputDevices::Mouse)) 
	{
		const FDeviceButtonState& Left = InInput.Mouse.Left;
		const FDeviceButtonState& Middle = InInput.Mouse.Middle;
		const FDeviceButtonState& Right = InInput.Mouse.Right;

		return (IsLeftButtonActive() && Left.bPressed)
			|| (IsMiddleButtonActive() && Middle.bPressed)
			|| (IsRightButtonActive() && Right.bPressed);
	}

	return false;
}

void UViewportClickDragBehavior::OnDragStartInternal(const FInputDeviceState& InputState)
{
	Target->OnDragStart(GetDeviceRay(InputState));
}

void UViewportClickDragBehavior::OnClickDragInternal(const FInputDeviceState& InputState, const FInputCaptureData& Data)
{
	Target->OnDrag(GetDeviceRay(InputState));
}

void UViewportClickDragBehavior::OnDragEndInternal(const FInputDeviceState& InputState, const FInputCaptureData& Data)
{
	Target->OnDragEnd(GetDeviceRay(InputState));
}

FInputDeviceRay UViewportClickDragBehavior::GetDeviceRay(const FInputDeviceState& input)
{
	if (input.IsFromDevice(EInputDevices::Mouse))
	{
		return FInputDeviceRay(input.Mouse.WorldRay, input.Mouse.Position2D);
	}

	return FInputDeviceRay(FRay(FVector::ZeroVector, FVector(0, 0, 1), true));
}

void UViewportClickDragBehavior::OnStateUpdatedInternal(const FInputDeviceState& InInputDeviceState)
{
	Target->OnStateUpdated(InInputDeviceState);
}

bool UViewportClickDragBehavior::IsLeftButtonActive() const
{
	return ActiveMouseButtons.Contains(EKeys::LeftMouseButton);
}

bool UViewportClickDragBehavior::IsMiddleButtonActive() const
{
	return ActiveMouseButtons.Contains(EKeys::MiddleMouseButton);
}

bool UViewportClickDragBehavior::IsRightButtonActive() const
{
	return ActiveMouseButtons.Contains(EKeys::RightMouseButton);
}
