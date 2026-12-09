// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "InputReplayRecordingMessageHandler.h"

#include "GenericPlatform/GenericApplication.h"
#include "GenericPlatform/GenericPlatformInputPump.h"
#include "GenericPlatform/ICursor.h"
#include "HAL/PlatformTime.h"
#include "Misc/AssertionMacros.h"

namespace UE::InputReplay::Private
{
	// Injection happens from the playback tick and recording wrappers are
	// called synchronously underneath it, all on the game thread. thread_local
	// so that if a platform ever violates the game-thread assumption, another
	// thread reads its own (false) scope instead of a torn cross-thread value.
	static thread_local bool GIsInInjectionScope = false;
}

FInputReplayInjectionScope::FInputReplayInjectionScope()
	: bPreviousValue(UE::InputReplay::Private::GIsInInjectionScope)
{
	UE::InputReplay::Private::GIsInInjectionScope = true;
}

FInputReplayInjectionScope::~FInputReplayInjectionScope()
{
	UE::InputReplay::Private::GIsInInjectionScope = bPreviousValue;
}

bool FInputReplayInjectionScope::IsInjecting()
{
	return UE::InputReplay::Private::GIsInInjectionScope;
}

FInputReplayRecordingMessageHandler::FInputReplayRecordingMessageHandler(const TSharedRef<FGenericApplicationMessageHandler>& InInnerHandler, const TWeakPtr<GenericApplication>& InApplication)
	: InnerHandler(InInnerHandler)
	, Application(InApplication)
{
}

bool FInputReplayRecordingMessageHandler::ShouldConsumeThisEvent() const
{
	return bConsumeRealInput && !FInputReplayInjectionScope::IsInjecting();
}

void FInputReplayRecordingMessageHandler::Record(FInputEventPayload&& Payload, const TOptional<FVector2D>& CursorSnapshot)
{
	if (Sink != nullptr)
	{
		FGenericPlatformInputEvent Event;
		Event.EventTimestamp = FPlatformTime::Cycles64();
		Event.Channel = FGenericPlatformInputPump::GetCurrentChannel();
		Event.Payload = MoveTemp(Payload);
		Sink->RecordRawInputEvent(Event, CursorSnapshot);
	}
}

TOptional<FVector2D> FInputReplayRecordingMessageHandler::SampleCursorPosition() const
{
	TSharedPtr<GenericApplication> App = Application.Pin();
	if (App.IsValid() && App->Cursor.IsValid())
	{
		return App->Cursor->GetPosition();
	}
	return TOptional<FVector2D>();
}

bool FInputReplayRecordingMessageHandler::OnKeyChar(const TCHAR Character, const bool IsRepeat)
{
	if (ShouldConsumeThisEvent())
	{
		return true;
	}
	FInputEventPayload Payload;
	Payload.Emplace<FInputEventKeyChar>(FInputEventKeyChar{ Character, IsRepeat });
	Record(MoveTemp(Payload));
	return InnerHandler->OnKeyChar(Character, IsRepeat);
}

bool FInputReplayRecordingMessageHandler::OnKeyDown(const int32 KeyCode, const uint32 CharacterCode, const bool IsRepeat)
{
	if (ShouldConsumeThisEvent())
	{
		return true;
	}
	FInputEventPayload Payload;
	Payload.Emplace<FInputEventKeyDown>(FInputEventKeyDown{ KeyCode, CharacterCode, IsRepeat });
	Record(MoveTemp(Payload));
	return InnerHandler->OnKeyDown(KeyCode, CharacterCode, IsRepeat);
}

bool FInputReplayRecordingMessageHandler::OnKeyUp(const int32 KeyCode, const uint32 CharacterCode, const bool IsRepeat)
{
	if (ShouldConsumeThisEvent())
	{
		// Forward releases even while consuming (presses are swallowed). A
		// key/button/touch that real hardware pressed before consumption began was
		// already forwarded to the inner handler; swallowing its release too would
		// leave it logically stuck down for the whole exclusive playback and never
		// released afterwards. A release with no matching downstream press is a
		// harmless no-op. Not recorded - the consumed hardware stays out of the file.
		return InnerHandler->OnKeyUp(KeyCode, CharacterCode, IsRepeat);
	}
	FInputEventPayload Payload;
	Payload.Emplace<FInputEventKeyUp>(FInputEventKeyUp{ KeyCode, CharacterCode, IsRepeat });
	Record(MoveTemp(Payload));
	return InnerHandler->OnKeyUp(KeyCode, CharacterCode, IsRepeat);
}

bool FInputReplayRecordingMessageHandler::OnMouseDown(const TSharedPtr<FGenericWindow>& Window, const EMouseButtons::Type Button)
{
	if (ShouldConsumeThisEvent())
	{
		return true;
	}
	FInputEventMouseDown Data;
	Data.Window = Window;
	Data.Button = Button;
	FInputEventPayload Payload;
	Payload.Emplace<FInputEventMouseDown>(MoveTemp(Data));
	Record(MoveTemp(Payload), SampleCursorPosition());
	return InnerHandler->OnMouseDown(Window, Button);
}

bool FInputReplayRecordingMessageHandler::OnMouseDown(const TSharedPtr<FGenericWindow>& Window, const EMouseButtons::Type Button, const FVector2D CursorPos)
{
	if (ShouldConsumeThisEvent())
	{
		return true;
	}
	FInputEventMouseDown Data;
	Data.Window = Window;
	Data.Button = Button;
	Data.CursorPos = CursorPos;
	FInputEventPayload Payload;
	Payload.Emplace<FInputEventMouseDown>(MoveTemp(Data));
	Record(MoveTemp(Payload));
	return InnerHandler->OnMouseDown(Window, Button, CursorPos);
}

bool FInputReplayRecordingMessageHandler::OnMouseUp(const EMouseButtons::Type Button)
{
	if (ShouldConsumeThisEvent())
	{
		// Forward releases while consuming; see OnKeyUp.
		return InnerHandler->OnMouseUp(Button);
	}
	FInputEventMouseUp Data;
	Data.Button = Button;
	FInputEventPayload Payload;
	Payload.Emplace<FInputEventMouseUp>(MoveTemp(Data));
	Record(MoveTemp(Payload), SampleCursorPosition());
	return InnerHandler->OnMouseUp(Button);
}

bool FInputReplayRecordingMessageHandler::OnMouseUp(const EMouseButtons::Type Button, const FVector2D CursorPos)
{
	if (ShouldConsumeThisEvent())
	{
		// Forward releases while consuming; see OnKeyUp.
		return InnerHandler->OnMouseUp(Button, CursorPos);
	}
	FInputEventMouseUp Data;
	Data.Button = Button;
	Data.CursorPos = CursorPos;
	FInputEventPayload Payload;
	Payload.Emplace<FInputEventMouseUp>(MoveTemp(Data));
	Record(MoveTemp(Payload));
	return InnerHandler->OnMouseUp(Button, CursorPos);
}

bool FInputReplayRecordingMessageHandler::OnMouseDoubleClick(const TSharedPtr<FGenericWindow>& Window, const EMouseButtons::Type Button)
{
	if (ShouldConsumeThisEvent())
	{
		return true;
	}
	FInputEventMouseDoubleClick Data;
	Data.Window = Window;
	Data.Button = Button;
	FInputEventPayload Payload;
	Payload.Emplace<FInputEventMouseDoubleClick>(MoveTemp(Data));
	Record(MoveTemp(Payload), SampleCursorPosition());
	return InnerHandler->OnMouseDoubleClick(Window, Button);
}

bool FInputReplayRecordingMessageHandler::OnMouseDoubleClick(const TSharedPtr<FGenericWindow>& Window, const EMouseButtons::Type Button, const FVector2D CursorPos)
{
	if (ShouldConsumeThisEvent())
	{
		return true;
	}
	FInputEventMouseDoubleClick Data;
	Data.Window = Window;
	Data.Button = Button;
	Data.CursorPos = CursorPos;
	FInputEventPayload Payload;
	Payload.Emplace<FInputEventMouseDoubleClick>(MoveTemp(Data));
	Record(MoveTemp(Payload));
	return InnerHandler->OnMouseDoubleClick(Window, Button, CursorPos);
}

bool FInputReplayRecordingMessageHandler::OnMouseWheel(const float Delta)
{
	if (ShouldConsumeThisEvent())
	{
		return true;
	}
	FInputEventMouseWheel Data;
	Data.Delta = Delta;
	FInputEventPayload Payload;
	Payload.Emplace<FInputEventMouseWheel>(MoveTemp(Data));
	Record(MoveTemp(Payload), SampleCursorPosition());
	return InnerHandler->OnMouseWheel(Delta);
}

bool FInputReplayRecordingMessageHandler::OnMouseWheel(const float Delta, const FVector2D CursorPos)
{
	if (ShouldConsumeThisEvent())
	{
		return true;
	}
	FInputEventMouseWheel Data;
	Data.Delta = Delta;
	Data.CursorPos = CursorPos;
	FInputEventPayload Payload;
	Payload.Emplace<FInputEventMouseWheel>(MoveTemp(Data));
	Record(MoveTemp(Payload));
	return InnerHandler->OnMouseWheel(Delta, CursorPos);
}

bool FInputReplayRecordingMessageHandler::OnMouseMove()
{
	if (ShouldConsumeThisEvent())
	{
		return true;
	}
	FInputEventPayload Payload;
	Payload.Emplace<FInputEventMouseMove>(FInputEventMouseMove());
	Record(MoveTemp(Payload), SampleCursorPosition());
	return InnerHandler->OnMouseMove();
}

bool FInputReplayRecordingMessageHandler::OnRawMouseMove(const int32 X, const int32 Y)
{
	if (ShouldConsumeThisEvent())
	{
		return true;
	}
	FInputEventPayload Payload;
	Payload.Emplace<FInputEventRawMouseMove>(FInputEventRawMouseMove{ X, Y });
	Record(MoveTemp(Payload));
	return InnerHandler->OnRawMouseMove(X, Y);
}

bool FInputReplayRecordingMessageHandler::OnCursorSet()
{
	if (ShouldConsumeThisEvent())
	{
		return true;
	}
	FInputEventPayload Payload;
	Payload.Emplace<FInputEventCursorSet>(FInputEventCursorSet());
	Record(MoveTemp(Payload), SampleCursorPosition());
	return InnerHandler->OnCursorSet();
}

bool FInputReplayRecordingMessageHandler::OnControllerAnalog(FGamepadKeyNames::Type KeyName, FPlatformUserId PlatformUserId, FInputDeviceId InputDeviceId, float AnalogValue)
{
	if (ShouldConsumeThisEvent())
	{
		return true;
	}
	FInputEventControllerAnalog Data;
	Data.KeyName = KeyName;
	Data.PlatformUser = PlatformUserId;
	Data.InputDevice = InputDeviceId;
	Data.AnalogValue = AnalogValue;
	FInputEventPayload Payload;
	Payload.Emplace<FInputEventControllerAnalog>(MoveTemp(Data));
	Record(MoveTemp(Payload));
	return InnerHandler->OnControllerAnalog(KeyName, PlatformUserId, InputDeviceId, AnalogValue);
}

bool FInputReplayRecordingMessageHandler::OnControllerButtonPressed(FGamepadKeyNames::Type KeyName, FPlatformUserId PlatformUserId, FInputDeviceId InputDeviceId, bool IsRepeat)
{
	if (ShouldConsumeThisEvent())
	{
		return true;
	}
	FInputEventControllerButton Data;
	Data.KeyName = KeyName;
	Data.PlatformUser = PlatformUserId;
	Data.InputDevice = InputDeviceId;
	Data.bRepeat = IsRepeat;
	Data.bPressed = true;
	FInputEventPayload Payload;
	Payload.Emplace<FInputEventControllerButton>(MoveTemp(Data));
	Record(MoveTemp(Payload));
	return InnerHandler->OnControllerButtonPressed(KeyName, PlatformUserId, InputDeviceId, IsRepeat);
}

bool FInputReplayRecordingMessageHandler::OnControllerButtonReleased(FGamepadKeyNames::Type KeyName, FPlatformUserId PlatformUserId, FInputDeviceId InputDeviceId, bool IsRepeat)
{
	if (ShouldConsumeThisEvent())
	{
		// Forward releases while consuming; see OnKeyUp.
		return InnerHandler->OnControllerButtonReleased(KeyName, PlatformUserId, InputDeviceId, IsRepeat);
	}
	FInputEventControllerButton Data;
	Data.KeyName = KeyName;
	Data.PlatformUser = PlatformUserId;
	Data.InputDevice = InputDeviceId;
	Data.bRepeat = IsRepeat;
	Data.bPressed = false;
	FInputEventPayload Payload;
	Payload.Emplace<FInputEventControllerButton>(MoveTemp(Data));
	Record(MoveTemp(Payload));
	return InnerHandler->OnControllerButtonReleased(KeyName, PlatformUserId, InputDeviceId, IsRepeat);
}

void FInputReplayRecordingMessageHandler::OnBeginGesture()
{
	if (ShouldConsumeThisEvent())
	{
		return;
	}
	FInputEventPayload Payload;
	Payload.Emplace<FInputEventBeginGesture>(FInputEventBeginGesture());
	Record(MoveTemp(Payload));
	InnerHandler->OnBeginGesture();
}

bool FInputReplayRecordingMessageHandler::OnTouchGesture(EGestureEvent GestureType, const FVector2D& Delta, float WheelDelta, bool bIsDirectionInvertedFromDevice)
{
	if (ShouldConsumeThisEvent())
	{
		return true;
	}
	FInputEventTouchGesture Data;
	Data.GestureType = GestureType;
	Data.Delta = Delta;
	Data.WheelDelta = WheelDelta;
	Data.bIsDirectionInvertedFromDevice = bIsDirectionInvertedFromDevice;
	FInputEventPayload Payload;
	Payload.Emplace<FInputEventTouchGesture>(MoveTemp(Data));
	Record(MoveTemp(Payload));
	return InnerHandler->OnTouchGesture(GestureType, Delta, WheelDelta, bIsDirectionInvertedFromDevice);
}

void FInputReplayRecordingMessageHandler::OnEndGesture()
{
	if (ShouldConsumeThisEvent())
	{
		return;
	}
	FInputEventPayload Payload;
	Payload.Emplace<FInputEventEndGesture>(FInputEventEndGesture());
	Record(MoveTemp(Payload));
	InnerHandler->OnEndGesture();
}

namespace UE::InputReplay::Private
{
	FInputEventNativeGesture MakeNativeGesturePayload(ENativeGesturePhase Phase, EGestureEvent GestureType, const FVector2D& Delta, float Value, bool bInverted, FPlatformUserId PlatformUserId, FInputDeviceId DeviceId)
	{
		FInputEventNativeGesture Data;
		Data.Phase = Phase;
		Data.GestureType = GestureType;
		Data.Delta = Delta;
		Data.Value = Value;
		Data.bIsDirectionInvertedFromDevice = bInverted;
		Data.PlatformUser = PlatformUserId;
		Data.InputDevice = DeviceId;
		return Data;
	}
}

bool FInputReplayRecordingMessageHandler::OnNativeGestureBegin(EGestureEvent GestureType, const FVector2D& Delta, float Value, bool bIsDirectionInvertedFromDevice, FPlatformUserId PlatformUserId, FInputDeviceId DeviceId)
{
	if (ShouldConsumeThisEvent())
	{
		return true;
	}
	FInputEventPayload Payload;
	Payload.Emplace<FInputEventNativeGesture>(UE::InputReplay::Private::MakeNativeGesturePayload(ENativeGesturePhase::Begin, GestureType, Delta, Value, bIsDirectionInvertedFromDevice, PlatformUserId, DeviceId));
	Record(MoveTemp(Payload));
	return InnerHandler->OnNativeGestureBegin(GestureType, Delta, Value, bIsDirectionInvertedFromDevice, PlatformUserId, DeviceId);
}

bool FInputReplayRecordingMessageHandler::OnNativeGestureUpdate(EGestureEvent GestureType, const FVector2D& Delta, float Value, bool bIsDirectionInvertedFromDevice, FPlatformUserId PlatformUserId, FInputDeviceId DeviceId)
{
	if (ShouldConsumeThisEvent())
	{
		return true;
	}
	FInputEventPayload Payload;
	Payload.Emplace<FInputEventNativeGesture>(UE::InputReplay::Private::MakeNativeGesturePayload(ENativeGesturePhase::Update, GestureType, Delta, Value, bIsDirectionInvertedFromDevice, PlatformUserId, DeviceId));
	Record(MoveTemp(Payload));
	return InnerHandler->OnNativeGestureUpdate(GestureType, Delta, Value, bIsDirectionInvertedFromDevice, PlatformUserId, DeviceId);
}

bool FInputReplayRecordingMessageHandler::OnNativeGestureEnd(EGestureEvent GestureType, const FVector2D& Delta, float Value, bool bIsDirectionInvertedFromDevice, FPlatformUserId PlatformUserId, FInputDeviceId DeviceId)
{
	if (ShouldConsumeThisEvent())
	{
		return true;
	}
	FInputEventPayload Payload;
	Payload.Emplace<FInputEventNativeGesture>(UE::InputReplay::Private::MakeNativeGesturePayload(ENativeGesturePhase::End, GestureType, Delta, Value, bIsDirectionInvertedFromDevice, PlatformUserId, DeviceId));
	Record(MoveTemp(Payload));
	return InnerHandler->OnNativeGestureEnd(GestureType, Delta, Value, bIsDirectionInvertedFromDevice, PlatformUserId, DeviceId);
}

namespace UE::InputReplay::Private
{
	FInputEventTouch MakeTouchPayload(ETouchEventPhase Phase, const TSharedPtr<FGenericWindow>& Window, const FVector2D& Location, float Force, int32 TouchIndex, FPlatformUserId PlatformUserId, FInputDeviceId DeviceId)
	{
		FInputEventTouch Data;
		Data.Phase = Phase;
		Data.Window = Window;
		Data.Location = Location;
		Data.Force = Force;
		Data.TouchIndex = TouchIndex;
		Data.PlatformUser = PlatformUserId;
		Data.InputDevice = DeviceId;
		return Data;
	}
}

bool FInputReplayRecordingMessageHandler::OnTouchStarted(const TSharedPtr<FGenericWindow>& Window, const FVector2D& Location, float Force, int32 TouchIndex, FPlatformUserId PlatformUserId, FInputDeviceId DeviceId)
{
	if (ShouldConsumeThisEvent())
	{
		return true;
	}
	FInputEventPayload Payload;
	Payload.Emplace<FInputEventTouch>(UE::InputReplay::Private::MakeTouchPayload(ETouchEventPhase::Started, Window, Location, Force, TouchIndex, PlatformUserId, DeviceId));
	Record(MoveTemp(Payload));
	return InnerHandler->OnTouchStarted(Window, Location, Force, TouchIndex, PlatformUserId, DeviceId);
}

bool FInputReplayRecordingMessageHandler::OnTouchMoved(const FVector2D& Location, float Force, int32 TouchIndex, FPlatformUserId PlatformUserId, FInputDeviceId DeviceID)
{
	if (ShouldConsumeThisEvent())
	{
		return true;
	}
	FInputEventPayload Payload;
	Payload.Emplace<FInputEventTouch>(UE::InputReplay::Private::MakeTouchPayload(ETouchEventPhase::Moved, nullptr, Location, Force, TouchIndex, PlatformUserId, DeviceID));
	Record(MoveTemp(Payload));
	return InnerHandler->OnTouchMoved(Location, Force, TouchIndex, PlatformUserId, DeviceID);
}

bool FInputReplayRecordingMessageHandler::OnTouchEnded(const FVector2D& Location, int32 TouchIndex, FPlatformUserId PlatformUserId, FInputDeviceId DeviceID)
{
	if (ShouldConsumeThisEvent())
	{
		// Forward releases while consuming; see OnKeyUp.
		return InnerHandler->OnTouchEnded(Location, TouchIndex, PlatformUserId, DeviceID);
	}
	FInputEventPayload Payload;
	Payload.Emplace<FInputEventTouch>(UE::InputReplay::Private::MakeTouchPayload(ETouchEventPhase::Ended, nullptr, Location, 0.0f, TouchIndex, PlatformUserId, DeviceID));
	Record(MoveTemp(Payload));
	return InnerHandler->OnTouchEnded(Location, TouchIndex, PlatformUserId, DeviceID);
}

bool FInputReplayRecordingMessageHandler::OnTouchForceChanged(const FVector2D& Location, float Force, int32 TouchIndex, FPlatformUserId PlatformUserId, FInputDeviceId DeviceID)
{
	if (ShouldConsumeThisEvent())
	{
		return true;
	}
	FInputEventPayload Payload;
	Payload.Emplace<FInputEventTouch>(UE::InputReplay::Private::MakeTouchPayload(ETouchEventPhase::ForceChanged, nullptr, Location, Force, TouchIndex, PlatformUserId, DeviceID));
	Record(MoveTemp(Payload));
	return InnerHandler->OnTouchForceChanged(Location, Force, TouchIndex, PlatformUserId, DeviceID);
}

bool FInputReplayRecordingMessageHandler::OnTouchFirstMove(const FVector2D& Location, float Force, int32 TouchIndex, FPlatformUserId PlatformUserId, FInputDeviceId DeviceID)
{
	if (ShouldConsumeThisEvent())
	{
		return true;
	}
	FInputEventPayload Payload;
	Payload.Emplace<FInputEventTouch>(UE::InputReplay::Private::MakeTouchPayload(ETouchEventPhase::FirstMove, nullptr, Location, Force, TouchIndex, PlatformUserId, DeviceID));
	Record(MoveTemp(Payload));
	return InnerHandler->OnTouchFirstMove(Location, Force, TouchIndex, PlatformUserId, DeviceID);
}

bool FInputReplayRecordingMessageHandler::OnMotionDetected(const FVector& Tilt, const FVector& RotationRate, const FVector& Gravity, const FVector& Acceleration, FPlatformUserId PlatformUserId, FInputDeviceId InputDeviceId)
{
	if (ShouldConsumeThisEvent())
	{
		return true;
	}
	FInputEventMotion Data;
	Data.Tilt = Tilt;
	Data.RotationRate = RotationRate;
	Data.Gravity = Gravity;
	Data.Acceleration = Acceleration;
	Data.PlatformUser = PlatformUserId;
	Data.InputDevice = InputDeviceId;
	FInputEventPayload Payload;
	Payload.Emplace<FInputEventMotion>(MoveTemp(Data));
	Record(MoveTemp(Payload));
	return InnerHandler->OnMotionDetected(Tilt, RotationRate, Gravity, Acceleration, PlatformUserId, InputDeviceId);
}

bool FInputReplayRecordingMessageHandler::ShouldProcessUserInputMessages(const TSharedPtr<FGenericWindow>& PlatformWindow) const
{
	return InnerHandler->ShouldProcessUserInputMessages(PlatformWindow);
}

bool FInputReplayRecordingMessageHandler::ShouldUsePlatformUserId() const
{
	return InnerHandler->ShouldUsePlatformUserId();
}

void FInputReplayRecordingMessageHandler::ShouldSimulateGesture(EGestureEvent Gesture, bool bEnable)
{
	InnerHandler->ShouldSimulateGesture(Gesture, bEnable);
}

void FInputReplayRecordingMessageHandler::OnInputLanguageChanged()
{
	InnerHandler->OnInputLanguageChanged();
}

bool FInputReplayRecordingMessageHandler::OnSizeChanged(const TSharedRef<FGenericWindow>& Window, const int32 Width, const int32 Height, bool bWasMinimized)
{
	return InnerHandler->OnSizeChanged(Window, Width, Height, bWasMinimized);
}

void FInputReplayRecordingMessageHandler::OnOSPaint(const TSharedRef<FGenericWindow>& Window)
{
	InnerHandler->OnOSPaint(Window);
}

FWindowSizeLimits FInputReplayRecordingMessageHandler::GetSizeLimitsForWindow(const TSharedRef<FGenericWindow>& Window) const
{
	return InnerHandler->GetSizeLimitsForWindow(Window);
}

void FInputReplayRecordingMessageHandler::OnResizingWindow(const TSharedRef<FGenericWindow>& Window)
{
	InnerHandler->OnResizingWindow(Window);
}

bool FInputReplayRecordingMessageHandler::BeginReshapingWindow(const TSharedRef<FGenericWindow>& Window)
{
	return InnerHandler->BeginReshapingWindow(Window);
}

void FInputReplayRecordingMessageHandler::FinishedReshapingWindow(const TSharedRef<FGenericWindow>& Window)
{
	InnerHandler->FinishedReshapingWindow(Window);
}

void FInputReplayRecordingMessageHandler::HandleDPIScaleChanged(const TSharedRef<FGenericWindow>& Window)
{
	InnerHandler->HandleDPIScaleChanged(Window);
}

void FInputReplayRecordingMessageHandler::SignalSystemDPIChanged(const TSharedRef<FGenericWindow>& Window)
{
	InnerHandler->SignalSystemDPIChanged(Window);
}

void FInputReplayRecordingMessageHandler::OnRegularWindowMovedOrResized(const TSharedRef<FGenericWindow>& Window)
{
	InnerHandler->OnRegularWindowMovedOrResized(Window);
}

void FInputReplayRecordingMessageHandler::OnMovedWindow(const TSharedRef<FGenericWindow>& Window, const int32 X, const int32 Y)
{
	InnerHandler->OnMovedWindow(Window, X, Y);
}

bool FInputReplayRecordingMessageHandler::OnWindowActivationChanged(const TSharedRef<FGenericWindow>& Window, const EWindowActivation ActivationType)
{
	return InnerHandler->OnWindowActivationChanged(Window, ActivationType);
}

bool FInputReplayRecordingMessageHandler::OnApplicationActivationChanged(const bool IsActive)
{
	return InnerHandler->OnApplicationActivationChanged(IsActive);
}

bool FInputReplayRecordingMessageHandler::OnConvertibleLaptopModeChanged()
{
	return InnerHandler->OnConvertibleLaptopModeChanged();
}

EWindowZone::Type FInputReplayRecordingMessageHandler::GetWindowZoneForPoint(const TSharedRef<FGenericWindow>& Window, const int32 X, const int32 Y)
{
	return InnerHandler->GetWindowZoneForPoint(Window, X, Y);
}

void FInputReplayRecordingMessageHandler::OnWindowClose(const TSharedRef<FGenericWindow>& Window)
{
	InnerHandler->OnWindowClose(Window);
}

EDropEffect::Type FInputReplayRecordingMessageHandler::OnDragEnterText(const TSharedRef<FGenericWindow>& Window, const FString& Text)
{
	return InnerHandler->OnDragEnterText(Window, Text);
}

EDropEffect::Type FInputReplayRecordingMessageHandler::OnDragEnterFiles(const TSharedRef<FGenericWindow>& Window, const TArray<FString>& Files)
{
	return InnerHandler->OnDragEnterFiles(Window, Files);
}

EDropEffect::Type FInputReplayRecordingMessageHandler::OnDragEnterExternal(const TSharedRef<FGenericWindow>& Window, const FString& Text, const TArray<FString>& Files)
{
	return InnerHandler->OnDragEnterExternal(Window, Text, Files);
}

EDropEffect::Type FInputReplayRecordingMessageHandler::OnDragOver(const TSharedPtr<FGenericWindow>& Window)
{
	return InnerHandler->OnDragOver(Window);
}

void FInputReplayRecordingMessageHandler::OnDragLeave(const TSharedPtr<FGenericWindow>& Window)
{
	InnerHandler->OnDragLeave(Window);
}

EDropEffect::Type FInputReplayRecordingMessageHandler::OnDragDrop(const TSharedPtr<FGenericWindow>& Window)
{
	return InnerHandler->OnDragDrop(Window);
}

bool FInputReplayRecordingMessageHandler::OnWindowAction(const TSharedRef<FGenericWindow>& Window, const EWindowAction::Type InActionType)
{
	return InnerHandler->OnWindowAction(Window, InActionType);
}

void FInputReplayRecordingMessageHandler::SetCursorPos(const FVector2D& MouseCoordinate)
{
	InnerHandler->SetCursorPos(MouseCoordinate);
}
