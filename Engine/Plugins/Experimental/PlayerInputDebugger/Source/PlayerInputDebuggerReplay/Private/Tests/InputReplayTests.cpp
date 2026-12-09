// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "InputReplayRecordingMessageHandler.h"
#include "InputReplaySerialization.h"
#include "InputReplayTypes.h"

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "GenericPlatform/GenericApplicationMessageHandler.h"
#include "GenericPlatform/GenericPlatformInputEvent.h"
#include "HAL/FileManager.h"
#include "Math/IntPoint.h"
#include "Math/Vector.h"
#include "Math/Vector2D.h"
#include "Misc/AutomationTest.h"
#include "Misc/CoreMiscDefines.h"
#include "Misc/FileHelper.h"
#include "Misc/Optional.h"
#include "Misc/Paths.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

// Unit coverage for the input replay serializer and the recording message-handler wrapper. Everything
// runs on the calling thread with hand-built events and stub handlers - no live application, no input
// thread, no Slate - so these tests are safe headless. The serialization test covers a hand-maintained
// list of FInputEventPayload alternatives; it is NOT an automatic guard, so a payload type added to the
// engine must be added here too or it goes uncovered (nothing constructs it, so EventToJsonLine's ensure
// never trips).

namespace UE::InputReplayTest::Private
{
	// Doubles are written with full precision, so round-trip error should be zero; the tolerance only
	// absorbs the decimal text conversion.
	constexpr double SerializationTolerance = 1.0e-9;

	FPlatformUserId MakeUser(int32 Id)
	{
		return FPlatformUserId::CreateFromInternalId(Id);
	}

	FInputDeviceId MakeDevice(int32 Id)
	{
		return FInputDeviceId::CreateFromInternalId(Id);
	}

	FInputReplayEvent MakeEvent(double TimeSeconds, EInputEventChannel Channel, bool bHadWindow = false, const TOptional<FVector2D>& CursorSnapshot = TOptional<FVector2D>())
	{
		FInputReplayEvent Event;
		Event.TimeSeconds = TimeSeconds;
		Event.Channel = Channel;
		Event.bHadWindow = bHadWindow;
		Event.CursorSnapshot = CursorSnapshot;
		return Event;
	}

	void CheckOptionalPos(FAutomationTestBase& Test, const FString& Label, const TOptional<FVector2D>& Parsed, const TOptional<FVector2D>& Original)
	{
		Test.TestTrue(FString::Printf(TEXT("%s: set state survives"), *Label), Parsed.IsSet() == Original.IsSet());
		if (Parsed.IsSet() && Original.IsSet())
		{
			Test.TestEqual(*FString::Printf(TEXT("%s: X"), *Label), Parsed->X, Original->X, SerializationTolerance);
			Test.TestEqual(*FString::Printf(TEXT("%s: Y"), *Label), Parsed->Y, Original->Y, SerializationTolerance);
		}
	}

	void CheckVector2D(FAutomationTestBase& Test, const FString& Label, const FVector2D& Parsed, const FVector2D& Original)
	{
		Test.TestEqual(*FString::Printf(TEXT("%s: X"), *Label), Parsed.X, Original.X, SerializationTolerance);
		Test.TestEqual(*FString::Printf(TEXT("%s: Y"), *Label), Parsed.Y, Original.Y, SerializationTolerance);
	}

	void CheckVector(FAutomationTestBase& Test, const FString& Label, const FVector& Parsed, const FVector& Original)
	{
		Test.TestEqual(*FString::Printf(TEXT("%s: X"), *Label), Parsed.X, Original.X, SerializationTolerance);
		Test.TestEqual(*FString::Printf(TEXT("%s: Y"), *Label), Parsed.Y, Original.Y, SerializationTolerance);
		Test.TestEqual(*FString::Printf(TEXT("%s: Z"), *Label), Parsed.Z, Original.Z, SerializationTolerance);
	}

	// Serializes Original to a line, reparses it, verifies the wrapper fields every payload shares, and
	// returns the parsed payload for the case's own field checks. Returns nullptr when parsing failed or
	// the payload alternative did not survive - the errors are already reported.
	template <typename PayloadType>
	const PayloadType* RoundTrip(FAutomationTestBase& Test, const FString& Label, const FInputReplayEvent& Original, FInputReplayEvent& OutParsed)
	{
		const FString Line = UE::InputReplay::EventToJsonLine(Original);
		if (!Test.TestTrue(FString::Printf(TEXT("%s: serialized line parses"), *Label), UE::InputReplay::TryParseEventLine(Line, OutParsed)))
		{
			return nullptr;
		}

		Test.TestEqual(*FString::Printf(TEXT("%s: TimeSeconds"), *Label), OutParsed.TimeSeconds, Original.TimeSeconds, SerializationTolerance);
		Test.TestTrue(FString::Printf(TEXT("%s: Channel survives"), *Label), OutParsed.Channel == Original.Channel);
		Test.TestTrue(FString::Printf(TEXT("%s: bHadWindow survives"), *Label), OutParsed.bHadWindow == Original.bHadWindow);
		CheckOptionalPos(Test, Label + TEXT(": CursorSnapshot"), OutParsed.CursorSnapshot, Original.CursorSnapshot);

		const PayloadType* ParsedPayload = OutParsed.Payload.TryGet<PayloadType>();
		Test.TestNotNull(*FString::Printf(TEXT("%s: payload alternative survives"), *Label), ParsedPayload);
		return ParsedPayload;
	}

	// Inner-handler stub: logs every forwarded call as one canonical "name + args" string so tests can
	// assert both that the wrapper forwarded and that the arguments arrived unmodified, and returns
	// bReturnValue from every bool entry point so return-value passthrough is provable in both polarities.
	class FStubInnerHandler final : public FGenericApplicationMessageHandler
	{
	public:
		// Mutable so const entry points (ShouldUsePlatformUserId) can log their forwarding too.
		mutable TArray<FString> Calls;

		bool bReturnValue = true;

		static const TCHAR* ToFlag(bool bValue)
		{
			return bValue ? TEXT("1") : TEXT("0");
		}

		virtual bool OnKeyChar(const TCHAR Character, const bool IsRepeat) override
		{
			Calls.Add(FString::Printf(TEXT("KeyChar %d %s"), static_cast<int32>(Character), ToFlag(IsRepeat)));
			return bReturnValue;
		}

		virtual bool OnKeyDown(const int32 KeyCode, const uint32 CharacterCode, const bool IsRepeat) override
		{
			Calls.Add(FString::Printf(TEXT("KeyDown %d %u %s"), KeyCode, CharacterCode, ToFlag(IsRepeat)));
			return bReturnValue;
		}

		virtual bool OnKeyUp(const int32 KeyCode, const uint32 CharacterCode, const bool IsRepeat) override
		{
			Calls.Add(FString::Printf(TEXT("KeyUp %d %u %s"), KeyCode, CharacterCode, ToFlag(IsRepeat)));
			return bReturnValue;
		}

		virtual bool OnMouseDown(const TSharedPtr<FGenericWindow>& Window, const EMouseButtons::Type Button) override
		{
			Calls.Add(FString::Printf(TEXT("MouseDown %s %d"), ToFlag(Window.IsValid()), static_cast<int32>(Button)));
			return bReturnValue;
		}

		virtual bool OnMouseDown(const TSharedPtr<FGenericWindow>& Window, const EMouseButtons::Type Button, const FVector2D CursorPos) override
		{
			Calls.Add(FString::Printf(TEXT("MouseDownAt %s %d %.2f %.2f"), ToFlag(Window.IsValid()), static_cast<int32>(Button), CursorPos.X, CursorPos.Y));
			return bReturnValue;
		}

		virtual bool OnMouseWheel(const float Delta) override
		{
			Calls.Add(FString::Printf(TEXT("MouseWheel %.2f"), Delta));
			return bReturnValue;
		}

		virtual bool OnMouseWheel(const float Delta, const FVector2D CursorPos) override
		{
			Calls.Add(FString::Printf(TEXT("MouseWheelAt %.2f %.2f %.2f"), Delta, CursorPos.X, CursorPos.Y));
			return bReturnValue;
		}

		virtual bool OnRawMouseMove(const int32 X, const int32 Y) override
		{
			Calls.Add(FString::Printf(TEXT("RawMouseMove %d %d"), X, Y));
			return bReturnValue;
		}

		virtual bool OnControllerAnalog(FGamepadKeyNames::Type KeyName, FPlatformUserId PlatformUserId, FInputDeviceId InputDeviceId, float AnalogValue) override
		{
			Calls.Add(FString::Printf(TEXT("ControllerAnalog %s %d %d %.4f"), *KeyName.ToString(), PlatformUserId.GetInternalId(), InputDeviceId.GetId(), AnalogValue));
			return bReturnValue;
		}

		virtual bool OnControllerButtonPressed(FGamepadKeyNames::Type KeyName, FPlatformUserId PlatformUserId, FInputDeviceId InputDeviceId, bool IsRepeat) override
		{
			Calls.Add(FString::Printf(TEXT("ControllerButtonPressed %s %d %d %s"), *KeyName.ToString(), PlatformUserId.GetInternalId(), InputDeviceId.GetId(), ToFlag(IsRepeat)));
			return bReturnValue;
		}

		virtual bool OnControllerButtonReleased(FGamepadKeyNames::Type KeyName, FPlatformUserId PlatformUserId, FInputDeviceId InputDeviceId, bool IsRepeat) override
		{
			Calls.Add(FString::Printf(TEXT("ControllerButtonReleased %s %d %d %s"), *KeyName.ToString(), PlatformUserId.GetInternalId(), InputDeviceId.GetId(), ToFlag(IsRepeat)));
			return bReturnValue;
		}

		virtual bool OnTouchGesture(EGestureEvent GestureType, const FVector2D& Delta, float WheelDelta, bool bIsDirectionInvertedFromDevice) override
		{
			Calls.Add(FString::Printf(TEXT("TouchGesture %d %.2f %.2f %.2f %s"), static_cast<int32>(GestureType), Delta.X, Delta.Y, WheelDelta, ToFlag(bIsDirectionInvertedFromDevice)));
			return bReturnValue;
		}

		virtual bool OnNativeGestureBegin(EGestureEvent GestureType, const FVector2D& Delta, float Value, bool bIsDirectionInvertedFromDevice, FPlatformUserId PlatformUserId, FInputDeviceId DeviceId) override
		{
			Calls.Add(FString::Printf(TEXT("NativeGestureBegin %d %.2f %.2f %.2f %s %d %d"), static_cast<int32>(GestureType), Delta.X, Delta.Y, Value, ToFlag(bIsDirectionInvertedFromDevice), PlatformUserId.GetInternalId(), DeviceId.GetId()));
			return bReturnValue;
		}

		virtual bool OnTouchStarted(const TSharedPtr<FGenericWindow>& Window, const FVector2D& Location, float Force, int32 TouchIndex, FPlatformUserId PlatformUserId, FInputDeviceId DeviceId) override
		{
			Calls.Add(FString::Printf(TEXT("TouchStarted %s %.2f %.2f %.2f %d %d %d"), ToFlag(Window.IsValid()), Location.X, Location.Y, Force, TouchIndex, PlatformUserId.GetInternalId(), DeviceId.GetId()));
			return bReturnValue;
		}

		virtual bool OnTouchMoved(const FVector2D& Location, float Force, int32 TouchIndex, FPlatformUserId PlatformUserId, FInputDeviceId DeviceID) override
		{
			Calls.Add(FString::Printf(TEXT("TouchMoved %.2f %.2f %.2f %d %d %d"), Location.X, Location.Y, Force, TouchIndex, PlatformUserId.GetInternalId(), DeviceID.GetId()));
			return bReturnValue;
		}

		virtual bool OnTouchEnded(const FVector2D& Location, int32 TouchIndex, FPlatformUserId PlatformUserId, FInputDeviceId DeviceID) override
		{
			Calls.Add(FString::Printf(TEXT("TouchEnded %.2f %.2f %d %d %d"), Location.X, Location.Y, TouchIndex, PlatformUserId.GetInternalId(), DeviceID.GetId()));
			return bReturnValue;
		}

		virtual bool OnMotionDetected(const FVector& Tilt, const FVector& RotationRate, const FVector& Gravity, const FVector& Acceleration, FPlatformUserId PlatformUserId, FInputDeviceId InputDeviceId) override
		{
			Calls.Add(FString::Printf(TEXT("Motion %.2f %.2f %.2f %.2f %.2f %.2f %.2f %.2f %.2f %.2f %.2f %.2f %d %d"),
				Tilt.X, Tilt.Y, Tilt.Z, RotationRate.X, RotationRate.Y, RotationRate.Z,
				Gravity.X, Gravity.Y, Gravity.Z, Acceleration.X, Acceleration.Y, Acceleration.Z,
				PlatformUserId.GetInternalId(), InputDeviceId.GetId()));
			return bReturnValue;
		}

		virtual bool OnApplicationActivationChanged(const bool IsActive) override
		{
			Calls.Add(FString::Printf(TEXT("AppActivation %s"), ToFlag(IsActive)));
			return bReturnValue;
		}

		virtual bool ShouldUsePlatformUserId() const override
		{
			Calls.Add(TEXT("ShouldUsePlatformUserId"));
			return bReturnValue;
		}
	};

	// Sink stub: collects every recorded event verbatim, with its cursor snapshot.
	class FCollectingSink final : public IInputReplayRawEventSink
	{
	public:
		struct FRecorded
		{
			FGenericPlatformInputEvent Event;
			TOptional<FVector2D> CursorSnapshot;
		};

		TArray<FRecorded> Events;

		virtual void RecordRawInputEvent(const FGenericPlatformInputEvent& Event, const TOptional<FVector2D>& CursorSnapshot) override
		{
			Events.Add({ Event, CursorSnapshot });
		}
	};
}

using namespace UE::InputReplayTest::Private;

// Every FInputEventPayload alternative must survive EventToJsonLine -> TryParseEventLine with every
// field intact, including the wrapper fields (fractional timestamps, both channels, cursor snapshot,
// bHadWindow) and the folded-overload variants (mouse events with and without CursorPos).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputReplaySerializationRoundTripTest,
	"PlayerInputDebugger.InputReplay.SerializationRoundTrip",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)

bool FInputReplaySerializationRoundTripTest::RunTest(const FString& /*Parameters*/)
{
	FInputReplayEvent Parsed;

	// KeyChar
	{
		FInputEventKeyChar Original;
		Original.Character = TCHAR(0x0142);
		Original.bRepeat = true;
		FInputReplayEvent Event = MakeEvent(0.0012345678, EInputEventChannel::Platform);
		Event.Payload.Set<FInputEventKeyChar>(Original);
		if (const FInputEventKeyChar* Result = RoundTrip<FInputEventKeyChar>(*this, TEXT("KeyChar"), Event, Parsed))
		{
			TestEqual(TEXT("KeyChar: Character"), static_cast<int32>(Result->Character), static_cast<int32>(Original.Character));
			TestTrue(TEXT("KeyChar: bRepeat"), Result->bRepeat == Original.bRepeat);
		}
	}

	// KeyDown (Game channel to prove the "G" lane round-trips)
	{
		FInputEventKeyDown Original;
		Original.KeyCode = 222;
		Original.CharacterCode = 128512u;
		Original.bRepeat = false;
		FInputReplayEvent Event = MakeEvent(1.0000004321, EInputEventChannel::Game);
		Event.Payload.Set<FInputEventKeyDown>(Original);
		if (const FInputEventKeyDown* Result = RoundTrip<FInputEventKeyDown>(*this, TEXT("KeyDown"), Event, Parsed))
		{
			TestEqual(TEXT("KeyDown: KeyCode"), Result->KeyCode, Original.KeyCode);
			TestEqual(TEXT("KeyDown: CharacterCode"), static_cast<int32>(Result->CharacterCode), static_cast<int32>(Original.CharacterCode));
			TestTrue(TEXT("KeyDown: bRepeat"), Result->bRepeat == Original.bRepeat);
		}
	}

	// KeyUp
	{
		FInputEventKeyUp Original;
		Original.KeyCode = 13;
		Original.CharacterCode = 10u;
		Original.bRepeat = true;
		FInputReplayEvent Event = MakeEvent(2.5000000987, EInputEventChannel::Platform);
		Event.Payload.Set<FInputEventKeyUp>(Original);
		if (const FInputEventKeyUp* Result = RoundTrip<FInputEventKeyUp>(*this, TEXT("KeyUp"), Event, Parsed))
		{
			TestEqual(TEXT("KeyUp: KeyCode"), Result->KeyCode, Original.KeyCode);
			TestEqual(TEXT("KeyUp: CharacterCode"), static_cast<int32>(Result->CharacterCode), static_cast<int32>(Original.CharacterCode));
			TestTrue(TEXT("KeyUp: bRepeat"), Result->bRepeat == Original.bRepeat);
		}
	}

	// MouseDown with payload CursorPos (the window pointer itself cannot persist; bHadWindow stands in)
	{
		FInputEventMouseDown Original;
		Original.Button = EMouseButtons::Thumb01;
		Original.CursorPos = FVector2D(123.25, -456.75);
		FInputReplayEvent Event = MakeEvent(3.0009765625, EInputEventChannel::Platform, /*bHadWindow*/ true);
		Event.Payload.Set<FInputEventMouseDown>(Original);
		if (const FInputEventMouseDown* Result = RoundTrip<FInputEventMouseDown>(*this, TEXT("MouseDown+Pos"), Event, Parsed))
		{
			TestTrue(TEXT("MouseDown+Pos: Button"), Result->Button == Original.Button);
			CheckOptionalPos(*this, TEXT("MouseDown+Pos: CursorPos"), Result->CursorPos, Original.CursorPos);
		}
	}

	// MouseDown without payload CursorPos, cursor snapshot carried at the event level instead
	{
		FInputEventMouseDown Original;
		Original.Button = EMouseButtons::Right;
		FInputReplayEvent Event = MakeEvent(3.1000000111, EInputEventChannel::Platform, /*bHadWindow*/ true, FVector2D(789.5, 12.125));
		Event.Payload.Set<FInputEventMouseDown>(Original);
		if (const FInputEventMouseDown* Result = RoundTrip<FInputEventMouseDown>(*this, TEXT("MouseDown-Pos"), Event, Parsed))
		{
			TestTrue(TEXT("MouseDown-Pos: Button"), Result->Button == Original.Button);
			TestFalse(TEXT("MouseDown-Pos: CursorPos stays unset"), Result->CursorPos.IsSet());
		}
	}

	// MouseUp with payload CursorPos
	{
		FInputEventMouseUp Original;
		Original.Button = EMouseButtons::Middle;
		Original.CursorPos = FVector2D(55.5, 66.25);
		FInputReplayEvent Event = MakeEvent(4.0000001234, EInputEventChannel::Platform);
		Event.Payload.Set<FInputEventMouseUp>(Original);
		if (const FInputEventMouseUp* Result = RoundTrip<FInputEventMouseUp>(*this, TEXT("MouseUp+Pos"), Event, Parsed))
		{
			TestTrue(TEXT("MouseUp+Pos: Button"), Result->Button == Original.Button);
			CheckOptionalPos(*this, TEXT("MouseUp+Pos: CursorPos"), Result->CursorPos, Original.CursorPos);
		}
	}

	// MouseUp without payload CursorPos
	{
		FInputEventMouseUp Original;
		Original.Button = EMouseButtons::Left;
		FInputReplayEvent Event = MakeEvent(4.1000000222, EInputEventChannel::Platform, /*bHadWindow*/ false, FVector2D(-1.5, 2048.75));
		Event.Payload.Set<FInputEventMouseUp>(Original);
		if (const FInputEventMouseUp* Result = RoundTrip<FInputEventMouseUp>(*this, TEXT("MouseUp-Pos"), Event, Parsed))
		{
			TestTrue(TEXT("MouseUp-Pos: Button"), Result->Button == Original.Button);
			TestFalse(TEXT("MouseUp-Pos: CursorPos stays unset"), Result->CursorPos.IsSet());
		}
	}

	// MouseDoubleClick
	{
		FInputEventMouseDoubleClick Original;
		Original.Button = EMouseButtons::Thumb02;
		Original.CursorPos = FVector2D(640.5, 360.25);
		FInputReplayEvent Event = MakeEvent(5.0000009999, EInputEventChannel::Platform, /*bHadWindow*/ true);
		Event.Payload.Set<FInputEventMouseDoubleClick>(Original);
		if (const FInputEventMouseDoubleClick* Result = RoundTrip<FInputEventMouseDoubleClick>(*this, TEXT("MouseDoubleClick"), Event, Parsed))
		{
			TestTrue(TEXT("MouseDoubleClick: Button"), Result->Button == Original.Button);
			CheckOptionalPos(*this, TEXT("MouseDoubleClick: CursorPos"), Result->CursorPos, Original.CursorPos);
		}
	}

	// MouseWheel with payload CursorPos
	{
		FInputEventMouseWheel Original;
		Original.Delta = -3.5f;
		Original.CursorPos = FVector2D(4.0, 8.0);
		FInputReplayEvent Event = MakeEvent(6.0000000456, EInputEventChannel::Platform);
		Event.Payload.Set<FInputEventMouseWheel>(Original);
		if (const FInputEventMouseWheel* Result = RoundTrip<FInputEventMouseWheel>(*this, TEXT("MouseWheel+Pos"), Event, Parsed))
		{
			TestEqual(TEXT("MouseWheel+Pos: Delta"), Result->Delta, Original.Delta, static_cast<float>(SerializationTolerance));
			CheckOptionalPos(*this, TEXT("MouseWheel+Pos: CursorPos"), Result->CursorPos, Original.CursorPos);
		}
	}

	// MouseWheel without payload CursorPos
	{
		FInputEventMouseWheel Original;
		Original.Delta = 0.0625f;
		FInputReplayEvent Event = MakeEvent(6.1000000789, EInputEventChannel::Platform, /*bHadWindow*/ false, FVector2D(320.5, 240.25));
		Event.Payload.Set<FInputEventMouseWheel>(Original);
		if (const FInputEventMouseWheel* Result = RoundTrip<FInputEventMouseWheel>(*this, TEXT("MouseWheel-Pos"), Event, Parsed))
		{
			TestEqual(TEXT("MouseWheel-Pos: Delta"), Result->Delta, Original.Delta, static_cast<float>(SerializationTolerance));
			TestFalse(TEXT("MouseWheel-Pos: CursorPos stays unset"), Result->CursorPos.IsSet());
		}
	}

	// MouseMove (empty payload; the event-level cursor snapshot is what playback needs)
	{
		FInputReplayEvent Event = MakeEvent(7.0000123456, EInputEventChannel::Platform, /*bHadWindow*/ false, FVector2D(2560.25, 1440.75));
		Event.Payload.Set<FInputEventMouseMove>(FInputEventMouseMove());
		RoundTrip<FInputEventMouseMove>(*this, TEXT("MouseMove"), Event, Parsed);
	}

	// RawMouseMove
	{
		FInputEventRawMouseMove Original;
		Original.X = -17;
		Original.Y = 42;
		FInputReplayEvent Event = MakeEvent(8.0000000001, EInputEventChannel::Platform);
		Event.Payload.Set<FInputEventRawMouseMove>(Original);
		if (const FInputEventRawMouseMove* Result = RoundTrip<FInputEventRawMouseMove>(*this, TEXT("RawMouseMove"), Event, Parsed))
		{
			TestEqual(TEXT("RawMouseMove: X"), Result->X, Original.X);
			TestEqual(TEXT("RawMouseMove: Y"), Result->Y, Original.Y);
		}
	}

	// CursorSet (empty payload)
	{
		FInputReplayEvent Event = MakeEvent(9.0000456789, EInputEventChannel::Platform, /*bHadWindow*/ false, FVector2D(10.5, -20.25));
		Event.Payload.Set<FInputEventCursorSet>(FInputEventCursorSet());
		RoundTrip<FInputEventCursorSet>(*this, TEXT("CursorSet"), Event, Parsed);
	}

	// ControllerAnalog
	{
		FInputEventControllerAnalog Original;
		Original.KeyName = FName("Gamepad_LeftTriggerAxis");
		Original.PlatformUser = MakeUser(3);
		Original.InputDevice = MakeDevice(7);
		Original.AnalogValue = -0.73828125f;
		FInputReplayEvent Event = MakeEvent(10.0000004567, EInputEventChannel::Game);
		Event.Payload.Set<FInputEventControllerAnalog>(Original);
		if (const FInputEventControllerAnalog* Result = RoundTrip<FInputEventControllerAnalog>(*this, TEXT("ControllerAnalog"), Event, Parsed))
		{
			TestEqual(TEXT("ControllerAnalog: KeyName"), Result->KeyName, Original.KeyName);
			TestTrue(TEXT("ControllerAnalog: PlatformUser"), Result->PlatformUser == Original.PlatformUser);
			TestTrue(TEXT("ControllerAnalog: InputDevice"), Result->InputDevice == Original.InputDevice);
			TestEqual(TEXT("ControllerAnalog: AnalogValue"), Result->AnalogValue, Original.AnalogValue, static_cast<float>(SerializationTolerance));
		}
	}

	// ControllerButton pressed and released
	{
		const bool PressedStates[] = { true, false };
		for (bool bPressed : PressedStates)
		{
			const FString Label = FString::Printf(TEXT("ControllerButton(%s)"), bPressed ? TEXT("pressed") : TEXT("released"));
			FInputEventControllerButton Original;
			Original.KeyName = FName("Gamepad_FaceButton_Bottom");
			Original.PlatformUser = MakeUser(bPressed ? 1 : 0);
			Original.InputDevice = MakeDevice(bPressed ? 2 : 4);
			Original.bRepeat = bPressed;
			Original.bPressed = bPressed;
			FInputReplayEvent Event = MakeEvent(11.0000007890 + (bPressed ? 0.0 : 0.1), EInputEventChannel::Game);
			Event.Payload.Set<FInputEventControllerButton>(Original);
			if (const FInputEventControllerButton* Result = RoundTrip<FInputEventControllerButton>(*this, Label, Event, Parsed))
			{
				TestEqual(*FString::Printf(TEXT("%s: KeyName"), *Label), Result->KeyName, Original.KeyName);
				TestTrue(FString::Printf(TEXT("%s: PlatformUser"), *Label), Result->PlatformUser == Original.PlatformUser);
				TestTrue(FString::Printf(TEXT("%s: InputDevice"), *Label), Result->InputDevice == Original.InputDevice);
				TestTrue(FString::Printf(TEXT("%s: bRepeat"), *Label), Result->bRepeat == Original.bRepeat);
				TestTrue(FString::Printf(TEXT("%s: bPressed"), *Label), Result->bPressed == Original.bPressed);
			}
		}
	}

	// BeginGesture / EndGesture (empty payloads)
	{
		FInputReplayEvent Event = MakeEvent(12.0000000345, EInputEventChannel::Platform);
		Event.Payload.Set<FInputEventBeginGesture>(FInputEventBeginGesture());
		RoundTrip<FInputEventBeginGesture>(*this, TEXT("BeginGesture"), Event, Parsed);

		Event = MakeEvent(12.1000000678, EInputEventChannel::Platform);
		Event.Payload.Set<FInputEventEndGesture>(FInputEventEndGesture());
		RoundTrip<FInputEventEndGesture>(*this, TEXT("EndGesture"), Event, Parsed);
	}

	// TouchGesture
	{
		FInputEventTouchGesture Original;
		Original.GestureType = EGestureEvent::Magnify;
		Original.Delta = FVector2D(1.5, -2.25);
		Original.WheelDelta = 0.375f;
		Original.bIsDirectionInvertedFromDevice = true;
		FInputReplayEvent Event = MakeEvent(13.0000000912, EInputEventChannel::Platform);
		Event.Payload.Set<FInputEventTouchGesture>(Original);
		if (const FInputEventTouchGesture* Result = RoundTrip<FInputEventTouchGesture>(*this, TEXT("TouchGesture"), Event, Parsed))
		{
			TestTrue(TEXT("TouchGesture: GestureType"), Result->GestureType == Original.GestureType);
			CheckVector2D(*this, TEXT("TouchGesture: Delta"), Result->Delta, Original.Delta);
			TestEqual(TEXT("TouchGesture: WheelDelta"), Result->WheelDelta, Original.WheelDelta, static_cast<float>(SerializationTolerance));
			TestTrue(TEXT("TouchGesture: bIsDirectionInvertedFromDevice"), Result->bIsDirectionInvertedFromDevice == Original.bIsDirectionInvertedFromDevice);
		}
	}

	// NativeGesture across all three phases
	{
		const ENativeGesturePhase Phases[] = { ENativeGesturePhase::Begin, ENativeGesturePhase::Update, ENativeGesturePhase::End };
		for (ENativeGesturePhase Phase : Phases)
		{
			const FString Label = FString::Printf(TEXT("NativeGesture(phase %d)"), static_cast<int32>(Phase));
			FInputEventNativeGesture Original;
			Original.Phase = Phase;
			Original.GestureType = EGestureEvent::Rotate;
			Original.Delta = FVector2D(0.5, 0.25);
			Original.Value = 0.875f;
			Original.bIsDirectionInvertedFromDevice = (Phase == ENativeGesturePhase::Update);
			Original.PlatformUser = MakeUser(2);
			Original.InputDevice = MakeDevice(3);
			FInputReplayEvent Event = MakeEvent(14.0000000135 + 0.1 * static_cast<double>(Phase), EInputEventChannel::Platform);
			Event.Payload.Set<FInputEventNativeGesture>(Original);
			if (const FInputEventNativeGesture* Result = RoundTrip<FInputEventNativeGesture>(*this, Label, Event, Parsed))
			{
				TestTrue(FString::Printf(TEXT("%s: Phase"), *Label), Result->Phase == Original.Phase);
				TestTrue(FString::Printf(TEXT("%s: GestureType"), *Label), Result->GestureType == Original.GestureType);
				CheckVector2D(*this, Label + TEXT(": Delta"), Result->Delta, Original.Delta);
				TestEqual(*FString::Printf(TEXT("%s: Value"), *Label), Result->Value, Original.Value, static_cast<float>(SerializationTolerance));
				TestTrue(FString::Printf(TEXT("%s: bIsDirectionInvertedFromDevice"), *Label), Result->bIsDirectionInvertedFromDevice == Original.bIsDirectionInvertedFromDevice);
				TestTrue(FString::Printf(TEXT("%s: PlatformUser"), *Label), Result->PlatformUser == Original.PlatformUser);
				TestTrue(FString::Printf(TEXT("%s: InputDevice"), *Label), Result->InputDevice == Original.InputDevice);
			}
		}
	}

	// Touch across all five phases (only Started carries a window at record time)
	{
		const ETouchEventPhase Phases[] = { ETouchEventPhase::Started, ETouchEventPhase::Moved, ETouchEventPhase::Ended, ETouchEventPhase::ForceChanged, ETouchEventPhase::FirstMove };
		for (ETouchEventPhase Phase : Phases)
		{
			const int32 PhaseIndex = static_cast<int32>(Phase);
			const FString Label = FString::Printf(TEXT("Touch(phase %d)"), PhaseIndex);
			FInputEventTouch Original;
			Original.Phase = Phase;
			Original.Location = FVector2D(1920.5 + PhaseIndex, 1080.25 - PhaseIndex);
			Original.Force = 0.75f;
			Original.TouchIndex = PhaseIndex + 1;
			Original.PlatformUser = MakeUser(0);
			Original.InputDevice = MakeDevice(1);
			FInputReplayEvent Event = MakeEvent(15.0000000246 + 0.1 * PhaseIndex, EInputEventChannel::Platform, /*bHadWindow*/ Phase == ETouchEventPhase::Started);
			Event.Payload.Set<FInputEventTouch>(Original);
			if (const FInputEventTouch* Result = RoundTrip<FInputEventTouch>(*this, Label, Event, Parsed))
			{
				TestTrue(FString::Printf(TEXT("%s: Phase"), *Label), Result->Phase == Original.Phase);
				CheckVector2D(*this, Label + TEXT(": Location"), Result->Location, Original.Location);
				TestEqual(*FString::Printf(TEXT("%s: Force"), *Label), Result->Force, Original.Force, static_cast<float>(SerializationTolerance));
				TestEqual(*FString::Printf(TEXT("%s: TouchIndex"), *Label), Result->TouchIndex, Original.TouchIndex);
				TestTrue(FString::Printf(TEXT("%s: PlatformUser"), *Label), Result->PlatformUser == Original.PlatformUser);
				TestTrue(FString::Printf(TEXT("%s: InputDevice"), *Label), Result->InputDevice == Original.InputDevice);
			}
		}
	}

	// Motion
	{
		FInputEventMotion Original;
		Original.Tilt = FVector(0.123456789012, -1.5, 2.25);
		Original.RotationRate = FVector(3.5, -4.75, 5.125);
		Original.Gravity = FVector(0.0, 0.0, -9.80665);
		Original.Acceleration = FVector(-0.001220703125, 0.5, 100.75);
		Original.PlatformUser = MakeUser(5);
		Original.InputDevice = MakeDevice(8);
		FInputReplayEvent Event = MakeEvent(16.0000000369, EInputEventChannel::Game);
		Event.Payload.Set<FInputEventMotion>(Original);
		if (const FInputEventMotion* Result = RoundTrip<FInputEventMotion>(*this, TEXT("Motion"), Event, Parsed))
		{
			CheckVector(*this, TEXT("Motion: Tilt"), Result->Tilt, Original.Tilt);
			CheckVector(*this, TEXT("Motion: RotationRate"), Result->RotationRate, Original.RotationRate);
			CheckVector(*this, TEXT("Motion: Gravity"), Result->Gravity, Original.Gravity);
			CheckVector(*this, TEXT("Motion: Acceleration"), Result->Acceleration, Original.Acceleration);
			TestTrue(TEXT("Motion: PlatformUser"), Result->PlatformUser == Original.PlatformUser);
			TestTrue(TEXT("Motion: InputDevice"), Result->InputDevice == Original.InputDevice);
		}
	}

	// DeviceMappingChange
	{
		FInputEventDeviceMappingChange Original;
		Original.InputDevice = FInputDeviceId::CreateFromInternalId(5);
		Original.NewPlatformUser = FPlatformUserId::CreateFromInternalId(1);
		Original.OldPlatformUser = FPlatformUserId::CreateFromInternalId(0);
		Original.ConnectionState = EInputDeviceConnectionState::Connected;
		// Above 2^53: would lose precision if serialized as a JSON number.
		Original.ConsumerSequence = 0x0123456789ABCDEFull;
		FInputReplayEvent Event;
		Event.Payload.Set<FInputEventDeviceMappingChange>(Original);
		if (const FInputEventDeviceMappingChange* Result = RoundTrip<FInputEventDeviceMappingChange>(*this, TEXT("DeviceMappingChange"), Event, Parsed))
		{
			TestTrue(TEXT("DeviceMappingChange: InputDevice"), Result->InputDevice == Original.InputDevice);
			TestTrue(TEXT("DeviceMappingChange: NewPlatformUser"), Result->NewPlatformUser == Original.NewPlatformUser);
			TestTrue(TEXT("DeviceMappingChange: OldPlatformUser"), Result->OldPlatformUser == Original.OldPlatformUser);
			TestTrue(TEXT("DeviceMappingChange: ConnectionState"), Result->ConnectionState == Original.ConnectionState);
			TestTrue(TEXT("DeviceMappingChange: ConsumerSequence"), Result->ConsumerSequence == Original.ConsumerSequence);
		}
	}

	// Flush
	{
		FInputEventFlush Original;
		Original.Reason = EInputFlushReason::WindowDeactivated;
		FInputReplayEvent Event;
		Event.Payload.Set<FInputEventFlush>(Original);
		if (const FInputEventFlush* Result = RoundTrip<FInputEventFlush>(*this, TEXT("Flush"), Event, Parsed))
		{
			TestTrue(TEXT("Flush: Reason"), Result->Reason == Original.Reason);
		}
	}

	// Header round-trip
	{
		FInputReplayFileHeader Header;
		Header.BuildVersion = TEXT("++Fortnite+Main-CL-99999999");
		Header.Platform = TEXT("WindowsClient");
		Header.RecordedAtUtc = TEXT("2026-08-04T12:34:56.789Z");
		Header.bInputThreadWasRunning = true;
		Header.PrimaryDisplaySize = FIntPoint(3840, 2160);

		FInputReplayFileHeader ParsedHeader;
		if (TestTrue(TEXT("Header: serialized line parses"), UE::InputReplay::TryParseHeaderLine(UE::InputReplay::HeaderToJsonLine(Header), ParsedHeader)))
		{
			TestEqual(TEXT("Header: Version"), ParsedHeader.Version, Header.Version);
			TestEqual(TEXT("Header: BuildVersion"), ParsedHeader.BuildVersion, Header.BuildVersion);
			TestEqual(TEXT("Header: Platform"), ParsedHeader.Platform, Header.Platform);
			TestEqual(TEXT("Header: RecordedAtUtc"), ParsedHeader.RecordedAtUtc, Header.RecordedAtUtc);
			TestTrue(TEXT("Header: bInputThreadWasRunning"), ParsedHeader.bInputThreadWasRunning == Header.bInputThreadWasRunning);
			TestTrue(TEXT("Header: PrimaryDisplaySize"), ParsedHeader.PrimaryDisplaySize == Header.PrimaryDisplaySize);
		}
	}

	// A header from a newer schema must be rejected so old builds refuse files they cannot interpret.
	{
		FInputReplayFileHeader FutureHeader;
		FutureHeader.Version = FInputReplayFileHeader::CurrentVersion + 1;
		FInputReplayFileHeader ParsedHeader;
		TestFalse(TEXT("Header: future version rejected"), UE::InputReplay::TryParseHeaderLine(UE::InputReplay::HeaderToJsonLine(FutureHeader), ParsedHeader));
	}

	// Malformed lines must fail cleanly - the file reader skips them rather than aborting.
	{
		FInputReplayEvent Unused;
		TestFalse(TEXT("Malformed: truncated JSON rejected"), UE::InputReplay::TryParseEventLine(TEXT("{\"E\":\"KeyDown\",\"KeyCode\":"), Unused));
		TestFalse(TEXT("Malformed: unknown event type rejected"), UE::InputReplay::TryParseEventLine(TEXT("{\"T\":1.0,\"E\":\"WarpDrive\"}"), Unused));
		TestFalse(TEXT("Malformed: object without E rejected"), UE::InputReplay::TryParseEventLine(TEXT("{\"T\":1.0}"), Unused));
		TestFalse(TEXT("Malformed: empty line rejected"), UE::InputReplay::TryParseEventLine(FString(), Unused));
		TestFalse(TEXT("Malformed: infinite time rejected"), UE::InputReplay::TryParseEventLine(TEXT("{\"T\":1e999,\"E\":\"Flush\"}"), Unused));
		TestFalse(TEXT("Malformed: negative time rejected"), UE::InputReplay::TryParseEventLine(TEXT("{\"T\":-1.0,\"E\":\"Flush\"}"), Unused));
		TestFalse(TEXT("Malformed: out-of-range Flush Reason rejected"), UE::InputReplay::TryParseEventLine(TEXT("{\"T\":1.0,\"E\":\"Flush\",\"Reason\":99}"), Unused));
		TestFalse(TEXT("Malformed: out-of-range DeviceMapping State rejected"), UE::InputReplay::TryParseEventLine(TEXT("{\"T\":1.0,\"E\":\"DeviceMapping\",\"State\":99}"), Unused));
		TestTrue(TEXT("Well-formed Flush line parses"), UE::InputReplay::TryParseEventLine(TEXT("{\"T\":1.0,\"E\":\"Flush\",\"Reason\":0}"), Unused));

		FInputReplayFileHeader UnusedHeader;
		TestFalse(TEXT("Header: event line rejected as header"), UE::InputReplay::TryParseHeaderLine(TEXT("{\"E\":\"KeyUp\"}"), UnusedHeader));
		TestFalse(TEXT("Header: empty line rejected"), UE::InputReplay::TryParseHeaderLine(FString(), UnusedHeader));
	}

	return true;
}

// The recording wrapper must be behavior-neutral: an input call reaches the sink as the right payload
// AND reaches the inner handler with identical arguments and return value; non-input calls forward
// without being recorded. This exercises a representative subset of the overridden input surface, not
// every overload (e.g. the OnMouseUp / OnMouseDoubleClick overloads, OnMouseMove, OnCursorSet, the touch
// force/first-move calls and the gesture begin/update/end calls are not covered here).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputReplayRecordingWrapperTest,
	"PlayerInputDebugger.InputReplay.RecordingWrapperCapturesAndForwards",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)

bool FInputReplayRecordingWrapperTest::RunTest(const FString& /*Parameters*/)
{
	TSharedRef<FStubInnerHandler> Inner = MakeShared<FStubInnerHandler>();
	FCollectingSink Sink;
	// An empty application weak pointer is a supported degenerate case: cursor snapshots just stay unset.
	FInputReplayRecordingMessageHandler Wrapper(Inner, TWeakPtr<GenericApplication>());
	Wrapper.SetSink(&Sink);

	int32 ExpectedRecorded = 0;

	auto CheckForwarded = [this, &Inner](const TCHAR* Context, const FString& ExpectedCall)
	{
		if (TestTrue(FString::Printf(TEXT("%s: inner handler was called"), Context), Inner->Calls.Num() > 0))
		{
			TestEqual(*FString::Printf(TEXT("%s: forwarded arguments"), Context), Inner->Calls.Last(), ExpectedCall);
		}
	};

	auto LatestRecorded = [this, &Sink](const TCHAR* Context, int32 ExpectedCount) -> const FCollectingSink::FRecorded*
	{
		if (!TestEqual(*FString::Printf(TEXT("%s: recorded event count"), Context), Sink.Events.Num(), ExpectedCount))
		{
			return nullptr;
		}
		return &Sink.Events.Last();
	};

	// Keyboard
	Inner->bReturnValue = false;
	TestFalse(TEXT("OnKeyChar returns the inner value"), Wrapper.OnKeyChar(TCHAR(0x0142), true));
	CheckForwarded(TEXT("OnKeyChar"), FString::Printf(TEXT("KeyChar %d %s"), 0x0142, TEXT("1")));
	if (const FCollectingSink::FRecorded* Recorded = LatestRecorded(TEXT("OnKeyChar"), ++ExpectedRecorded))
	{
		const FInputEventKeyChar* Payload = Recorded->Event.Payload.TryGet<FInputEventKeyChar>();
		if (TestNotNull(TEXT("OnKeyChar: payload type"), Payload))
		{
			TestEqual(TEXT("OnKeyChar: Character"), static_cast<int32>(Payload->Character), 0x0142);
			TestTrue(TEXT("OnKeyChar: bRepeat"), Payload->bRepeat);
		}
		TestTrue(TEXT("OnKeyChar: timestamp stamped"), Recorded->Event.EventTimestamp != 0u);
		TestTrue(TEXT("OnKeyChar: thread-default producer channel"), Recorded->Event.Channel == EInputEventChannel::Platform);
	}

	Inner->bReturnValue = true;
	TestTrue(TEXT("OnKeyDown returns the inner value"), Wrapper.OnKeyDown(65, 97u, false));
	CheckForwarded(TEXT("OnKeyDown"), FString::Printf(TEXT("KeyDown %d %u %s"), 65, 97u, TEXT("0")));
	if (const FCollectingSink::FRecorded* Recorded = LatestRecorded(TEXT("OnKeyDown"), ++ExpectedRecorded))
	{
		const FInputEventKeyDown* Payload = Recorded->Event.Payload.TryGet<FInputEventKeyDown>();
		if (TestNotNull(TEXT("OnKeyDown: payload type"), Payload))
		{
			TestEqual(TEXT("OnKeyDown: KeyCode"), Payload->KeyCode, 65);
			TestEqual(TEXT("OnKeyDown: CharacterCode"), static_cast<int32>(Payload->CharacterCode), 97);
			TestFalse(TEXT("OnKeyDown: bRepeat"), Payload->bRepeat);
		}
	}

	Inner->bReturnValue = false;
	TestFalse(TEXT("OnKeyUp returns the inner value"), Wrapper.OnKeyUp(66, 98u, true));
	CheckForwarded(TEXT("OnKeyUp"), FString::Printf(TEXT("KeyUp %d %u %s"), 66, 98u, TEXT("1")));
	if (const FCollectingSink::FRecorded* Recorded = LatestRecorded(TEXT("OnKeyUp"), ++ExpectedRecorded))
	{
		const FInputEventKeyUp* Payload = Recorded->Event.Payload.TryGet<FInputEventKeyUp>();
		if (TestNotNull(TEXT("OnKeyUp: payload type"), Payload))
		{
			TestEqual(TEXT("OnKeyUp: KeyCode"), Payload->KeyCode, 66);
			TestEqual(TEXT("OnKeyUp: CharacterCode"), static_cast<int32>(Payload->CharacterCode), 98);
			TestTrue(TEXT("OnKeyUp: bRepeat"), Payload->bRepeat);
		}
	}

	// Mouse down, positionless overload: payload CursorPos unset, and with no application to sample the
	// event-level snapshot stays unset too.
	Inner->bReturnValue = true;
	TestTrue(TEXT("OnMouseDown returns the inner value"), Wrapper.OnMouseDown(nullptr, EMouseButtons::Thumb01));
	CheckForwarded(TEXT("OnMouseDown"), FString::Printf(TEXT("MouseDown %s %d"), TEXT("0"), static_cast<int32>(EMouseButtons::Thumb01)));
	if (const FCollectingSink::FRecorded* Recorded = LatestRecorded(TEXT("OnMouseDown"), ++ExpectedRecorded))
	{
		const FInputEventMouseDown* Payload = Recorded->Event.Payload.TryGet<FInputEventMouseDown>();
		if (TestNotNull(TEXT("OnMouseDown: payload type"), Payload))
		{
			TestTrue(TEXT("OnMouseDown: Button"), Payload->Button == EMouseButtons::Thumb01);
			TestFalse(TEXT("OnMouseDown: payload CursorPos unset"), Payload->CursorPos.IsSet());
		}
		TestFalse(TEXT("OnMouseDown: snapshot unset without an application"), Recorded->CursorSnapshot.IsSet());
	}

	// Mouse down, positioned overload: the position rides in the payload, no snapshot is sampled.
	const FVector2D MouseDownPos(120.5, -33.25);
	Inner->bReturnValue = false;
	TestFalse(TEXT("OnMouseDown(pos) returns the inner value"), Wrapper.OnMouseDown(nullptr, EMouseButtons::Right, MouseDownPos));
	CheckForwarded(TEXT("OnMouseDown(pos)"), FString::Printf(TEXT("MouseDownAt %s %d %.2f %.2f"), TEXT("0"), static_cast<int32>(EMouseButtons::Right), MouseDownPos.X, MouseDownPos.Y));
	if (const FCollectingSink::FRecorded* Recorded = LatestRecorded(TEXT("OnMouseDown(pos)"), ++ExpectedRecorded))
	{
		const FInputEventMouseDown* Payload = Recorded->Event.Payload.TryGet<FInputEventMouseDown>();
		if (TestNotNull(TEXT("OnMouseDown(pos): payload type"), Payload))
		{
			TestTrue(TEXT("OnMouseDown(pos): Button"), Payload->Button == EMouseButtons::Right);
			CheckOptionalPos(*this, TEXT("OnMouseDown(pos): payload CursorPos"), Payload->CursorPos, MouseDownPos);
		}
	}

	// Mouse wheel, positioned overload
	const FVector2D WheelPos(4.0, 8.0);
	Inner->bReturnValue = true;
	TestTrue(TEXT("OnMouseWheel(pos) returns the inner value"), Wrapper.OnMouseWheel(2.5f, WheelPos));
	CheckForwarded(TEXT("OnMouseWheel(pos)"), FString::Printf(TEXT("MouseWheelAt %.2f %.2f %.2f"), 2.5f, WheelPos.X, WheelPos.Y));
	if (const FCollectingSink::FRecorded* Recorded = LatestRecorded(TEXT("OnMouseWheel(pos)"), ++ExpectedRecorded))
	{
		const FInputEventMouseWheel* Payload = Recorded->Event.Payload.TryGet<FInputEventMouseWheel>();
		if (TestNotNull(TEXT("OnMouseWheel(pos): payload type"), Payload))
		{
			TestEqual(TEXT("OnMouseWheel(pos): Delta"), Payload->Delta, 2.5f);
			CheckOptionalPos(*this, TEXT("OnMouseWheel(pos): payload CursorPos"), Payload->CursorPos, WheelPos);
		}
	}

	// Raw mouse move
	Inner->bReturnValue = false;
	TestFalse(TEXT("OnRawMouseMove returns the inner value"), Wrapper.OnRawMouseMove(-5, 9));
	CheckForwarded(TEXT("OnRawMouseMove"), FString::Printf(TEXT("RawMouseMove %d %d"), -5, 9));
	if (const FCollectingSink::FRecorded* Recorded = LatestRecorded(TEXT("OnRawMouseMove"), ++ExpectedRecorded))
	{
		const FInputEventRawMouseMove* Payload = Recorded->Event.Payload.TryGet<FInputEventRawMouseMove>();
		if (TestNotNull(TEXT("OnRawMouseMove: payload type"), Payload))
		{
			TestEqual(TEXT("OnRawMouseMove: X"), Payload->X, -5);
			TestEqual(TEXT("OnRawMouseMove: Y"), Payload->Y, 9);
		}
	}

	// Controller analog
	const FName AnalogKey(TEXT("Gamepad_RightY"));
	Inner->bReturnValue = true;
	TestTrue(TEXT("OnControllerAnalog returns the inner value"), Wrapper.OnControllerAnalog(AnalogKey, MakeUser(2), MakeDevice(5), 0.625f));
	CheckForwarded(TEXT("OnControllerAnalog"), FString::Printf(TEXT("ControllerAnalog %s %d %d %.4f"), *AnalogKey.ToString(), 2, 5, 0.625f));
	if (const FCollectingSink::FRecorded* Recorded = LatestRecorded(TEXT("OnControllerAnalog"), ++ExpectedRecorded))
	{
		const FInputEventControllerAnalog* Payload = Recorded->Event.Payload.TryGet<FInputEventControllerAnalog>();
		if (TestNotNull(TEXT("OnControllerAnalog: payload type"), Payload))
		{
			TestEqual(TEXT("OnControllerAnalog: KeyName"), Payload->KeyName, AnalogKey);
			TestTrue(TEXT("OnControllerAnalog: PlatformUser"), Payload->PlatformUser == MakeUser(2));
			TestTrue(TEXT("OnControllerAnalog: InputDevice"), Payload->InputDevice == MakeDevice(5));
			TestEqual(TEXT("OnControllerAnalog: AnalogValue"), Payload->AnalogValue, 0.625f);
		}
	}

	// Controller button, both directions - the wrapper must fold the pressed/released pair into
	// bPressed on the payload.
	const FName ButtonKey(TEXT("Gamepad_FaceButton_Top"));
	Inner->bReturnValue = false;
	TestFalse(TEXT("OnControllerButtonPressed returns the inner value"), Wrapper.OnControllerButtonPressed(ButtonKey, MakeUser(1), MakeDevice(3), true));
	CheckForwarded(TEXT("OnControllerButtonPressed"), FString::Printf(TEXT("ControllerButtonPressed %s %d %d %s"), *ButtonKey.ToString(), 1, 3, TEXT("1")));
	if (const FCollectingSink::FRecorded* Recorded = LatestRecorded(TEXT("OnControllerButtonPressed"), ++ExpectedRecorded))
	{
		const FInputEventControllerButton* Payload = Recorded->Event.Payload.TryGet<FInputEventControllerButton>();
		if (TestNotNull(TEXT("OnControllerButtonPressed: payload type"), Payload))
		{
			TestEqual(TEXT("OnControllerButtonPressed: KeyName"), Payload->KeyName, ButtonKey);
			TestTrue(TEXT("OnControllerButtonPressed: PlatformUser"), Payload->PlatformUser == MakeUser(1));
			TestTrue(TEXT("OnControllerButtonPressed: InputDevice"), Payload->InputDevice == MakeDevice(3));
			TestTrue(TEXT("OnControllerButtonPressed: bRepeat"), Payload->bRepeat);
			TestTrue(TEXT("OnControllerButtonPressed: bPressed"), Payload->bPressed);
		}
	}

	Inner->bReturnValue = true;
	TestTrue(TEXT("OnControllerButtonReleased returns the inner value"), Wrapper.OnControllerButtonReleased(ButtonKey, MakeUser(1), MakeDevice(3), false));
	CheckForwarded(TEXT("OnControllerButtonReleased"), FString::Printf(TEXT("ControllerButtonReleased %s %d %d %s"), *ButtonKey.ToString(), 1, 3, TEXT("0")));
	if (const FCollectingSink::FRecorded* Recorded = LatestRecorded(TEXT("OnControllerButtonReleased"), ++ExpectedRecorded))
	{
		const FInputEventControllerButton* Payload = Recorded->Event.Payload.TryGet<FInputEventControllerButton>();
		if (TestNotNull(TEXT("OnControllerButtonReleased: payload type"), Payload))
		{
			TestFalse(TEXT("OnControllerButtonReleased: bPressed"), Payload->bPressed);
			TestFalse(TEXT("OnControllerButtonReleased: bRepeat"), Payload->bRepeat);
		}
	}

	// Touch started / moved / ended - the wrapper folds the per-phase methods into FInputEventTouch::Phase.
	const FVector2D TouchStart(100.0, 200.0);
	Inner->bReturnValue = false;
	TestFalse(TEXT("OnTouchStarted returns the inner value"), Wrapper.OnTouchStarted(nullptr, TouchStart, 0.75f, 2, MakeUser(0), MakeDevice(1)));
	CheckForwarded(TEXT("OnTouchStarted"), FString::Printf(TEXT("TouchStarted %s %.2f %.2f %.2f %d %d %d"), TEXT("0"), TouchStart.X, TouchStart.Y, 0.75f, 2, 0, 1));
	if (const FCollectingSink::FRecorded* Recorded = LatestRecorded(TEXT("OnTouchStarted"), ++ExpectedRecorded))
	{
		const FInputEventTouch* Payload = Recorded->Event.Payload.TryGet<FInputEventTouch>();
		if (TestNotNull(TEXT("OnTouchStarted: payload type"), Payload))
		{
			TestTrue(TEXT("OnTouchStarted: Phase"), Payload->Phase == ETouchEventPhase::Started);
			CheckVector2D(*this, TEXT("OnTouchStarted: Location"), Payload->Location, TouchStart);
			TestEqual(TEXT("OnTouchStarted: Force"), Payload->Force, 0.75f);
			TestEqual(TEXT("OnTouchStarted: TouchIndex"), Payload->TouchIndex, 2);
		}
	}

	const FVector2D TouchMid(110.0, 210.0);
	Inner->bReturnValue = true;
	TestTrue(TEXT("OnTouchMoved returns the inner value"), Wrapper.OnTouchMoved(TouchMid, 0.5f, 2, MakeUser(0), MakeDevice(1)));
	CheckForwarded(TEXT("OnTouchMoved"), FString::Printf(TEXT("TouchMoved %.2f %.2f %.2f %d %d %d"), TouchMid.X, TouchMid.Y, 0.5f, 2, 0, 1));
	if (const FCollectingSink::FRecorded* Recorded = LatestRecorded(TEXT("OnTouchMoved"), ++ExpectedRecorded))
	{
		const FInputEventTouch* Payload = Recorded->Event.Payload.TryGet<FInputEventTouch>();
		if (TestNotNull(TEXT("OnTouchMoved: payload type"), Payload))
		{
			TestTrue(TEXT("OnTouchMoved: Phase"), Payload->Phase == ETouchEventPhase::Moved);
			CheckVector2D(*this, TEXT("OnTouchMoved: Location"), Payload->Location, TouchMid);
			TestEqual(TEXT("OnTouchMoved: Force"), Payload->Force, 0.5f);
		}
	}

	const FVector2D TouchEnd(120.0, 220.0);
	Inner->bReturnValue = false;
	TestFalse(TEXT("OnTouchEnded returns the inner value"), Wrapper.OnTouchEnded(TouchEnd, 2, MakeUser(0), MakeDevice(1)));
	CheckForwarded(TEXT("OnTouchEnded"), FString::Printf(TEXT("TouchEnded %.2f %.2f %d %d %d"), TouchEnd.X, TouchEnd.Y, 2, 0, 1));
	if (const FCollectingSink::FRecorded* Recorded = LatestRecorded(TEXT("OnTouchEnded"), ++ExpectedRecorded))
	{
		const FInputEventTouch* Payload = Recorded->Event.Payload.TryGet<FInputEventTouch>();
		if (TestNotNull(TEXT("OnTouchEnded: payload type"), Payload))
		{
			TestTrue(TEXT("OnTouchEnded: Phase"), Payload->Phase == ETouchEventPhase::Ended);
			CheckVector2D(*this, TEXT("OnTouchEnded: Location"), Payload->Location, TouchEnd);
			TestEqual(TEXT("OnTouchEnded: Force zeroed"), Payload->Force, 0.0f);
		}
	}

	// Motion
	const FVector Tilt(1.25, -2.5, 3.75);
	const FVector RotationRate(4.5, 5.25, -6.5);
	const FVector Gravity(0.0, 0.0, -9.75);
	const FVector Acceleration(-0.25, 0.5, 100.75);
	Inner->bReturnValue = true;
	TestTrue(TEXT("OnMotionDetected returns the inner value"), Wrapper.OnMotionDetected(Tilt, RotationRate, Gravity, Acceleration, MakeUser(4), MakeDevice(6)));
	CheckForwarded(TEXT("OnMotionDetected"), FString::Printf(TEXT("Motion %.2f %.2f %.2f %.2f %.2f %.2f %.2f %.2f %.2f %.2f %.2f %.2f %d %d"),
		Tilt.X, Tilt.Y, Tilt.Z, RotationRate.X, RotationRate.Y, RotationRate.Z,
		Gravity.X, Gravity.Y, Gravity.Z, Acceleration.X, Acceleration.Y, Acceleration.Z, 4, 6));
	if (const FCollectingSink::FRecorded* Recorded = LatestRecorded(TEXT("OnMotionDetected"), ++ExpectedRecorded))
	{
		const FInputEventMotion* Payload = Recorded->Event.Payload.TryGet<FInputEventMotion>();
		if (TestNotNull(TEXT("OnMotionDetected: payload type"), Payload))
		{
			CheckVector(*this, TEXT("OnMotionDetected: Tilt"), Payload->Tilt, Tilt);
			CheckVector(*this, TEXT("OnMotionDetected: RotationRate"), Payload->RotationRate, RotationRate);
			CheckVector(*this, TEXT("OnMotionDetected: Gravity"), Payload->Gravity, Gravity);
			CheckVector(*this, TEXT("OnMotionDetected: Acceleration"), Payload->Acceleration, Acceleration);
			TestTrue(TEXT("OnMotionDetected: PlatformUser"), Payload->PlatformUser == MakeUser(4));
			TestTrue(TEXT("OnMotionDetected: InputDevice"), Payload->InputDevice == MakeDevice(6));
		}
	}

	// Touch gesture
	const FVector2D GestureDelta(3.5, -4.5);
	Inner->bReturnValue = false;
	TestFalse(TEXT("OnTouchGesture returns the inner value"), Wrapper.OnTouchGesture(EGestureEvent::Scroll, GestureDelta, 1.5f, true));
	CheckForwarded(TEXT("OnTouchGesture"), FString::Printf(TEXT("TouchGesture %d %.2f %.2f %.2f %s"), static_cast<int32>(EGestureEvent::Scroll), GestureDelta.X, GestureDelta.Y, 1.5f, TEXT("1")));
	if (const FCollectingSink::FRecorded* Recorded = LatestRecorded(TEXT("OnTouchGesture"), ++ExpectedRecorded))
	{
		const FInputEventTouchGesture* Payload = Recorded->Event.Payload.TryGet<FInputEventTouchGesture>();
		if (TestNotNull(TEXT("OnTouchGesture: payload type"), Payload))
		{
			TestTrue(TEXT("OnTouchGesture: GestureType"), Payload->GestureType == EGestureEvent::Scroll);
			CheckVector2D(*this, TEXT("OnTouchGesture: Delta"), Payload->Delta, GestureDelta);
			TestEqual(TEXT("OnTouchGesture: WheelDelta"), Payload->WheelDelta, 1.5f);
			TestTrue(TEXT("OnTouchGesture: bIsDirectionInvertedFromDevice"), Payload->bIsDirectionInvertedFromDevice);
		}
	}

	// Native gesture begin - the wrapper stamps the phase from which method was called.
	const FVector2D NativeDelta(0.5, 0.25);
	Inner->bReturnValue = true;
	TestTrue(TEXT("OnNativeGestureBegin returns the inner value"), Wrapper.OnNativeGestureBegin(EGestureEvent::Magnify, NativeDelta, 2.0f, false, MakeUser(1), MakeDevice(2)));
	CheckForwarded(TEXT("OnNativeGestureBegin"), FString::Printf(TEXT("NativeGestureBegin %d %.2f %.2f %.2f %s %d %d"), static_cast<int32>(EGestureEvent::Magnify), NativeDelta.X, NativeDelta.Y, 2.0f, TEXT("0"), 1, 2));
	if (const FCollectingSink::FRecorded* Recorded = LatestRecorded(TEXT("OnNativeGestureBegin"), ++ExpectedRecorded))
	{
		const FInputEventNativeGesture* Payload = Recorded->Event.Payload.TryGet<FInputEventNativeGesture>();
		if (TestNotNull(TEXT("OnNativeGestureBegin: payload type"), Payload))
		{
			TestTrue(TEXT("OnNativeGestureBegin: Phase"), Payload->Phase == ENativeGesturePhase::Begin);
			TestTrue(TEXT("OnNativeGestureBegin: GestureType"), Payload->GestureType == EGestureEvent::Magnify);
			CheckVector2D(*this, TEXT("OnNativeGestureBegin: Delta"), Payload->Delta, NativeDelta);
			TestEqual(TEXT("OnNativeGestureBegin: Value"), Payload->Value, 2.0f);
			TestFalse(TEXT("OnNativeGestureBegin: bIsDirectionInvertedFromDevice"), Payload->bIsDirectionInvertedFromDevice);
		}
	}

	// Non-input entry points must forward (with return passthrough) but never record.
	Inner->bReturnValue = true;
	TestTrue(TEXT("OnApplicationActivationChanged returns the inner value"), Wrapper.OnApplicationActivationChanged(true));
	CheckForwarded(TEXT("OnApplicationActivationChanged"), FString::Printf(TEXT("AppActivation %s"), TEXT("1")));
	TestEqual(TEXT("OnApplicationActivationChanged: nothing recorded"), Sink.Events.Num(), ExpectedRecorded);

	Inner->bReturnValue = false;
	TestFalse(TEXT("ShouldUsePlatformUserId returns the inner value"), Wrapper.ShouldUsePlatformUserId());
	CheckForwarded(TEXT("ShouldUsePlatformUserId"), TEXT("ShouldUsePlatformUserId"));
	TestEqual(TEXT("ShouldUsePlatformUserId: nothing recorded"), Sink.Events.Num(), ExpectedRecorded);

	return true;
}

// With consume-real-input enabled the wrapper must swallow hardware events (handled, unrecorded,
// unforwarded) while events dispatched inside an FInputReplayInjectionScope pass through untouched -
// this is what lets exclusive playback record its own echo without fighting the local mouse.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputReplayConsumeRealInputTest,
	"PlayerInputDebugger.InputReplay.ConsumeRealInputRespectsInjectionScope",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)

bool FInputReplayConsumeRealInputTest::RunTest(const FString& /*Parameters*/)
{
	TSharedRef<FStubInnerHandler> Inner = MakeShared<FStubInnerHandler>();
	FCollectingSink Sink;
	FInputReplayRecordingMessageHandler Wrapper(Inner, TWeakPtr<GenericApplication>());
	Wrapper.SetSink(&Sink);
	Wrapper.SetConsumeRealInput(true);

	// The inner handler would return false, so a true here can only come from the consumption path.
	Inner->bReturnValue = false;

	TestFalse(TEXT("Not injecting before the scope"), FInputReplayInjectionScope::IsInjecting());
	TestTrue(TEXT("Consumed key-down reports handled"), Wrapper.OnKeyDown(65, 97u, false));
	TestEqual(TEXT("Consumed key-down not recorded"), Sink.Events.Num(), 0);
	TestEqual(TEXT("Consumed key-down not forwarded"), Inner->Calls.Num(), 0);

	{
		FInputReplayInjectionScope InjectionScope;
		TestTrue(TEXT("Injecting inside the scope"), FInputReplayInjectionScope::IsInjecting());

		TestFalse(TEXT("Injected key-down returns the inner value"), Wrapper.OnKeyDown(66, 98u, true));
		TestEqual(TEXT("Injected key-down recorded"), Sink.Events.Num(), 1);
		TestEqual(TEXT("Injected key-down forwarded"), Inner->Calls.Num(), 1);
		if (Sink.Events.Num() == 1)
		{
			const FInputEventKeyDown* Payload = Sink.Events.Last().Event.Payload.TryGet<FInputEventKeyDown>();
			if (TestNotNull(TEXT("Injected key-down payload type"), Payload))
			{
				TestEqual(TEXT("Injected key-down KeyCode"), Payload->KeyCode, 66);
			}
		}
	}

	TestFalse(TEXT("Not injecting after the scope"), FInputReplayInjectionScope::IsInjecting());
	TestTrue(TEXT("Post-scope key-down consumed again"), Wrapper.OnKeyDown(67, 99u, false));
	TestEqual(TEXT("Post-scope key-down not recorded"), Sink.Events.Num(), 1);
	TestEqual(TEXT("Post-scope key-down not forwarded"), Inner->Calls.Num(), 1);

	return true;
}

// Exercises the loader-side contract of the file format without touching the live application:
// a recording written through the serializer reads back with the header intact, events in order,
// and malformed lines skipped rather than aborting the parse (the writer flushes line-by-line
// precisely so a crash-truncated tail degrades to skipped lines). Full playback dispatch is
// deliberately out of scope for a headless unit test.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInputReplayFileParseTest,
	"PlayerInputDebugger.InputReplay.FileParseSkipsMalformedLines",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)

bool FInputReplayFileParseTest::RunTest(const FString& /*Parameters*/)
{
	FInputReplayFileHeader Header;
	Header.BuildVersion = TEXT("++Fortnite+Main-CL-12345678");
	Header.Platform = TEXT("WindowsEditor");
	Header.RecordedAtUtc = TEXT("2026-08-04T00:00:00.000Z");
	Header.bInputThreadWasRunning = false;
	Header.PrimaryDisplaySize = FIntPoint(2560, 1440);

	FInputReplayEvent KeyEvent = MakeEvent(0.2500001111, EInputEventChannel::Platform);
	{
		FInputEventKeyDown Payload;
		Payload.KeyCode = 32;
		Payload.CharacterCode = 32u;
		KeyEvent.Payload.Set<FInputEventKeyDown>(Payload);
	}

	FInputReplayEvent ButtonEvent = MakeEvent(0.5000002222, EInputEventChannel::Game);
	{
		FInputEventControllerButton Payload;
		Payload.KeyName = FName("Gamepad_FaceButton_Left");
		Payload.PlatformUser = MakeUser(0);
		Payload.InputDevice = MakeDevice(0);
		Payload.bPressed = true;
		ButtonEvent.Payload.Set<FInputEventControllerButton>(Payload);
	}

	FInputReplayEvent WheelEvent = MakeEvent(0.7500003333, EInputEventChannel::Platform);
	{
		FInputEventMouseWheel Payload;
		Payload.Delta = 1.25f;
		Payload.CursorPos = FVector2D(50.5, 60.25);
		WheelEvent.Payload.Set<FInputEventMouseWheel>(Payload);
	}

	TArray<FString> Lines;
	Lines.Add(UE::InputReplay::HeaderToJsonLine(Header));
	Lines.Add(UE::InputReplay::EventToJsonLine(KeyEvent));
	// A crash-truncated line in the middle of the file: readers must skip it and keep going.
	Lines.Add(TEXT("{\"E\":\"KeyDown\",\"KeyCode\":"));
	Lines.Add(UE::InputReplay::EventToJsonLine(ButtonEvent));
	Lines.Add(UE::InputReplay::EventToJsonLine(WheelEvent));

	// Use the automation transient dir (writable on cooked clients and standalone
	// programs) rather than UserTempDir, which is not writable on every target this
	// ClientContext|ProgramContext test is scheduled on. Matches the echo test.
	const FString FilePath = FPaths::CreateTempFilename(*FPaths::AutomationTransientDir(), TEXT("InputReplayTest"), TEXT(".jsonl"));
	if (!TestTrue(TEXT("Temp recording written"), FFileHelper::SaveStringArrayToFile(Lines, *FilePath)))
	{
		return true;
	}

	TArray<FString> ReadLines;
	if (TestTrue(TEXT("Temp recording read back"), FFileHelper::LoadFileToStringArray(ReadLines, *FilePath)) &&
		TestEqual(TEXT("All lines survive the file round-trip"), ReadLines.Num(), Lines.Num()))
	{
		FInputReplayFileHeader ParsedHeader;
		if (TestTrue(TEXT("First line parses as the header"), UE::InputReplay::TryParseHeaderLine(ReadLines[0], ParsedHeader)))
		{
			TestEqual(TEXT("Header: Version"), ParsedHeader.Version, Header.Version);
			TestEqual(TEXT("Header: BuildVersion"), ParsedHeader.BuildVersion, Header.BuildVersion);
			TestEqual(TEXT("Header: Platform"), ParsedHeader.Platform, Header.Platform);
			TestTrue(TEXT("Header: PrimaryDisplaySize"), ParsedHeader.PrimaryDisplaySize == Header.PrimaryDisplaySize);
		}

		TArray<FInputReplayEvent> ParsedEvents;
		int32 SkippedLines = 0;
		for (int32 LineIndex = 1; LineIndex < ReadLines.Num(); ++LineIndex)
		{
			FInputReplayEvent Event;
			if (UE::InputReplay::TryParseEventLine(ReadLines[LineIndex], Event))
			{
				ParsedEvents.Add(MoveTemp(Event));
			}
			else
			{
				++SkippedLines;
			}
		}

		TestEqual(TEXT("Exactly the malformed line is skipped"), SkippedLines, 1);
		if (TestEqual(TEXT("All well-formed events parse"), ParsedEvents.Num(), 3))
		{
			TestNotNull(TEXT("Event 0 is the key-down"), ParsedEvents[0].Payload.TryGet<FInputEventKeyDown>());
			TestNotNull(TEXT("Event 1 is the controller button"), ParsedEvents[1].Payload.TryGet<FInputEventControllerButton>());
			TestNotNull(TEXT("Event 2 is the mouse wheel"), ParsedEvents[2].Payload.TryGet<FInputEventMouseWheel>());
			TestEqual(TEXT("Event 0 keeps its timestamp"), ParsedEvents[0].TimeSeconds, KeyEvent.TimeSeconds, SerializationTolerance);
			TestEqual(TEXT("Event 1 keeps its timestamp"), ParsedEvents[1].TimeSeconds, ButtonEvent.TimeSeconds, SerializationTolerance);
			TestEqual(TEXT("Event 2 keeps its timestamp"), ParsedEvents[2].TimeSeconds, WheelEvent.TimeSeconds, SerializationTolerance);
			TestTrue(TEXT("Timestamps stay in recorded order"),
				ParsedEvents[0].TimeSeconds < ParsedEvents[1].TimeSeconds && ParsedEvents[1].TimeSeconds < ParsedEvents[2].TimeSeconds);
		}
	}

	IFileManager::Get().Delete(*FilePath);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
