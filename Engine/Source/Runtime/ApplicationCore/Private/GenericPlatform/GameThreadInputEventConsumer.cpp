// Copyright Epic Games, Inc. All Rights Reserved.

#include "GenericPlatform/GameThreadInputEventConsumer.h"

#include "GenericPlatform/GenericApplicationMessageHandler.h"
#include "Misc/TVariant.h"

FGameThreadInputEventConsumer::FGameThreadInputEventConsumer(const TSharedRef<FGenericApplicationMessageHandler>& InInnerHandler, bool bInCoalesceAnalogAxis)
	: InnerHandler(InInnerHandler)
{
	bCoalesceAnalogAxisInput = bInCoalesceAnalogAxis;
}

FGameThreadInputEventConsumer::~FGameThreadInputEventConsumer() = default;

const TCHAR* FGameThreadInputEventConsumer::GetConsumerName() const
{
	return TEXT("FGameThreadInputEventConsumer");
}

void FGameThreadInputEventConsumer::HandleInputEvent(const FGenericPlatformInputEvent& InEvent)
{
	// Forward the input events on to the associated inner message handler (Slate) 

	check(IsInGameThread());

	FGenericApplicationMessageHandler& Handler = InnerHandler.Get();

	::Visit([this, &Handler](const auto& Payload)
	{
		using T = std::decay_t<decltype(Payload)>;

		if constexpr (std::is_same_v<T, FInputEventKeyChar>)
		{
			Handler.OnKeyChar(Payload.Character, Payload.bRepeat);
		}
		else if constexpr (std::is_same_v<T, FInputEventKeyDown>)
		{
			Handler.OnKeyDown(Payload.KeyCode, Payload.CharacterCode, Payload.bRepeat);
		}
		else if constexpr (std::is_same_v<T, FInputEventKeyUp>)
		{
			Handler.OnKeyUp(Payload.KeyCode, Payload.CharacterCode, Payload.bRepeat);
		}
		else if constexpr (std::is_same_v<T, FInputEventMouseDown>)
		{
			if (Payload.CursorPos.IsSet())
			{
				Handler.OnMouseDown(Payload.Window.Pin(), Payload.Button, Payload.CursorPos.GetValue());
			}
			else
			{
				Handler.OnMouseDown(Payload.Window.Pin(), Payload.Button);
			}
		}
		else if constexpr (std::is_same_v<T, FInputEventMouseUp>)
		{
			if (Payload.CursorPos.IsSet())
			{
				Handler.OnMouseUp(Payload.Button, Payload.CursorPos.GetValue());
			}
			else
			{
				Handler.OnMouseUp(Payload.Button);
			}
		}
		else if constexpr (std::is_same_v<T, FInputEventMouseDoubleClick>)
		{
			if (Payload.CursorPos.IsSet())
			{
				Handler.OnMouseDoubleClick(Payload.Window.Pin(), Payload.Button, Payload.CursorPos.GetValue());
			}
			else
			{
				Handler.OnMouseDoubleClick(Payload.Window.Pin(), Payload.Button);
			}
		}
		else if constexpr (std::is_same_v<T, FInputEventMouseWheel>)
		{
			if (Payload.CursorPos.IsSet())
			{
				Handler.OnMouseWheel(Payload.Delta, Payload.CursorPos.GetValue());
			}
			else
			{
				Handler.OnMouseWheel(Payload.Delta);
			}
		}
		else if constexpr (std::is_same_v<T, FInputEventMouseMove>)
		{
			Handler.OnMouseMove();
		}
		else if constexpr (std::is_same_v<T, FInputEventRawMouseMove>)
		{
			Handler.OnRawMouseMove(Payload.X, Payload.Y);
		}
		else if constexpr (std::is_same_v<T, FInputEventCursorSet>)
		{
			Handler.OnCursorSet();
		}
		else if constexpr (std::is_same_v<T, FInputEventControllerAnalog>)
		{
			Handler.OnControllerAnalog(Payload.KeyName, ResolveEventPlatformUser(Payload.InputDevice, Payload.PlatformUser), Payload.InputDevice, Payload.AnalogValue);
		}
		else if constexpr (std::is_same_v<T, FInputEventControllerButton>)
		{
			const FPlatformUserId PlatformUser = ResolveEventPlatformUser(Payload.InputDevice, Payload.PlatformUser);
			if (Payload.bPressed)
			{
				Handler.OnControllerButtonPressed(Payload.KeyName, PlatformUser, Payload.InputDevice, Payload.bRepeat);
			}
			else
			{
				Handler.OnControllerButtonReleased(Payload.KeyName, PlatformUser, Payload.InputDevice, Payload.bRepeat);
			}
		}
		else if constexpr (std::is_same_v<T, FInputEventBeginGesture>)
		{
			Handler.OnBeginGesture();
		}
		else if constexpr (std::is_same_v<T, FInputEventEndGesture>)
		{
			Handler.OnEndGesture();
		}
		else if constexpr (std::is_same_v<T, FInputEventTouchGesture>)
		{
			Handler.OnTouchGesture(Payload.GestureType, Payload.Delta, Payload.WheelDelta, Payload.bIsDirectionInvertedFromDevice);
		}
		else if constexpr (std::is_same_v<T, FInputEventNativeGesture>)
		{
			const FPlatformUserId PlatformUser = ResolveEventPlatformUser(Payload.InputDevice, Payload.PlatformUser);
			switch (Payload.Phase)
			{
			case ENativeGesturePhase::Begin:
				Handler.OnNativeGestureBegin(Payload.GestureType, Payload.Delta, Payload.Value, Payload.bIsDirectionInvertedFromDevice, PlatformUser, Payload.InputDevice);
				break;
			case ENativeGesturePhase::Update:
				Handler.OnNativeGestureUpdate(Payload.GestureType, Payload.Delta, Payload.Value, Payload.bIsDirectionInvertedFromDevice, PlatformUser, Payload.InputDevice);
				break;
			case ENativeGesturePhase::End:
				Handler.OnNativeGestureEnd(Payload.GestureType, Payload.Delta, Payload.Value, Payload.bIsDirectionInvertedFromDevice, PlatformUser, Payload.InputDevice);
				break;
			}
		}
		else if constexpr (std::is_same_v<T, FInputEventTouch>)
		{
			const FPlatformUserId PlatformUser = ResolveEventPlatformUser(Payload.InputDevice, Payload.PlatformUser);
			switch (Payload.Phase)
			{
			case ETouchEventPhase::Started:
				Handler.OnTouchStarted(Payload.Window.Pin(), Payload.Location, Payload.Force, Payload.TouchIndex, PlatformUser, Payload.InputDevice);
				break;
			case ETouchEventPhase::Moved:
				Handler.OnTouchMoved(Payload.Location, Payload.Force, Payload.TouchIndex, PlatformUser, Payload.InputDevice);
				break;
			case ETouchEventPhase::Ended:
				Handler.OnTouchEnded(Payload.Location, Payload.TouchIndex, PlatformUser, Payload.InputDevice);
				break;
			case ETouchEventPhase::ForceChanged:
				Handler.OnTouchForceChanged(Payload.Location, Payload.Force, Payload.TouchIndex, PlatformUser, Payload.InputDevice);
				break;
			case ETouchEventPhase::FirstMove:
				Handler.OnTouchFirstMove(Payload.Location, Payload.Force, Payload.TouchIndex, PlatformUser, Payload.InputDevice);
				break;
			}
		}
		else if constexpr (std::is_same_v<T, FInputEventMotion>)
		{
			Handler.OnMotionDetected(Payload.Tilt, Payload.RotationRate, Payload.Gravity, Payload.Acceleration, ResolveEventPlatformUser(Payload.InputDevice, Payload.PlatformUser), Payload.InputDevice);
		}
		else if constexpr (std::is_same_v<T, FInputEventDeviceMappingChange>)
		{
			// There is no message handler function associated with this, its a device mapping change. Do nothing here
		}
		else if constexpr (std::is_same_v<T, FInputEventFlush>)
		{
			// Synthesized for mirror consumers (e.g. a physics-thread player input). The game thread
			// holds the authoritative state the flush originated from, so there is nothing to forward.
		}
		else
		{
			static_assert(sizeof(T) == 0, "FGameThreadInputEventConsumer::HandleInputEvent missing a variant case");
		}
	}, InEvent.Payload);
}
