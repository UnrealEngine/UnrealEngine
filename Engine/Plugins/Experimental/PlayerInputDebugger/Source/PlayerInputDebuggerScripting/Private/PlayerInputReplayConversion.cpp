// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PlayerInputReplayConversion.h"

#include "InputReplaySerialization.h"
#include "InputReplayTypes.h"
#include "Math/UnrealMathUtility.h"
#include "PlayerInputDebuggerMessages.h"
#include "PlayerInputDebuggerScriptingTypes.h"
#include "UObject/NameTypes.h"

namespace UE::PlayerInputDebugger::Scripting
{
	namespace Private
	{
		template <typename PayloadType>
		constexpr uint8 PayloadIndex()
		{
			return static_cast<uint8>(FInputEventPayload::IndexOfType<PayloadType>());
		}

		// The script enum is cast straight to and from the payload index, so it must track FInputEventPayload.
		static_assert(PayloadIndex<FInputEventKeyChar>() == static_cast<uint8>(EPlayerInputReplayEventType::KeyChar));
		static_assert(PayloadIndex<FInputEventKeyDown>() == static_cast<uint8>(EPlayerInputReplayEventType::KeyDown));
		static_assert(PayloadIndex<FInputEventKeyUp>() == static_cast<uint8>(EPlayerInputReplayEventType::KeyUp));
		static_assert(PayloadIndex<FInputEventMouseDown>() == static_cast<uint8>(EPlayerInputReplayEventType::MouseDown));
		static_assert(PayloadIndex<FInputEventMouseUp>() == static_cast<uint8>(EPlayerInputReplayEventType::MouseUp));
		static_assert(PayloadIndex<FInputEventMouseDoubleClick>() == static_cast<uint8>(EPlayerInputReplayEventType::MouseDoubleClick));
		static_assert(PayloadIndex<FInputEventMouseWheel>() == static_cast<uint8>(EPlayerInputReplayEventType::MouseWheel));
		static_assert(PayloadIndex<FInputEventMouseMove>() == static_cast<uint8>(EPlayerInputReplayEventType::MouseMove));
		static_assert(PayloadIndex<FInputEventRawMouseMove>() == static_cast<uint8>(EPlayerInputReplayEventType::RawMouseMove));
		static_assert(PayloadIndex<FInputEventCursorSet>() == static_cast<uint8>(EPlayerInputReplayEventType::CursorSet));
		static_assert(PayloadIndex<FInputEventControllerAnalog>() == static_cast<uint8>(EPlayerInputReplayEventType::ControllerAnalog));
		static_assert(PayloadIndex<FInputEventControllerButton>() == static_cast<uint8>(EPlayerInputReplayEventType::ControllerButton));
		static_assert(PayloadIndex<FInputEventBeginGesture>() == static_cast<uint8>(EPlayerInputReplayEventType::BeginGesture));
		static_assert(PayloadIndex<FInputEventEndGesture>() == static_cast<uint8>(EPlayerInputReplayEventType::EndGesture));
		static_assert(PayloadIndex<FInputEventTouchGesture>() == static_cast<uint8>(EPlayerInputReplayEventType::TouchGesture));
		static_assert(PayloadIndex<FInputEventNativeGesture>() == static_cast<uint8>(EPlayerInputReplayEventType::NativeGesture));
		static_assert(PayloadIndex<FInputEventTouch>() == static_cast<uint8>(EPlayerInputReplayEventType::Touch));
		static_assert(PayloadIndex<FInputEventMotion>() == static_cast<uint8>(EPlayerInputReplayEventType::Motion));
		static_assert(PayloadIndex<FInputEventDeviceMappingChange>() == static_cast<uint8>(EPlayerInputReplayEventType::DeviceMappingChange));
		static_assert(PayloadIndex<FInputEventFlush>() == static_cast<uint8>(EPlayerInputReplayEventType::Flush));
		static_assert(TVariantSize_V<FInputEventPayload> == static_cast<SIZE_T>(EPlayerInputReplayEventType::Flush) + 1,
			"A payload was added to FInputEventPayload; add it to EPlayerInputReplayEventType");

		static_assert(static_cast<uint8>(EGestureEvent::Count) == static_cast<uint8>(EPlayerInputReplayGesture::Flick) + 1, "EPlayerInputReplayGesture must mirror EGestureEvent");
		static_assert(static_cast<uint8>(EInputDeviceConnectionState::Connected) == static_cast<uint8>(EInputDebugDeviceConnectionState::Connected), "EInputDebugDeviceConnectionState must mirror EInputDeviceConnectionState");
		static_assert(static_cast<uint8>(ETouchEventPhase::FirstMove) == static_cast<uint8>(EPlayerInputReplayTouchPhase::FirstMove), "EPlayerInputReplayTouchPhase must mirror ETouchEventPhase");
		static_assert(static_cast<uint8>(ENativeGesturePhase::End) == static_cast<uint8>(EPlayerInputReplayGesturePhase::End), "EPlayerInputReplayGesturePhase must mirror ENativeGesturePhase");
		static_assert(static_cast<uint8>(EInputFlushReason::Requested) == static_cast<uint8>(EPlayerInputReplayFlushReason::Requested), "EPlayerInputReplayFlushReason must mirror EInputFlushReason");

		static FKey MouseButtonToKey(const EMouseButtons::Type Button)
		{
			switch (Button)
			{
			case EMouseButtons::Left: return EKeys::LeftMouseButton;
			case EMouseButtons::Middle: return EKeys::MiddleMouseButton;
			case EMouseButtons::Right: return EKeys::RightMouseButton;
			case EMouseButtons::Thumb01: return EKeys::ThumbMouseButton;
			case EMouseButtons::Thumb02: return EKeys::ThumbMouseButton2;
			default: return EKeys::Invalid;
			}
		}

		static EMouseButtons::Type KeyToMouseButton(const FKey& Key)
		{
			if (Key == EKeys::LeftMouseButton)
			{
				return EMouseButtons::Left;
			}
			if (Key == EKeys::MiddleMouseButton)
			{
				return EMouseButtons::Middle;
			}
			if (Key == EKeys::RightMouseButton)
			{
				return EMouseButtons::Right;
			}
			if (Key == EKeys::ThumbMouseButton)
			{
				return EMouseButtons::Thumb01;
			}
			if (Key == EKeys::ThumbMouseButton2)
			{
				return EMouseButtons::Thumb02;
			}
			return EMouseButtons::Invalid;
		}

		static void ReadCursorPos(const TOptional<FVector2D>& CursorPos, FPlayerInputReplayEvent& Out)
		{
			Out.bHasCursorPosition = CursorPos.IsSet();
			Out.CursorPosition = CursorPos.Get(FVector2D::ZeroVector);
		}

		static TOptional<FVector2D> WriteCursorPos(const FPlayerInputReplayEvent& Event)
		{
			return Event.bHasCursorPosition ? TOptional<FVector2D>(Event.CursorPosition) : TOptional<FVector2D>();
		}

		static FPlatformUserId ToPlatformUser(const int32 Id)
		{
			return FPlatformUserId::CreateFromInternalId(Id);
		}

		static FInputDeviceId ToInputDevice(const int32 Id)
		{
			return FInputDeviceId::CreateFromInternalId(Id);
		}

		static EPlayerInputDebuggerReplayState ToScriptReplayState(const int32 State)
		{
			if (State < EReplayState::Idle || State > EReplayState::PendingPlayback)
			{
				return EPlayerInputDebuggerReplayState::Idle;
			}
			return static_cast<EPlayerInputDebuggerReplayState>(State);
		}

		static_assert(EReplayState::PendingPlayback == static_cast<int32>(EPlayerInputDebuggerReplayState::PendingPlayback), "EPlayerInputDebuggerReplayState must mirror EReplayState");
		static_assert(static_cast<uint8>(FInputReplayStatus::EState::PendingPlayback) == static_cast<uint8>(EPlayerInputDebuggerReplayState::PendingPlayback), "EPlayerInputDebuggerReplayState must mirror FInputReplayStatus::EState");
	}

	FPlayerInputReplayEvent ToScriptEvent(const FInputReplayEvent& Event)
	{
		using namespace Private;

		FPlayerInputReplayEvent Out;
		Out.TimeSeconds = Event.TimeSeconds;
		Out.Type = static_cast<EPlayerInputReplayEventType>(Event.Payload.GetIndex());
		Out.Channel = Event.Channel == EInputEventChannel::Game ? EPlayerInputReplayChannel::Game : EPlayerInputReplayChannel::Platform;
		Out.bHasCursorSnapshot = Event.CursorSnapshot.IsSet();
		Out.CursorSnapshot = Event.CursorSnapshot.Get(FVector2D::ZeroVector);
		Out.bHadWindow = Event.bHadWindow;
		Out.MouseButton = EKeys::Invalid;

		const FInputEventPayload& Payload = Event.Payload;
		switch (Out.Type)
		{
		case EPlayerInputReplayEventType::KeyChar:
		{
			const FInputEventKeyChar& P = Payload.Get<FInputEventKeyChar>();
			Out.Character = P.Character != 0 ? FString::ConstructFromPtrSize(&P.Character, 1) : FString();
			Out.bRepeat = P.bRepeat;
			break;
		}
		case EPlayerInputReplayEventType::KeyDown:
		{
			const FInputEventKeyDown& P = Payload.Get<FInputEventKeyDown>();
			Out.KeyCode = P.KeyCode;
			Out.CharacterCode = P.CharacterCode;
			Out.bRepeat = P.bRepeat;
			break;
		}
		case EPlayerInputReplayEventType::KeyUp:
		{
			const FInputEventKeyUp& P = Payload.Get<FInputEventKeyUp>();
			Out.KeyCode = P.KeyCode;
			Out.CharacterCode = P.CharacterCode;
			Out.bRepeat = P.bRepeat;
			break;
		}
		case EPlayerInputReplayEventType::MouseDown:
		{
			const FInputEventMouseDown& P = Payload.Get<FInputEventMouseDown>();
			Out.MouseButton = MouseButtonToKey(P.Button);
			ReadCursorPos(P.CursorPos, Out);
			break;
		}
		case EPlayerInputReplayEventType::MouseUp:
		{
			const FInputEventMouseUp& P = Payload.Get<FInputEventMouseUp>();
			Out.MouseButton = MouseButtonToKey(P.Button);
			ReadCursorPos(P.CursorPos, Out);
			break;
		}
		case EPlayerInputReplayEventType::MouseDoubleClick:
		{
			const FInputEventMouseDoubleClick& P = Payload.Get<FInputEventMouseDoubleClick>();
			Out.MouseButton = MouseButtonToKey(P.Button);
			ReadCursorPos(P.CursorPos, Out);
			break;
		}
		case EPlayerInputReplayEventType::MouseWheel:
		{
			const FInputEventMouseWheel& P = Payload.Get<FInputEventMouseWheel>();
			Out.WheelDelta = P.Delta;
			ReadCursorPos(P.CursorPos, Out);
			break;
		}
		case EPlayerInputReplayEventType::MouseMove:
		{
			ReadCursorPos(Payload.Get<FInputEventMouseMove>().CursorPos, Out);
			break;
		}
		case EPlayerInputReplayEventType::RawMouseMove:
		{
			const FInputEventRawMouseMove& P = Payload.Get<FInputEventRawMouseMove>();
			Out.RawMouseDelta = FIntPoint(P.X, P.Y);
			break;
		}
		case EPlayerInputReplayEventType::ControllerAnalog:
		{
			const FInputEventControllerAnalog& P = Payload.Get<FInputEventControllerAnalog>();
			Out.GamepadKeyName = P.KeyName;
			Out.AnalogValue = P.AnalogValue;
			Out.PlatformUserId = P.PlatformUser.GetInternalId();
			Out.InputDeviceId = P.InputDevice.GetId();
			break;
		}
		case EPlayerInputReplayEventType::ControllerButton:
		{
			const FInputEventControllerButton& P = Payload.Get<FInputEventControllerButton>();
			Out.GamepadKeyName = P.KeyName;
			Out.bPressed = P.bPressed;
			Out.bRepeat = P.bRepeat;
			Out.PlatformUserId = P.PlatformUser.GetInternalId();
			Out.InputDeviceId = P.InputDevice.GetId();
			break;
		}
		case EPlayerInputReplayEventType::TouchGesture:
		{
			const FInputEventTouchGesture& P = Payload.Get<FInputEventTouchGesture>();
			Out.Gesture = static_cast<EPlayerInputReplayGesture>(P.GestureType);
			Out.GestureDelta = P.Delta;
			Out.WheelDelta = P.WheelDelta;
			Out.bIsDirectionInvertedFromDevice = P.bIsDirectionInvertedFromDevice;
			break;
		}
		case EPlayerInputReplayEventType::NativeGesture:
		{
			const FInputEventNativeGesture& P = Payload.Get<FInputEventNativeGesture>();
			Out.GesturePhase = static_cast<EPlayerInputReplayGesturePhase>(P.Phase);
			Out.Gesture = static_cast<EPlayerInputReplayGesture>(P.GestureType);
			Out.GestureDelta = P.Delta;
			Out.GestureValue = P.Value;
			Out.bIsDirectionInvertedFromDevice = P.bIsDirectionInvertedFromDevice;
			Out.PlatformUserId = P.PlatformUser.GetInternalId();
			Out.InputDeviceId = P.InputDevice.GetId();
			break;
		}
		case EPlayerInputReplayEventType::Touch:
		{
			const FInputEventTouch& P = Payload.Get<FInputEventTouch>();
			Out.TouchPhase = static_cast<EPlayerInputReplayTouchPhase>(P.Phase);
			Out.TouchLocation = P.Location;
			Out.TouchForce = P.Force;
			Out.TouchIndex = P.TouchIndex;
			Out.PlatformUserId = P.PlatformUser.GetInternalId();
			Out.InputDeviceId = P.InputDevice.GetId();
			break;
		}
		case EPlayerInputReplayEventType::Motion:
		{
			const FInputEventMotion& P = Payload.Get<FInputEventMotion>();
			Out.Tilt = P.Tilt;
			Out.RotationRate = P.RotationRate;
			Out.Gravity = P.Gravity;
			Out.Acceleration = P.Acceleration;
			Out.PlatformUserId = P.PlatformUser.GetInternalId();
			Out.InputDeviceId = P.InputDevice.GetId();
			break;
		}
		case EPlayerInputReplayEventType::DeviceMappingChange:
		{
			const FInputEventDeviceMappingChange& P = Payload.Get<FInputEventDeviceMappingChange>();
			Out.InputDeviceId = P.InputDevice.GetId();
			Out.PlatformUserId = P.NewPlatformUser.GetInternalId();
			Out.PreviousPlatformUserId = P.OldPlatformUser.GetInternalId();
			Out.ConnectionState = static_cast<EInputDebugDeviceConnectionState>(P.ConnectionState);
			Out.ConsumerSequence = static_cast<int64>(P.ConsumerSequence);
			break;
		}
		case EPlayerInputReplayEventType::Flush:
		{
			Out.FlushReason = static_cast<EPlayerInputReplayFlushReason>(Payload.Get<FInputEventFlush>().Reason);
			break;
		}
		case EPlayerInputReplayEventType::CursorSet:
		case EPlayerInputReplayEventType::BeginGesture:
		case EPlayerInputReplayEventType::EndGesture:
		default:
			break;
		}

		Out.Description = DescribeEvent(Out);
		Out.JsonLine = UE::InputReplay::EventToJsonLine(Event);
		return Out;
	}

	bool FromScriptEvent(const FPlayerInputReplayEvent& Event, FInputReplayEvent& OutEvent)
	{
		using namespace Private;

		// Mirrors TryParseEventLine, which drops such events, so a saved file never loses them silently.
		if (!FMath::IsFinite(Event.TimeSeconds) || Event.TimeSeconds < 0.0)
		{
			return false;
		}

		FInputReplayEvent Out;
		Out.TimeSeconds = Event.TimeSeconds;
		Out.Channel = Event.Channel == EPlayerInputReplayChannel::Game ? EInputEventChannel::Game : EInputEventChannel::Platform;
		if (Event.bHasCursorSnapshot)
		{
			Out.CursorSnapshot = Event.CursorSnapshot;
		}
		Out.bHadWindow = Event.bHadWindow;

		switch (Event.Type)
		{
		case EPlayerInputReplayEventType::KeyChar:
		{
			FInputEventKeyChar P;
			P.Character = Event.Character.IsEmpty() ? TCHAR(0) : Event.Character[0];
			P.bRepeat = Event.bRepeat;
			Out.Payload.Set<FInputEventKeyChar>(P);
			break;
		}
		case EPlayerInputReplayEventType::KeyDown:
		{
			FInputEventKeyDown P;
			P.KeyCode = Event.KeyCode;
			P.CharacterCode = static_cast<uint32>(Event.CharacterCode);
			P.bRepeat = Event.bRepeat;
			Out.Payload.Set<FInputEventKeyDown>(P);
			break;
		}
		case EPlayerInputReplayEventType::KeyUp:
		{
			FInputEventKeyUp P;
			P.KeyCode = Event.KeyCode;
			P.CharacterCode = static_cast<uint32>(Event.CharacterCode);
			P.bRepeat = Event.bRepeat;
			Out.Payload.Set<FInputEventKeyUp>(P);
			break;
		}
		case EPlayerInputReplayEventType::MouseDown:
		{
			FInputEventMouseDown P;
			P.Button = KeyToMouseButton(Event.MouseButton);
			P.CursorPos = WriteCursorPos(Event);
			Out.Payload.Set<FInputEventMouseDown>(P);
			break;
		}
		case EPlayerInputReplayEventType::MouseUp:
		{
			FInputEventMouseUp P;
			P.Button = KeyToMouseButton(Event.MouseButton);
			P.CursorPos = WriteCursorPos(Event);
			Out.Payload.Set<FInputEventMouseUp>(P);
			break;
		}
		case EPlayerInputReplayEventType::MouseDoubleClick:
		{
			FInputEventMouseDoubleClick P;
			P.Button = KeyToMouseButton(Event.MouseButton);
			P.CursorPos = WriteCursorPos(Event);
			Out.Payload.Set<FInputEventMouseDoubleClick>(P);
			break;
		}
		case EPlayerInputReplayEventType::MouseWheel:
		{
			FInputEventMouseWheel P;
			P.Delta = Event.WheelDelta;
			P.CursorPos = WriteCursorPos(Event);
			Out.Payload.Set<FInputEventMouseWheel>(P);
			break;
		}
		case EPlayerInputReplayEventType::MouseMove:
		{
			FInputEventMouseMove P;
			P.CursorPos = WriteCursorPos(Event);
			Out.Payload.Set<FInputEventMouseMove>(P);
			break;
		}
		case EPlayerInputReplayEventType::RawMouseMove:
		{
			FInputEventRawMouseMove P;
			P.X = Event.RawMouseDelta.X;
			P.Y = Event.RawMouseDelta.Y;
			Out.Payload.Set<FInputEventRawMouseMove>(P);
			break;
		}
		case EPlayerInputReplayEventType::CursorSet:
		{
			Out.Payload.Set<FInputEventCursorSet>(FInputEventCursorSet());
			break;
		}
		case EPlayerInputReplayEventType::ControllerAnalog:
		{
			FInputEventControllerAnalog P;
			P.KeyName = Event.GamepadKeyName;
			P.AnalogValue = Event.AnalogValue;
			P.PlatformUser = ToPlatformUser(Event.PlatformUserId);
			P.InputDevice = ToInputDevice(Event.InputDeviceId);
			Out.Payload.Set<FInputEventControllerAnalog>(P);
			break;
		}
		case EPlayerInputReplayEventType::ControllerButton:
		{
			FInputEventControllerButton P;
			P.KeyName = Event.GamepadKeyName;
			P.bPressed = Event.bPressed;
			P.bRepeat = Event.bRepeat;
			P.PlatformUser = ToPlatformUser(Event.PlatformUserId);
			P.InputDevice = ToInputDevice(Event.InputDeviceId);
			Out.Payload.Set<FInputEventControllerButton>(P);
			break;
		}
		case EPlayerInputReplayEventType::BeginGesture:
		{
			Out.Payload.Set<FInputEventBeginGesture>(FInputEventBeginGesture());
			break;
		}
		case EPlayerInputReplayEventType::EndGesture:
		{
			Out.Payload.Set<FInputEventEndGesture>(FInputEventEndGesture());
			break;
		}
		case EPlayerInputReplayEventType::TouchGesture:
		{
			FInputEventTouchGesture P;
			P.GestureType = static_cast<EGestureEvent>(Event.Gesture);
			P.Delta = Event.GestureDelta;
			P.WheelDelta = Event.WheelDelta;
			P.bIsDirectionInvertedFromDevice = Event.bIsDirectionInvertedFromDevice;
			Out.Payload.Set<FInputEventTouchGesture>(P);
			break;
		}
		case EPlayerInputReplayEventType::NativeGesture:
		{
			FInputEventNativeGesture P;
			P.Phase = static_cast<ENativeGesturePhase>(Event.GesturePhase);
			P.GestureType = static_cast<EGestureEvent>(Event.Gesture);
			P.Delta = Event.GestureDelta;
			P.Value = Event.GestureValue;
			P.bIsDirectionInvertedFromDevice = Event.bIsDirectionInvertedFromDevice;
			P.PlatformUser = ToPlatformUser(Event.PlatformUserId);
			P.InputDevice = ToInputDevice(Event.InputDeviceId);
			Out.Payload.Set<FInputEventNativeGesture>(P);
			break;
		}
		case EPlayerInputReplayEventType::Touch:
		{
			FInputEventTouch P;
			P.Phase = static_cast<ETouchEventPhase>(Event.TouchPhase);
			P.Location = Event.TouchLocation;
			P.Force = Event.TouchForce;
			P.TouchIndex = Event.TouchIndex;
			P.PlatformUser = ToPlatformUser(Event.PlatformUserId);
			P.InputDevice = ToInputDevice(Event.InputDeviceId);
			Out.Payload.Set<FInputEventTouch>(P);
			break;
		}
		case EPlayerInputReplayEventType::Motion:
		{
			FInputEventMotion P;
			P.Tilt = Event.Tilt;
			P.RotationRate = Event.RotationRate;
			P.Gravity = Event.Gravity;
			P.Acceleration = Event.Acceleration;
			P.PlatformUser = ToPlatformUser(Event.PlatformUserId);
			P.InputDevice = ToInputDevice(Event.InputDeviceId);
			Out.Payload.Set<FInputEventMotion>(P);
			break;
		}
		case EPlayerInputReplayEventType::DeviceMappingChange:
		{
			FInputEventDeviceMappingChange P;
			P.InputDevice = ToInputDevice(Event.InputDeviceId);
			P.NewPlatformUser = ToPlatformUser(Event.PlatformUserId);
			P.OldPlatformUser = ToPlatformUser(Event.PreviousPlatformUserId);
			P.ConnectionState = static_cast<EInputDeviceConnectionState>(Event.ConnectionState);
			P.ConsumerSequence = static_cast<uint64>(Event.ConsumerSequence);
			Out.Payload.Set<FInputEventDeviceMappingChange>(P);
			break;
		}
		case EPlayerInputReplayEventType::Flush:
		{
			FInputEventFlush P;
			P.Reason = static_cast<EInputFlushReason>(Event.FlushReason);
			Out.Payload.Set<FInputEventFlush>(P);
			break;
		}
		default:
			return false;
		}

		OutEvent = MoveTemp(Out);
		return true;
	}

	FPlayerInputReplayFileHeader ToScriptHeader(const FInputReplayFileHeader& Header)
	{
		FPlayerInputReplayFileHeader Out;
		Out.Version = Header.Version;
		Out.BuildVersion = Header.BuildVersion;
		Out.Platform = Header.Platform;
		Out.RecordedAtUtc = Header.RecordedAtUtc;
		Out.bInputThreadWasRunning = Header.bInputThreadWasRunning;
		Out.PrimaryDisplaySize = Header.PrimaryDisplaySize;
		return Out;
	}

	FInputReplayFileHeader FromScriptHeader(const FPlayerInputReplayFileHeader& Header)
	{
		FInputReplayFileHeader Out;
		// A default-constructed script header has Version 0; write the version this build reads.
		// Any other version this build cannot read is replaced too, so saved files stay playable.
		const bool bReadableVersion = Header.Version > 0 && Header.Version <= FInputReplayFileHeader::CurrentVersion;
		Out.Version = bReadableVersion ? Header.Version : FInputReplayFileHeader::CurrentVersion;
		Out.BuildVersion = Header.BuildVersion;
		Out.Platform = Header.Platform;
		Out.RecordedAtUtc = Header.RecordedAtUtc;
		Out.bInputThreadWasRunning = Header.bInputThreadWasRunning;
		Out.PrimaryDisplaySize = Header.PrimaryDisplaySize;
		return Out;
	}

	FString DescribeEvent(const FPlayerInputReplayEvent& Event)
	{
		const FString TypeName = StaticEnum<EPlayerInputReplayEventType>()->GetNameStringByValue(static_cast<int64>(Event.Type));
		const FString CursorText = Event.bHasCursorPosition ? FString::Printf(TEXT(" at (%.1f, %.1f)"), Event.CursorPosition.X, Event.CursorPosition.Y) : FString();
		const FString DeviceText = FString::Printf(TEXT(" user=%d device=%d"), Event.PlatformUserId, Event.InputDeviceId);
		const TCHAR* RepeatText = Event.bRepeat ? TEXT(" (repeat)") : TEXT("");

		FString Details;
		switch (Event.Type)
		{
		case EPlayerInputReplayEventType::KeyChar:
			Details = FString::Printf(TEXT(" '%s'%s"), *Event.Character.ReplaceCharWithEscapedChar(), RepeatText);
			break;
		case EPlayerInputReplayEventType::KeyDown:
		case EPlayerInputReplayEventType::KeyUp:
			Details = FString::Printf(TEXT(" KeyCode=%d CharCode=%lld%s"), Event.KeyCode, Event.CharacterCode, RepeatText);
			break;
		case EPlayerInputReplayEventType::MouseDown:
		case EPlayerInputReplayEventType::MouseUp:
		case EPlayerInputReplayEventType::MouseDoubleClick:
			Details = FString::Printf(TEXT(" %s%s"), *Event.MouseButton.ToString(), *CursorText);
			break;
		case EPlayerInputReplayEventType::MouseWheel:
			Details = FString::Printf(TEXT(" %.2f%s"), Event.WheelDelta, *CursorText);
			break;
		case EPlayerInputReplayEventType::MouseMove:
			Details = CursorText;
			break;
		case EPlayerInputReplayEventType::RawMouseMove:
			Details = FString::Printf(TEXT(" (%d, %d)"), Event.RawMouseDelta.X, Event.RawMouseDelta.Y);
			break;
		case EPlayerInputReplayEventType::ControllerAnalog:
			Details = FString::Printf(TEXT(" %s=%.3f%s"), *Event.GamepadKeyName.ToString(), Event.AnalogValue, *DeviceText);
			break;
		case EPlayerInputReplayEventType::ControllerButton:
			Details = FString::Printf(TEXT(" %s %s%s%s"), *Event.GamepadKeyName.ToString(), Event.bPressed ? TEXT("pressed") : TEXT("released"), RepeatText, *DeviceText);
			break;
		case EPlayerInputReplayEventType::TouchGesture:
			Details = FString::Printf(TEXT(" %s delta=(%.2f, %.2f) wheel=%.2f"),
				*StaticEnum<EPlayerInputReplayGesture>()->GetNameStringByValue(static_cast<int64>(Event.Gesture)),
				Event.GestureDelta.X, Event.GestureDelta.Y, Event.WheelDelta);
			break;
		case EPlayerInputReplayEventType::NativeGesture:
			Details = FString::Printf(TEXT(" %s %s delta=(%.2f, %.2f) value=%.3f%s"),
				*StaticEnum<EPlayerInputReplayGesture>()->GetNameStringByValue(static_cast<int64>(Event.Gesture)),
				*StaticEnum<EPlayerInputReplayGesturePhase>()->GetNameStringByValue(static_cast<int64>(Event.GesturePhase)),
				Event.GestureDelta.X, Event.GestureDelta.Y, Event.GestureValue, *DeviceText);
			break;
		case EPlayerInputReplayEventType::Touch:
			Details = FString::Printf(TEXT(" #%d %s at (%.1f, %.1f) force=%.2f%s"), Event.TouchIndex,
				*StaticEnum<EPlayerInputReplayTouchPhase>()->GetNameStringByValue(static_cast<int64>(Event.TouchPhase)),
				Event.TouchLocation.X, Event.TouchLocation.Y, Event.TouchForce, *DeviceText);
			break;
		case EPlayerInputReplayEventType::Motion:
			Details = FString::Printf(TEXT(" tilt=%s rate=%s%s"), *Event.Tilt.ToCompactString(), *Event.RotationRate.ToCompactString(), *DeviceText);
			break;
		case EPlayerInputReplayEventType::DeviceMappingChange:
			Details = FString::Printf(TEXT(" device=%d user %d -> %d %s"), Event.InputDeviceId, Event.PreviousPlatformUserId, Event.PlatformUserId,
				*StaticEnum<EInputDebugDeviceConnectionState>()->GetNameStringByValue(static_cast<int64>(Event.ConnectionState)));
			break;
		case EPlayerInputReplayEventType::Flush:
			Details = TEXT(" ") + StaticEnum<EPlayerInputReplayFlushReason>()->GetNameStringByValue(static_cast<int64>(Event.FlushReason));
			break;
		default:
			break;
		}

		return FString::Printf(TEXT("%.4fs [%s] %s%s"), Event.TimeSeconds,
			Event.Channel == EPlayerInputReplayChannel::Game ? TEXT("Game") : TEXT("Platform"), *TypeName, *Details);
	}

	FPlayerInputDebuggerReplayStatus ToScriptReplayStatus(const FInputReplayStatus& Status)
	{
		FPlayerInputDebuggerReplayStatus Out;
		Out.bAvailable = true;
		Out.State = static_cast<EPlayerInputDebuggerReplayState>(Status.State);
		Out.File = Status.File;
		Out.ElapsedSeconds = Status.ElapsedSeconds;
		Out.EventCount = Status.EventCount;
		Out.EventsDispatched = Status.EventsDispatched;
		Out.bPipelineSource = Status.bPipelineSource;
		Out.PendingDelayRemainingSeconds = Status.PendingDelayRemainingSeconds;
		Out.PendingDelayTotalSeconds = Status.PendingDelayTotalSeconds;
		Out.AutoStopRemainingSeconds = Status.AutoStopRemainingSeconds;
		Out.AutoStopTotalSeconds = Status.AutoStopTotalSeconds;
		return Out;
	}

	FPlayerInputDebuggerReplayStatus ToScriptReplayStatus(const FPlayerInputDebuggerReplayStatusResponse& Status)
	{
		FPlayerInputDebuggerReplayStatus Out;
		Out.bAvailable = Status.bAvailable;
		Out.State = Private::ToScriptReplayState(Status.State);
		Out.File = Status.File;
		Out.ElapsedSeconds = Status.ElapsedSeconds;
		Out.EventCount = Status.EventCount;
		Out.EventsDispatched = Status.EventsDispatched;
		Out.bPipelineSource = Status.bPipelineSource;
		Out.PendingDelayRemainingSeconds = Status.PendingDelayRemainingSeconds;
		Out.PendingDelayTotalSeconds = Status.PendingDelayTotalSeconds;
		Out.AutoStopRemainingSeconds = Status.AutoStopRemainingSeconds;
		Out.AutoStopTotalSeconds = Status.AutoStopTotalSeconds;
		return Out;
	}
}
