// Copyright Epic Games, Inc. All Rights Reserved.

#include "PhysicsAsyncInputConsumer.h"

#include "EnhancedPlayerInput.h"
#include "GenericPlatform/GenericPlatformInputDeviceMapper.h"
#include "HAL/PlatformTime.h"
#include "InputCoreTypes.h"
#include "InputKeyEventArgs.h"
#include "PhysicsAsyncInputLog.h"

namespace PhysicsAsyncInput
{
	static FKey MouseButtonToKey(const EMouseButtons::Type Button)
	{
		switch (Button)
		{
		case EMouseButtons::Left:    return EKeys::LeftMouseButton;
		case EMouseButtons::Right:   return EKeys::RightMouseButton;
		case EMouseButtons::Middle:  return EKeys::MiddleMouseButton;
		case EMouseButtons::Thumb01: return EKeys::ThumbMouseButton;
		case EMouseButtons::Thumb02: return EKeys::ThumbMouseButton2;
		default:                     return EKeys::Invalid;
		}
	}
}

FPhysicsAsyncInputConsumer::FPhysicsAsyncInputConsumer(FString&& InDebugName, bool bInCoalesceAnalogAxis)
	: DebugName(MoveTemp(InDebugName))
	, DefaultKeyboardMouseDevice(IPlatformInputDeviceMapper::Get().GetDefaultInputDevice())
{
	bCoalesceAnalogAxisInput = bInCoalesceAnalogAxis;
}

void FPhysicsAsyncInputConsumer::SetTargetPlayerInput(UEnhancedPlayerInput* InPlayerInput)
{
	TargetPlayerInput = InPlayerInput;
}

void FPhysicsAsyncInputConsumer::SetUserFilter(FPlatformUserId InFilterUser, bool bInAcceptUserlessEvents)
{
	FilterUser = InFilterUser;
	bAcceptUserlessEvents = bInAcceptUserlessEvents;
}

void FPhysicsAsyncInputConsumer::DrainToPlayerInput(float InDrainDeltaSeconds)
{
	DrainDeltaSeconds = InDrainDeltaSeconds;

	UE::Input::FScopedAllowOffGameThreadInputEvaluation AllowOffGameThreadEvaluation;

	// Chaos may run each sim step on a different worker thread. drains are serialized by the
	// owning subsystem's evaluation lock, so re-claiming per drain is safe.
	ResetConsumerThreadClaim();
	ProcessQueuedEvents();
}

void FPhysicsAsyncInputConsumer::DiscardQueuedInput()
{
	ResetConsumerThreadClaim();
	DiscardQueuedEvents();
}

uint64 FPhysicsAsyncInputConsumer::GetLastPressEventCycles() const
{
	return LastPressEventCycles.load(std::memory_order_relaxed);
}

const TCHAR* FPhysicsAsyncInputConsumer::GetConsumerName() const
{
	return *DebugName;
}

void FPhysicsAsyncInputConsumer::DispatchKeyEvent(const FInputKeyEventArgs& Args, bool bIsPressEdge)
{
	if (TargetPlayerInput == nullptr)
	{
		return;
	}

	TargetPlayerInput->InputKey(Args);

	if (bIsPressEdge)
	{
		LastPressEventCycles.store(Args.EventTimestamp, std::memory_order_relaxed);
	}
}

bool FPhysicsAsyncInputConsumer::AcceptsDeviceUser(FPlatformUserId EventUser) const
{
	if (!EventUser.IsValid())
	{
		return bAcceptUserlessEvents;
	}
	return FilterUser.IsValid() && EventUser == FilterUser;
}

void FPhysicsAsyncInputConsumer::OnKeyDown(uint64 EventTimestamp, const FInputEventKeyDown& Event)
{
	if (!bAcceptUserlessEvents)
	{
		return;
	}

	const FKey Key = FInputKeyManager::Get().FindKeyFromCodes(static_cast<uint32>(Event.KeyCode), Event.CharacterCode);
	if (Key.IsValid())
	{
		DispatchKeyEvent(
			FInputKeyEventArgs(nullptr, DefaultKeyboardMouseDevice, Key, Event.bRepeat ? IE_Repeat : IE_Pressed, 1.0f, false, EventTimestamp),
			/*bIsPressEdge*/ !Event.bRepeat);
	}
}

void FPhysicsAsyncInputConsumer::OnKeyUp(uint64 EventTimestamp, const FInputEventKeyUp& Event)
{
	const FKey Key = FInputKeyManager::Get().FindKeyFromCodes(static_cast<uint32>(Event.KeyCode), Event.CharacterCode);
	if (Key.IsValid())
	{
		DispatchKeyEvent(
			FInputKeyEventArgs(nullptr, DefaultKeyboardMouseDevice, Key, IE_Released, 0.0f, false, EventTimestamp),
			/*bIsPressEdge*/ false);
	}
}

void FPhysicsAsyncInputConsumer::OnMouseDown(uint64 EventTimestamp, const FInputEventMouseDown& Event)
{
	if (!bAcceptUserlessEvents)
	{
		return;
	}

	const FKey Key = PhysicsAsyncInput::MouseButtonToKey(Event.Button);
	if (Key.IsValid())
	{
		DispatchKeyEvent(
			FInputKeyEventArgs(nullptr, DefaultKeyboardMouseDevice, Key, IE_Pressed, 1.0f, false, EventTimestamp),
			/*bIsPressEdge*/ true);
	}
}

void FPhysicsAsyncInputConsumer::OnMouseUp(uint64 EventTimestamp, const FInputEventMouseUp& Event)
{
	const FKey Key = PhysicsAsyncInput::MouseButtonToKey(Event.Button);
	if (Key.IsValid())
	{
		DispatchKeyEvent(
			FInputKeyEventArgs(nullptr, DefaultKeyboardMouseDevice, Key, IE_Released, 0.0f, false, EventTimestamp),
			/*bIsPressEdge*/ false);
	}
}

void FPhysicsAsyncInputConsumer::OnMouseDoubleClick(uint64 EventTimestamp, const FInputEventMouseDoubleClick& Event)
{
	if (!bAcceptUserlessEvents)
	{
		return;
	}

	const FKey Key = PhysicsAsyncInput::MouseButtonToKey(Event.Button);
	if (Key.IsValid())
	{
		DispatchKeyEvent(
			FInputKeyEventArgs(nullptr, DefaultKeyboardMouseDevice, Key, IE_DoubleClick, 1.0f, false, EventTimestamp),
			/*bIsPressEdge*/ true);
	}
}

void FPhysicsAsyncInputConsumer::OnMouseWheel(uint64 EventTimestamp, const FInputEventMouseWheel& Event)
{
	if (!bAcceptUserlessEvents)
	{
		return;
	}

	// The viewport client also does this, where we pulse a press/release in a single frame for the scroll wheel event.
	const FKey PulseKey = (Event.Delta > 0.0f) ? EKeys::MouseScrollUp : EKeys::MouseScrollDown;
	DispatchKeyEvent(FInputKeyEventArgs(nullptr, DefaultKeyboardMouseDevice, PulseKey, IE_Pressed, 1.0f, false, EventTimestamp), /*bIsPressEdge*/ true);
	DispatchKeyEvent(FInputKeyEventArgs(nullptr, DefaultKeyboardMouseDevice, PulseKey, IE_Released, 0.0f, false, EventTimestamp), /*bIsPressEdge*/ false);

	DispatchKeyEvent(
		FInputKeyEventArgs(nullptr, DefaultKeyboardMouseDevice, EKeys::MouseWheelAxis, Event.Delta, DrainDeltaSeconds, /*NumSamples*/ 1, EventTimestamp),
		/*bIsPressEdge*/ false);
}

void FPhysicsAsyncInputConsumer::OnRawMouseMove(uint64 EventTimestamp, const FInputEventRawMouseMove& Event)
{
	if (!bAcceptUserlessEvents)
	{
		return;
	}

	if (Event.X != 0)
	{
		DispatchKeyEvent(
			FInputKeyEventArgs(nullptr, DefaultKeyboardMouseDevice, EKeys::MouseX, static_cast<float>(Event.X), DrainDeltaSeconds, /*NumSamples*/ 1, EventTimestamp),
			/*bIsPressEdge*/ false);
	}

	if (Event.Y != 0)
	{
		// Raw mouse Y is screen-space (positive down); the MouseY axis is positive up, matching
		// the FSceneViewport delta accumulation the game-thread path goes through.
		DispatchKeyEvent(
			FInputKeyEventArgs(nullptr, DefaultKeyboardMouseDevice, EKeys::MouseY, static_cast<float>(-Event.Y), DrainDeltaSeconds, /*NumSamples*/ 1, EventTimestamp),
			/*bIsPressEdge*/ false);
	}
}

void FPhysicsAsyncInputConsumer::OnControllerAnalog(uint64 EventTimestamp, const FInputEventControllerAnalog& Event)
{
	if (!AcceptsDeviceUser(Event.PlatformUser))
	{
		return;
	}

	const FKey Key(Event.KeyName);
	DispatchKeyEvent(
		FInputKeyEventArgs(nullptr, Event.InputDevice, Key, Event.AnalogValue, DrainDeltaSeconds, /*NumSamples*/ 1, EventTimestamp),
		/*bIsPressEdge*/ false);
}

void FPhysicsAsyncInputConsumer::OnControllerButton(uint64 EventTimestamp, const FInputEventControllerButton& Event)
{
	if (Event.bPressed && !AcceptsDeviceUser(Event.PlatformUser))
	{
		return;
	}

	const FKey Key(Event.KeyName);
	const EInputEvent InputEvent = Event.bPressed ? (Event.bRepeat ? IE_Repeat : IE_Pressed) : IE_Released;
	DispatchKeyEvent(
		FInputKeyEventArgs(nullptr, Event.InputDevice, Key, InputEvent, Event.bPressed ? 1.0f : 0.0f, false, EventTimestamp),
		/*bIsPressEdge*/ Event.bPressed && !Event.bRepeat);
}

void FPhysicsAsyncInputConsumer::OnInputFlush(uint64 EventTimestamp, const FInputEventFlush& Event)
{
	if (TargetPlayerInput == nullptr)
	{
		return;
	}

	UE_LOGF(LogPhysicsAsyncInput, Log, "%ls: flushing pressed keys (%ls).", *DebugName, LexToString(Event.Reason));
	TargetPlayerInput->FlushPressedKeys();
}
