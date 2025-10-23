// Copyright Epic Games, Inc. All Rights Reserved.

#include "Behaviors/MultiButtonClickOrDragBehavior.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MultiButtonClickOrDragBehavior)

void UMultiButtonClickOrDragBehavior::Initialize()
{
	this->Initialize(this, this);
}

FInputRayHit UMultiButtonClickOrDragBehavior::IsHitByClick(const FInputDeviceRay& ClickPos)
{
	return IsHitByClickFunc(ClickPos);
}

void UMultiButtonClickOrDragBehavior::OnClicked(const FInputDeviceRay& ClickPos)
{
	return OnClickedFunc(ClickPos);
}

FInputRayHit UMultiButtonClickOrDragBehavior::CanBeginClickDragSequence(const FInputDeviceRay& PressPos)
{
	return CanBeginClickDragFunc(PressPos);
}

void UMultiButtonClickOrDragBehavior::OnClickPress(const FInputDeviceRay& PressPos)
{
	return OnClickPressFunc(PressPos);
}

void UMultiButtonClickOrDragBehavior::OnClickDrag(const FInputDeviceRay& DragPos)
{
	return OnClickDragFunc(DragPos);
}

void UMultiButtonClickOrDragBehavior::OnClickRelease(const FInputDeviceRay& ReleasePos)
{
	return OnClickReleaseFunc(ReleasePos);
}

void UMultiButtonClickOrDragBehavior::OnTerminateDragSequence()
{
	return OnTerminateFunc();
}

FInputCaptureRequest UMultiButtonClickOrDragBehavior::WantsCapture(const FInputDeviceState& InputState)
{
	bImmediatelyBeginDragInBeginCapture = false;
	bInDrag = false;	// should never be true here, but weird things can happen w/ focus

	if (IsAnyButtonDown(InputState) && (!ModifierCheckFunc || ModifierCheckFunc(InputState)) )
	{
		const FInputRayHit ClickHitResult = (ClickTarget) ? ClickTarget->IsHitByClick(GetDeviceRay(InputState)) : FInputRayHit();
		if (ClickHitResult.bHit)
		{
			return FInputCaptureRequest::Begin(this, EInputCaptureSide::Any, ClickHitResult.HitDepth);
		}
		else if (bBeginDragIfClickTargetNotHit || bTryBeginDragIfClickTargetNotHit)
		{
			const FInputRayHit DragHitResult = DragTarget->CanBeginClickDragSequence(GetDeviceRay(InputState));
			if (DragHitResult.bHit)
			{
				// Only *try* to begin capture, but return Ignore if we're not dragging
				if (bTryBeginDragIfClickTargetNotHit)
				{
					bImmediatelyBeginDragInBeginCapture = false;
					const FInputCaptureRequest Result = FInputCaptureRequest::Begin(this, EInputCaptureSide::Any, DragHitResult.HitDepth);
					// return bInDrag ? Result : FInputCaptureRequest::Ignore();
					UE_LOG(LogTemp, Warning, TEXT("Dragging?: %s"), bInDrag ? TEXT("true") : TEXT("false"));
					return Result;
				}
				// *Always* start a drag capture if not hit
				else
				{
					bImmediatelyBeginDragInBeginCapture = true;
					return FInputCaptureRequest::Begin(this, EInputCaptureSide::Any, DragHitResult.HitDepth);;
				}
			}
		}
	}

	return FInputCaptureRequest::Ignore();
}

FInputCaptureUpdate UMultiButtonClickOrDragBehavior::BeginCapture(const FInputDeviceState& InputState, EInputCaptureSide InSide)
{
	if (ClickTarget)
	{
		Modifiers.UpdateModifiers(InputState, ClickTarget);
	}

	if (DragTarget)
	{
		Modifiers.UpdateModifiers(InputState, DragTarget);
	}

	MouseDownPosition2D = InputState.Mouse.Position2D;
	MouseDownRay = InputState.Mouse.WorldRay;
	CaptureSide = InSide;
	bInDrag = false;

	OnStateUpdated(InputState);

	if (bImmediatelyBeginDragInBeginCapture)
	{
		bInDrag = true;
		OnClickDragPressInternal(InputState, InSide);
	}

	return FInputCaptureUpdate::Begin(this, EInputCaptureSide::Any);
}

FInputCaptureUpdate UMultiButtonClickOrDragBehavior::UpdateCapture(const FInputDeviceState& InputState, const FInputCaptureData& CaptureData)
{
	if (ClickTarget )
	{
		Modifiers.UpdateModifiers(InputState, ClickTarget);
	}

	if (DragTarget)
	{
		Modifiers.UpdateModifiers(InputState, DragTarget);
	}

	// We have to check the device before going further because we get passed captures from 
	// keyboard for modifier key press/releases, and those don't have valid ray data.
	if ((GetSupportedDevices() & InputState.InputDevice) == EInputDevices::None)
	{
		return FInputCaptureUpdate::Continue();
	}

	// check if mouse has moved far enough that we want to swap to drag behavior
	if (bInDrag == false)
	{
		const float MouseMovement = static_cast<float>(FVector2D::Distance(InputState.Mouse.Position2D, MouseDownPosition2D));
		if (MouseMovement > ClickDistanceThreshold)
		{
			FInputDeviceState StartInput = InputState;
			StartInput.Mouse.Position2D = MouseDownPosition2D;		// attempt to reconstruct the input state that would have existed in WantsCapture/BeginCapture
			StartInput.Mouse.WorldRay = MouseDownRay;
			if ( DragTarget )
			{
				FInputRayHit DragHitResult = DragTarget->CanBeginClickDragSequence(GetDeviceRay(StartInput));
				if (DragHitResult.bHit)
				{
					bInDrag = true;
					OnClickDragPressInternal(StartInput, CaptureSide);
				}
			}
		}
	}

	if (!IsAnyButtonDown(InputState)) 
	{
		if (bInDrag)
		{
			OnClickDragReleaseInternal(InputState, CaptureData);
			bInDrag = false;
		}
		else
		{
			if (ClickTarget && ClickTarget->IsHitByClick(GetDeviceRay(InputState)).bHit)
			{
				OnClickedInternal(InputState, CaptureData);
			}
		}

		return FInputCaptureUpdate::End();
	}

	if (DidAnyButtonChangeState(InputState))
	{
		OnStateUpdated(InputState);
	}

	if (bInDrag)
	{
		OnClickDragInternal(InputState, CaptureData);	
	}

	return FInputCaptureUpdate::Continue();
}

void UMultiButtonClickOrDragBehavior::EnableButton(const FKey& InButton)
{
	const int32 Index = (InButton == EKeys::LeftMouseButton) ? 0 :
					(InButton == EKeys::MiddleMouseButton) ? 1 :
					(InButton == EKeys::RightMouseButton) ? 2 : INDEX_NONE;
	if (ensure(Index != INDEX_NONE))
	{
		CapturedInputs[Index] = 1;
	}
}

void UMultiButtonClickOrDragBehavior::DisableButton(const FKey& InButton)
{
	const int32 Index = (InButton == EKeys::LeftMouseButton) ? 0 :
					(InButton == EKeys::MiddleMouseButton) ? 1 :
					(InButton == EKeys::RightMouseButton) ? 2 : INDEX_NONE;
	if (ensure(Index != INDEX_NONE))
	{
		CapturedInputs[Index] = 0;
	}
}

bool UMultiButtonClickOrDragBehavior::IsAnyButtonDown(const FInputDeviceState& InInput)
{
	if (InInput.IsFromDevice(EInputDevices::Mouse)) 
	{
		ActiveDevice = EInputDevices::Mouse;

		const FDeviceButtonState& Left = InInput.Mouse.Left;
		const FDeviceButtonState& Middle = InInput.Mouse.Middle;
		const FDeviceButtonState& Right = InInput.Mouse.Right;
		
		const bool bLeftDown = HandlesLeftMouseButton() ? Left.bDown : false;
		const bool bMiddleDown = HandlesMiddleMouseButton() ? Middle.bDown : false;
		const bool bRightDown = HandlesRightMouseButton() ? Right.bDown : false;
		
		return bLeftDown || bMiddleDown || bRightDown;
	}

	return false;
}

bool UMultiButtonClickOrDragBehavior::DidAnyButtonChangeState(const FInputDeviceState& InInput) const
{
	if (InInput.IsFromDevice(EInputDevices::Mouse))
	{
		const FDeviceButtonState& Left = InInput.Mouse.Left;
		const FDeviceButtonState& Middle = InInput.Mouse.Middle;
		const FDeviceButtonState& Right = InInput.Mouse.Right;

		const bool bLeftChanged = HandlesLeftMouseButton() ? Left.bPressed || Left.bReleased : false;
		const bool bMiddleChanged = HandlesMiddleMouseButton() ? Middle.bPressed || Middle.bReleased : false;
		const bool bRightChanged = HandlesRightMouseButton() ? Right.bPressed || Right.bReleased : false;

		return bLeftChanged || bMiddleChanged || bRightChanged;
	}

	return false;
}

bool UMultiButtonClickOrDragBehavior::HandlesLeftMouseButton() const
{
	return CapturedInputs[0] == 1;
}

bool UMultiButtonClickOrDragBehavior::HandlesMiddleMouseButton() const
{
	return CapturedInputs[1] == 1;
}

bool UMultiButtonClickOrDragBehavior::HandlesRightMouseButton() const
{
	return CapturedInputs[2] == 1;
}
