// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "InputReplaySerialization.h"

#include "Dom/JsonObject.h"
#include "GenericPlatform/GenericApplicationMessageHandler.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/CoreMiscDefines.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace UE::InputReplay
{

namespace Private
{
	using FCondensedWriter = TJsonWriter<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>;
	using FCondensedWriterFactory = TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>;

	FString ObjectToLine(const TSharedRef<FJsonObject>& Object)
	{
		FString Result;
		TSharedRef<FCondensedWriter> Writer = FCondensedWriterFactory::Create(&Result);
		FJsonSerializer::Serialize(Object, Writer);
		return Result;
	}

	bool LineToObject(const FString& Line, TSharedPtr<FJsonObject>& OutObject)
	{
		const TSharedRef<TJsonReader<TCHAR>> Reader = TJsonReaderFactory<TCHAR>::Create(Line);
		return FJsonSerializer::Deserialize(Reader, OutObject) && OutObject.IsValid();
	}

	void WriteUserAndDevice(FJsonObject& Object, FPlatformUserId User, FInputDeviceId Device)
	{
		Object.SetNumberField(TEXT("User"), User.GetInternalId());
		Object.SetNumberField(TEXT("Dev"), Device.GetId());
	}

	void ReadUserAndDevice(const FJsonObject& Object, FPlatformUserId& OutUser, FInputDeviceId& OutDevice)
	{
		int32 UserId = INDEX_NONE;
		int32 DeviceId = INDEX_NONE;
		Object.TryGetNumberField(TEXT("User"), UserId);
		Object.TryGetNumberField(TEXT("Dev"), DeviceId);
		OutUser = FPlatformUserId::CreateFromInternalId(UserId);
		OutDevice = FInputDeviceId::CreateFromInternalId(DeviceId);
	}

	void WriteOptionalCursorPos(FJsonObject& Object, const TCHAR* FieldX, const TCHAR* FieldY, const TOptional<FVector2D>& Pos)
	{
		if (Pos.IsSet())
		{
			Object.SetNumberField(FieldX, Pos.GetValue().X);
			Object.SetNumberField(FieldY, Pos.GetValue().Y);
		}
	}

	TOptional<FVector2D> ReadOptionalCursorPos(const FJsonObject& Object, const TCHAR* FieldX, const TCHAR* FieldY)
	{
		double X = 0.0;
		double Y = 0.0;
		if (Object.TryGetNumberField(FieldX, X) && Object.TryGetNumberField(FieldY, Y))
		{
			return FVector2D(X, Y);
		}
		return TOptional<FVector2D>();
	}

	void WriteVector(FJsonObject& Object, const TCHAR* Prefix, const FVector& Value)
	{
		Object.SetNumberField(FString(Prefix) + TEXT("X"), Value.X);
		Object.SetNumberField(FString(Prefix) + TEXT("Y"), Value.Y);
		Object.SetNumberField(FString(Prefix) + TEXT("Z"), Value.Z);
	}

	FVector ReadVector(const FJsonObject& Object, const TCHAR* Prefix)
	{
		FVector Result = FVector::ZeroVector;
		Object.TryGetNumberField(FString(Prefix) + TEXT("X"), Result.X);
		Object.TryGetNumberField(FString(Prefix) + TEXT("Y"), Result.Y);
		Object.TryGetNumberField(FString(Prefix) + TEXT("Z"), Result.Z);
		return Result;
	}
} // namespace Private

FString HeaderToJsonLine(const FInputReplayFileHeader& Header)
{
	TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
	Object->SetNumberField(TEXT("Header"), Header.Version);
	Object->SetStringField(TEXT("Build"), Header.BuildVersion);
	Object->SetStringField(TEXT("Platform"), Header.Platform);
	Object->SetStringField(TEXT("RecordedAtUtc"), Header.RecordedAtUtc);
	Object->SetBoolField(TEXT("InputThread"), Header.bInputThreadWasRunning);
	Object->SetNumberField(TEXT("DisplayW"), Header.PrimaryDisplaySize.X);
	Object->SetNumberField(TEXT("DisplayH"), Header.PrimaryDisplaySize.Y);
	return Private::ObjectToLine(Object);
}

bool TryParseHeaderLine(const FString& Line, FInputReplayFileHeader& OutHeader)
{
	TSharedPtr<FJsonObject> Object;
	if (!Private::LineToObject(Line, Object))
	{
		return false;
	}

	int32 Version = 0;
	if (!Object->TryGetNumberField(TEXT("Header"), Version) || Version <= 0 || Version > FInputReplayFileHeader::CurrentVersion)
	{
		return false;
	}

	OutHeader.Version = Version;
	Object->TryGetStringField(TEXT("Build"), OutHeader.BuildVersion);
	Object->TryGetStringField(TEXT("Platform"), OutHeader.Platform);
	Object->TryGetStringField(TEXT("RecordedAtUtc"), OutHeader.RecordedAtUtc);
	Object->TryGetBoolField(TEXT("InputThread"), OutHeader.bInputThreadWasRunning);
	Object->TryGetNumberField(TEXT("DisplayW"), OutHeader.PrimaryDisplaySize.X);
	Object->TryGetNumberField(TEXT("DisplayH"), OutHeader.PrimaryDisplaySize.Y);
	return true;
}

FString EventToJsonLine(const FInputReplayEvent& Event)
{
	TSharedRef<FJsonObject> Object = MakeShared<FJsonObject>();
	Object->SetNumberField(TEXT("T"), Event.TimeSeconds);
	Object->SetStringField(TEXT("Ch"), Event.Channel == EInputEventChannel::Game ? TEXT("G") : TEXT("P"));

	if (Event.bHadWindow)
	{
		Object->SetBoolField(TEXT("Win"), true);
	}
	Private::WriteOptionalCursorPos(*Object, TEXT("CX"), TEXT("CY"), Event.CursorSnapshot);

	if (const FInputEventKeyChar* KeyChar = Event.Payload.TryGet<FInputEventKeyChar>())
	{
		Object->SetStringField(TEXT("E"), TEXT("KeyChar"));
		Object->SetNumberField(TEXT("Char"), static_cast<int32>(KeyChar->Character));
		Object->SetBoolField(TEXT("Repeat"), KeyChar->bRepeat);
	}
	else if (const FInputEventKeyDown* KeyDown = Event.Payload.TryGet<FInputEventKeyDown>())
	{
		Object->SetStringField(TEXT("E"), TEXT("KeyDown"));
		Object->SetNumberField(TEXT("KeyCode"), KeyDown->KeyCode);
		Object->SetNumberField(TEXT("CharCode"), static_cast<int32>(KeyDown->CharacterCode));
		Object->SetBoolField(TEXT("Repeat"), KeyDown->bRepeat);
	}
	else if (const FInputEventKeyUp* KeyUp = Event.Payload.TryGet<FInputEventKeyUp>())
	{
		Object->SetStringField(TEXT("E"), TEXT("KeyUp"));
		Object->SetNumberField(TEXT("KeyCode"), KeyUp->KeyCode);
		Object->SetNumberField(TEXT("CharCode"), static_cast<int32>(KeyUp->CharacterCode));
		Object->SetBoolField(TEXT("Repeat"), KeyUp->bRepeat);
	}
	else if (const FInputEventMouseDown* MouseDown = Event.Payload.TryGet<FInputEventMouseDown>())
	{
		Object->SetStringField(TEXT("E"), TEXT("MouseDown"));
		Object->SetNumberField(TEXT("Button"), static_cast<int32>(MouseDown->Button));
		Private::WriteOptionalCursorPos(*Object, TEXT("PX"), TEXT("PY"), MouseDown->CursorPos);
	}
	else if (const FInputEventMouseUp* MouseUp = Event.Payload.TryGet<FInputEventMouseUp>())
	{
		Object->SetStringField(TEXT("E"), TEXT("MouseUp"));
		Object->SetNumberField(TEXT("Button"), static_cast<int32>(MouseUp->Button));
		Private::WriteOptionalCursorPos(*Object, TEXT("PX"), TEXT("PY"), MouseUp->CursorPos);
	}
	else if (const FInputEventMouseDoubleClick* DoubleClick = Event.Payload.TryGet<FInputEventMouseDoubleClick>())
	{
		Object->SetStringField(TEXT("E"), TEXT("MouseDoubleClick"));
		Object->SetNumberField(TEXT("Button"), static_cast<int32>(DoubleClick->Button));
		Private::WriteOptionalCursorPos(*Object, TEXT("PX"), TEXT("PY"), DoubleClick->CursorPos);
	}
	else if (const FInputEventMouseWheel* Wheel = Event.Payload.TryGet<FInputEventMouseWheel>())
	{
		Object->SetStringField(TEXT("E"), TEXT("MouseWheel"));
		Object->SetNumberField(TEXT("Delta"), Wheel->Delta);
		Private::WriteOptionalCursorPos(*Object, TEXT("PX"), TEXT("PY"), Wheel->CursorPos);
	}
	else if (Event.Payload.TryGet<FInputEventMouseMove>())
	{
		Object->SetStringField(TEXT("E"), TEXT("MouseMove"));
	}
	else if (const FInputEventRawMouseMove* RawMove = Event.Payload.TryGet<FInputEventRawMouseMove>())
	{
		Object->SetStringField(TEXT("E"), TEXT("RawMouseMove"));
		Object->SetNumberField(TEXT("DX"), RawMove->X);
		Object->SetNumberField(TEXT("DY"), RawMove->Y);
	}
	else if (Event.Payload.TryGet<FInputEventCursorSet>())
	{
		Object->SetStringField(TEXT("E"), TEXT("CursorSet"));
	}
	else if (const FInputEventControllerAnalog* Analog = Event.Payload.TryGet<FInputEventControllerAnalog>())
	{
		Object->SetStringField(TEXT("E"), TEXT("ControllerAnalog"));
		Object->SetStringField(TEXT("Key"), Analog->KeyName.ToString());
		Object->SetNumberField(TEXT("Value"), Analog->AnalogValue);
		Private::WriteUserAndDevice(*Object, Analog->PlatformUser, Analog->InputDevice);
	}
	else if (const FInputEventControllerButton* Button = Event.Payload.TryGet<FInputEventControllerButton>())
	{
		Object->SetStringField(TEXT("E"), TEXT("ControllerButton"));
		Object->SetStringField(TEXT("Key"), Button->KeyName.ToString());
		Object->SetBoolField(TEXT("Pressed"), Button->bPressed);
		Object->SetBoolField(TEXT("Repeat"), Button->bRepeat);
		Private::WriteUserAndDevice(*Object, Button->PlatformUser, Button->InputDevice);
	}
	else if (Event.Payload.TryGet<FInputEventBeginGesture>())
	{
		Object->SetStringField(TEXT("E"), TEXT("BeginGesture"));
	}
	else if (Event.Payload.TryGet<FInputEventEndGesture>())
	{
		Object->SetStringField(TEXT("E"), TEXT("EndGesture"));
	}
	else if (const FInputEventTouchGesture* TouchGesture = Event.Payload.TryGet<FInputEventTouchGesture>())
	{
		Object->SetStringField(TEXT("E"), TEXT("TouchGesture"));
		Object->SetNumberField(TEXT("Gesture"), static_cast<int32>(TouchGesture->GestureType));
		Object->SetNumberField(TEXT("DX"), TouchGesture->Delta.X);
		Object->SetNumberField(TEXT("DY"), TouchGesture->Delta.Y);
		Object->SetNumberField(TEXT("WheelDelta"), TouchGesture->WheelDelta);
		Object->SetBoolField(TEXT("Inverted"), TouchGesture->bIsDirectionInvertedFromDevice);
	}
	else if (const FInputEventNativeGesture* NativeGesture = Event.Payload.TryGet<FInputEventNativeGesture>())
	{
		Object->SetStringField(TEXT("E"), TEXT("NativeGesture"));
		Object->SetNumberField(TEXT("Phase"), static_cast<int32>(NativeGesture->Phase));
		Object->SetNumberField(TEXT("Gesture"), static_cast<int32>(NativeGesture->GestureType));
		Object->SetNumberField(TEXT("DX"), NativeGesture->Delta.X);
		Object->SetNumberField(TEXT("DY"), NativeGesture->Delta.Y);
		Object->SetNumberField(TEXT("Value"), NativeGesture->Value);
		Object->SetBoolField(TEXT("Inverted"), NativeGesture->bIsDirectionInvertedFromDevice);
		Private::WriteUserAndDevice(*Object, NativeGesture->PlatformUser, NativeGesture->InputDevice);
	}
	else if (const FInputEventTouch* Touch = Event.Payload.TryGet<FInputEventTouch>())
	{
		Object->SetStringField(TEXT("E"), TEXT("Touch"));
		Object->SetNumberField(TEXT("Phase"), static_cast<int32>(Touch->Phase));
		Object->SetNumberField(TEXT("PX"), Touch->Location.X);
		Object->SetNumberField(TEXT("PY"), Touch->Location.Y);
		Object->SetNumberField(TEXT("Force"), Touch->Force);
		Object->SetNumberField(TEXT("Index"), Touch->TouchIndex);
		Private::WriteUserAndDevice(*Object, Touch->PlatformUser, Touch->InputDevice);
	}
	else if (const FInputEventMotion* Motion = Event.Payload.TryGet<FInputEventMotion>())
	{
		Object->SetStringField(TEXT("E"), TEXT("Motion"));
		Private::WriteVector(*Object, TEXT("Tilt"), Motion->Tilt);
		Private::WriteVector(*Object, TEXT("Rot"), Motion->RotationRate);
		Private::WriteVector(*Object, TEXT("Grav"), Motion->Gravity);
		Private::WriteVector(*Object, TEXT("Accel"), Motion->Acceleration);
		Private::WriteUserAndDevice(*Object, Motion->PlatformUser, Motion->InputDevice);
	}
	else if (const FInputEventDeviceMappingChange* MappingChange = Event.Payload.TryGet<FInputEventDeviceMappingChange>())
	{
		Object->SetStringField(TEXT("E"), TEXT("DeviceMapping"));
		Private::WriteUserAndDevice(*Object, MappingChange->NewPlatformUser, MappingChange->InputDevice);
		Object->SetNumberField(TEXT("OldUser"), MappingChange->OldPlatformUser.GetInternalId());
		Object->SetNumberField(TEXT("State"), static_cast<int32>(MappingChange->ConnectionState));
		// uint64 does not survive a JSON double; keep it exact as a string.
		Object->SetStringField(TEXT("Seq"), LexToString(MappingChange->ConsumerSequence));
	}
	else if (const FInputEventFlush* Flush = Event.Payload.TryGet<FInputEventFlush>())
	{
		Object->SetStringField(TEXT("E"), TEXT("Flush"));
		Object->SetNumberField(TEXT("Reason"), static_cast<int32>(Flush->Reason));
	}
	else
	{
		// Every payload alternative must be handled above; a miss means a new
		// event type was added to FInputEventPayload without a serializer.
		ensureMsgf(false, TEXT("InputReplay: unhandled payload type index %d"), static_cast<int32>(Event.Payload.GetIndex()));
		Object->SetStringField(TEXT("E"), TEXT("Unknown"));
	}

	return Private::ObjectToLine(Object);
}

bool TryParseEventLine(const FString& Line, FInputReplayEvent& OutEvent)
{
	TSharedPtr<FJsonObject> Object;
	if (!Private::LineToObject(Line, Object))
	{
		return false;
	}

	FString EventType;
	if (!Object->TryGetStringField(TEXT("E"), EventType))
	{
		return false;
	}

	OutEvent = FInputReplayEvent();
	Object->TryGetNumberField(TEXT("T"), OutEvent.TimeSeconds);
	// An overflowing literal such as 1e999 parses as +inf and would stall playback forever.
	if (!FMath::IsFinite(OutEvent.TimeSeconds) || OutEvent.TimeSeconds < 0.0)
	{
		return false;
	}

	FString Channel;
	Object->TryGetStringField(TEXT("Ch"), Channel);
	OutEvent.Channel = (Channel == TEXT("G")) ? EInputEventChannel::Game : EInputEventChannel::Platform;

	Object->TryGetBoolField(TEXT("Win"), OutEvent.bHadWindow);
	OutEvent.CursorSnapshot = Private::ReadOptionalCursorPos(*Object, TEXT("CX"), TEXT("CY"));

	auto ReadInt = [&Object](const TCHAR* Field, int32 Default = 0) -> int32
	{
		int32 Value = Default;
		Object->TryGetNumberField(Field, Value);
		return Value;
	};
	auto ReadFloat = [&Object](const TCHAR* Field) -> float
	{
		double Value = 0.0;
		Object->TryGetNumberField(Field, Value);
		return static_cast<float>(Value);
	};
	auto ReadDouble = [&Object](const TCHAR* Field) -> double
	{
		double Value = 0.0;
		Object->TryGetNumberField(Field, Value);
		return Value;
	};
	auto ReadBool = [&Object](const TCHAR* Field) -> bool
	{
		bool bValue = false;
		Object->TryGetBoolField(Field, bValue);
		return bValue;
	};
	auto ReadName = [&Object](const TCHAR* Field) -> FName
	{
		FString Value;
		Object->TryGetStringField(Field, Value);
		return FName(*Value);
	};

	if (EventType == TEXT("KeyChar"))
	{
		FInputEventKeyChar Payload;
		Payload.Character = static_cast<TCHAR>(ReadInt(TEXT("Char")));
		Payload.bRepeat = ReadBool(TEXT("Repeat"));
		OutEvent.Payload.Set<FInputEventKeyChar>(Payload);
	}
	else if (EventType == TEXT("KeyDown"))
	{
		FInputEventKeyDown Payload;
		Payload.KeyCode = ReadInt(TEXT("KeyCode"));
		Payload.CharacterCode = static_cast<uint32>(ReadInt(TEXT("CharCode")));
		Payload.bRepeat = ReadBool(TEXT("Repeat"));
		OutEvent.Payload.Set<FInputEventKeyDown>(Payload);
	}
	else if (EventType == TEXT("KeyUp"))
	{
		FInputEventKeyUp Payload;
		Payload.KeyCode = ReadInt(TEXT("KeyCode"));
		Payload.CharacterCode = static_cast<uint32>(ReadInt(TEXT("CharCode")));
		Payload.bRepeat = ReadBool(TEXT("Repeat"));
		OutEvent.Payload.Set<FInputEventKeyUp>(Payload);
	}
	else if (EventType == TEXT("MouseDown"))
	{
		// Recording content is not necessarily trusted (the message endpoint feeds
		// an uploaded blob straight through this parser), so range-check every enum
		// before the cast and fail the line rather than hand Slate a wild value.
		const int32 ButtonValue = ReadInt(TEXT("Button"), EMouseButtons::Invalid);
		if (ButtonValue < 0 || ButtonValue > EMouseButtons::Invalid)
		{
			return false;
		}
		FInputEventMouseDown Payload;
		Payload.Button = static_cast<EMouseButtons::Type>(ButtonValue);
		Payload.CursorPos = Private::ReadOptionalCursorPos(*Object, TEXT("PX"), TEXT("PY"));
		OutEvent.Payload.Set<FInputEventMouseDown>(Payload);
	}
	else if (EventType == TEXT("MouseUp"))
	{
		const int32 ButtonValue = ReadInt(TEXT("Button"), EMouseButtons::Invalid);
		if (ButtonValue < 0 || ButtonValue > EMouseButtons::Invalid)
		{
			return false;
		}
		FInputEventMouseUp Payload;
		Payload.Button = static_cast<EMouseButtons::Type>(ButtonValue);
		Payload.CursorPos = Private::ReadOptionalCursorPos(*Object, TEXT("PX"), TEXT("PY"));
		OutEvent.Payload.Set<FInputEventMouseUp>(Payload);
	}
	else if (EventType == TEXT("MouseDoubleClick"))
	{
		const int32 ButtonValue = ReadInt(TEXT("Button"), EMouseButtons::Invalid);
		if (ButtonValue < 0 || ButtonValue > EMouseButtons::Invalid)
		{
			return false;
		}
		FInputEventMouseDoubleClick Payload;
		Payload.Button = static_cast<EMouseButtons::Type>(ButtonValue);
		Payload.CursorPos = Private::ReadOptionalCursorPos(*Object, TEXT("PX"), TEXT("PY"));
		OutEvent.Payload.Set<FInputEventMouseDoubleClick>(Payload);
	}
	else if (EventType == TEXT("MouseWheel"))
	{
		FInputEventMouseWheel Payload;
		Payload.Delta = ReadFloat(TEXT("Delta"));
		Payload.CursorPos = Private::ReadOptionalCursorPos(*Object, TEXT("PX"), TEXT("PY"));
		OutEvent.Payload.Set<FInputEventMouseWheel>(Payload);
	}
	else if (EventType == TEXT("MouseMove"))
	{
		OutEvent.Payload.Set<FInputEventMouseMove>(FInputEventMouseMove());
	}
	else if (EventType == TEXT("RawMouseMove"))
	{
		FInputEventRawMouseMove Payload;
		Payload.X = ReadInt(TEXT("DX"));
		Payload.Y = ReadInt(TEXT("DY"));
		OutEvent.Payload.Set<FInputEventRawMouseMove>(Payload);
	}
	else if (EventType == TEXT("CursorSet"))
	{
		OutEvent.Payload.Set<FInputEventCursorSet>(FInputEventCursorSet());
	}
	else if (EventType == TEXT("ControllerAnalog"))
	{
		FInputEventControllerAnalog Payload;
		Payload.KeyName = ReadName(TEXT("Key"));
		Payload.AnalogValue = ReadFloat(TEXT("Value"));
		Private::ReadUserAndDevice(*Object, Payload.PlatformUser, Payload.InputDevice);
		OutEvent.Payload.Set<FInputEventControllerAnalog>(Payload);
	}
	else if (EventType == TEXT("ControllerButton"))
	{
		FInputEventControllerButton Payload;
		Payload.KeyName = ReadName(TEXT("Key"));
		Payload.bPressed = ReadBool(TEXT("Pressed"));
		Payload.bRepeat = ReadBool(TEXT("Repeat"));
		Private::ReadUserAndDevice(*Object, Payload.PlatformUser, Payload.InputDevice);
		OutEvent.Payload.Set<FInputEventControllerButton>(Payload);
	}
	else if (EventType == TEXT("BeginGesture"))
	{
		OutEvent.Payload.Set<FInputEventBeginGesture>(FInputEventBeginGesture());
	}
	else if (EventType == TEXT("EndGesture"))
	{
		OutEvent.Payload.Set<FInputEventEndGesture>(FInputEventEndGesture());
	}
	else if (EventType == TEXT("TouchGesture"))
	{
		const int32 GestureValue = ReadInt(TEXT("Gesture"));
		if (GestureValue < 0 || GestureValue >= static_cast<int32>(EGestureEvent::Count))
		{
			return false;
		}
		FInputEventTouchGesture Payload;
		Payload.GestureType = static_cast<EGestureEvent>(GestureValue);
		Payload.Delta.X = ReadDouble(TEXT("DX"));
		Payload.Delta.Y = ReadDouble(TEXT("DY"));
		Payload.WheelDelta = ReadFloat(TEXT("WheelDelta"));
		Payload.bIsDirectionInvertedFromDevice = ReadBool(TEXT("Inverted"));
		OutEvent.Payload.Set<FInputEventTouchGesture>(Payload);
	}
	else if (EventType == TEXT("NativeGesture"))
	{
		const int32 PhaseValue = ReadInt(TEXT("Phase"));
		const int32 GestureValue = ReadInt(TEXT("Gesture"));
		if (PhaseValue < 0 || PhaseValue > static_cast<int32>(ENativeGesturePhase::End)
			|| GestureValue < 0 || GestureValue >= static_cast<int32>(EGestureEvent::Count))
		{
			return false;
		}
		FInputEventNativeGesture Payload;
		Payload.Phase = static_cast<ENativeGesturePhase>(PhaseValue);
		Payload.GestureType = static_cast<EGestureEvent>(GestureValue);
		Payload.Delta.X = ReadDouble(TEXT("DX"));
		Payload.Delta.Y = ReadDouble(TEXT("DY"));
		Payload.Value = ReadFloat(TEXT("Value"));
		Payload.bIsDirectionInvertedFromDevice = ReadBool(TEXT("Inverted"));
		Private::ReadUserAndDevice(*Object, Payload.PlatformUser, Payload.InputDevice);
		OutEvent.Payload.Set<FInputEventNativeGesture>(Payload);
	}
	else if (EventType == TEXT("Touch"))
	{
		const int32 PhaseValue = ReadInt(TEXT("Phase"));
		if (PhaseValue < 0 || PhaseValue > static_cast<int32>(ETouchEventPhase::FirstMove))
		{
			return false;
		}
		FInputEventTouch Payload;
		Payload.Phase = static_cast<ETouchEventPhase>(PhaseValue);
		Payload.Location.X = ReadDouble(TEXT("PX"));
		Payload.Location.Y = ReadDouble(TEXT("PY"));
		Payload.Force = ReadFloat(TEXT("Force"));
		Payload.TouchIndex = ReadInt(TEXT("Index"));
		Private::ReadUserAndDevice(*Object, Payload.PlatformUser, Payload.InputDevice);
		OutEvent.Payload.Set<FInputEventTouch>(Payload);
	}
	else if (EventType == TEXT("Motion"))
	{
		FInputEventMotion Payload;
		Payload.Tilt = Private::ReadVector(*Object, TEXT("Tilt"));
		Payload.RotationRate = Private::ReadVector(*Object, TEXT("Rot"));
		Payload.Gravity = Private::ReadVector(*Object, TEXT("Grav"));
		Payload.Acceleration = Private::ReadVector(*Object, TEXT("Accel"));
		Private::ReadUserAndDevice(*Object, Payload.PlatformUser, Payload.InputDevice);
		OutEvent.Payload.Set<FInputEventMotion>(Payload);
	}
	else if (EventType == TEXT("DeviceMapping"))
	{
		FInputEventDeviceMappingChange Payload;
		Private::ReadUserAndDevice(*Object, Payload.NewPlatformUser, Payload.InputDevice);
		int32 OldUserId = INDEX_NONE;
		Object->TryGetNumberField(TEXT("OldUser"), OldUserId);
		Payload.OldPlatformUser = FPlatformUserId::CreateFromInternalId(OldUserId);
		int32 State = static_cast<int32>(EInputDeviceConnectionState::Unknown);
		Object->TryGetNumberField(TEXT("State"), State);
		if (State < 0 || State > static_cast<int32>(EInputDeviceConnectionState::Connected))
		{
			return false;
		}
		Payload.ConnectionState = static_cast<EInputDeviceConnectionState>(State);
		FString Sequence;
		if (Object->TryGetStringField(TEXT("Seq"), Sequence))
		{
			LexFromString(Payload.ConsumerSequence, *Sequence);
		}
		OutEvent.Payload.Set<FInputEventDeviceMappingChange>(Payload);
	}
	else if (EventType == TEXT("Flush"))
	{
		FInputEventFlush Payload;
		int32 Reason = static_cast<int32>(EInputFlushReason::Requested);
		Object->TryGetNumberField(TEXT("Reason"), Reason);
		if (Reason < 0 || Reason > static_cast<int32>(EInputFlushReason::Requested))
		{
			return false;
		}
		Payload.Reason = static_cast<EInputFlushReason>(Reason);
		OutEvent.Payload.Set<FInputEventFlush>(Payload);
	}
	else
	{
		return false;
	}

	return true;
}

} // namespace UE::InputReplay
