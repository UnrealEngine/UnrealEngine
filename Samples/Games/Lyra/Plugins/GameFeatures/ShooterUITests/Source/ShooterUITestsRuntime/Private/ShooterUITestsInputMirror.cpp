// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ShooterUITestsInputMirror.h"
#include "Engine/LocalPlayer.h"
#include "Framework/Application/IInputProcessor.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/PlatformTime.h"
#include "Input/Events.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(ShooterUITestsInputMirror)

/** Observes gamepad events ahead of every other consumer and forwards them to the mirror subsystem. Returns false from every handler. */
class FShooterUITestsInputMirrorProcessor : public IInputProcessor
{
public:

	explicit FShooterUITestsInputMirrorProcessor(UShooterUITestsInputMirrorSubsystem* InSubsystem)
		: Subsystem(InSubsystem)
	{
	}

	virtual void Tick(const float DeltaTime, FSlateApplication& SlateApp, TSharedRef<ICursor> Cursor) override
	{
	}

	virtual bool HandleKeyDownEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent) override
	{
		Record(InKeyEvent, InKeyEvent.GetKey(), 1.0f);
		return false;
	}

	virtual bool HandleKeyUpEvent(FSlateApplication& SlateApp, const FKeyEvent& InKeyEvent) override
	{
		Record(InKeyEvent, InKeyEvent.GetKey(), 0.0f);
		return false;
	}

	virtual bool HandleAnalogInputEvent(FSlateApplication& SlateApp, const FAnalogInputEvent& InAnalogInputEvent) override
	{
		Record(InAnalogInputEvent, InAnalogInputEvent.GetKey(), InAnalogInputEvent.GetAnalogValue());
		return false;
	}

	virtual const TCHAR* GetDebugName() const override
	{
		return TEXT("ShooterUITestsInputMirror");
	}

private:

	void Record(const FInputEvent& InEvent, const FKey& Key, float Value)
	{
		if (!Key.IsGamepadKey())
		{
			return;
		}

		if (UShooterUITestsInputMirrorSubsystem* PinnedSubsystem = Subsystem.Get())
		{
			PinnedSubsystem->RecordKeyValue(InEvent.GetInputDeviceId(), Key, Value, InEvent.GetEventTimestamp());
		}
	}

	TWeakObjectPtr<UShooterUITestsInputMirrorSubsystem> Subsystem;
};

void UShooterUITestsInputMirrorSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	if (FSlateApplication::IsInitialized())
	{
		InputProcessor = MakeShared<FShooterUITestsInputMirrorProcessor>(this);
		FSlateApplication::Get().RegisterInputPreProcessor(InputProcessor, EInputPreProcessorType::PreEngine);
	}
}

void UShooterUITestsInputMirrorSubsystem::Deinitialize()
{
	if (InputProcessor.IsValid() && FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().UnregisterInputPreProcessor(InputProcessor);
	}
	InputProcessor.Reset();
	DeviceKeyStates.Reset();

	Super::Deinitialize();
}

void UShooterUITestsInputMirrorSubsystem::RecordKeyValue(FInputDeviceId DeviceId, const FKey& Key, float Value, uint64 EventTimestamp)
{
	FShooterUITestsMirroredKeyState& KeyState = DeviceKeyStates.FindOrAdd(DeviceId).FindOrAdd(Key);
	LastActiveDeviceId = DeviceId;

	// Key repeats and unchanged axis samples would otherwise flood the delegate and hide the last real change.
	if (KeyState.Value == Value && KeyState.EventTimestamp != 0)
	{
		return;
	}

	KeyState.Value = Value;
	KeyState.EventTimestamp = EventTimestamp;

	if (DeviceId != GetMirroredDeviceId())
	{
		return;
	}

	LastChangedKey = Key;
	LastChangedTimestamp = EventTimestamp;
	OnKeyChanged.Broadcast(Key, Value);
}

float UShooterUITestsInputMirrorSubsystem::GetKeyValue(FKey Key) const
{
	const FShooterUITestsMirroredKeyState* KeyState = FindKeyState(Key);
	return KeyState ? KeyState->Value : 0.0f;
}

bool UShooterUITestsInputMirrorSubsystem::IsKeyDown(FKey Key) const
{
	return GetKeyValue(Key) > 0.5f;
}

FVector2D UShooterUITestsInputMirrorSubsystem::GetStick(bool bLeftStick) const
{
	if (bLeftStick)
	{
		return FVector2D(GetKeyValue(EKeys::Gamepad_LeftX), GetKeyValue(EKeys::Gamepad_LeftY));
	}
	return FVector2D(GetKeyValue(EKeys::Gamepad_RightX), GetKeyValue(EKeys::Gamepad_RightY));
}

float UShooterUITestsInputMirrorSubsystem::GetTrigger(bool bLeftTrigger) const
{
	return GetKeyValue(bLeftTrigger ? EKeys::Gamepad_LeftTriggerAxis : EKeys::Gamepad_RightTriggerAxis);
}

FKey UShooterUITestsInputMirrorSubsystem::GetLastChangedKey() const
{
	return LastChangedKey;
}

float UShooterUITestsInputMirrorSubsystem::GetMillisecondsSinceLastChange() const
{
	if (LastChangedTimestamp == 0)
	{
		return -1.0f;
	}
	return static_cast<float>(FPlatformTime::ToMilliseconds64(FPlatformTime::Cycles64() - LastChangedTimestamp));
}

FInputDeviceId UShooterUITestsInputMirrorSubsystem::GetMirroredDeviceId() const
{
	if (const ULocalPlayer* LocalPlayer = GetLocalPlayer())
	{
		const FInputDeviceId PrimaryDeviceId = IPlatformInputDeviceMapper::Get().GetPrimaryInputDeviceForUser(LocalPlayer->GetPlatformUserId());
		if (DeviceKeyStates.Contains(PrimaryDeviceId))
		{
			return PrimaryDeviceId;
		}
	}
	return LastActiveDeviceId;
}

const FShooterUITestsMirroredKeyState* UShooterUITestsInputMirrorSubsystem::FindKeyState(const FKey& Key) const
{
	if (const TMap<FKey, FShooterUITestsMirroredKeyState>* KeyStates = DeviceKeyStates.Find(GetMirroredDeviceId()))
	{
		return KeyStates->Find(Key);
	}
	return nullptr;
}
