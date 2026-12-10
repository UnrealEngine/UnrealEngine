// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Map.h"
#include "GenericPlatform/GenericPlatformInputDeviceMapper.h"
#include "InputCoreTypes.h"
#include "Math/Vector2D.h"
#include "Subsystems/LocalPlayerSubsystem.h"
#include "Templates/SharedPointer.h"
#include "ShooterUITestsInputMirror.generated.h"

class FShooterUITestsInputMirrorProcessor;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FOnMirrorKeyChanged, FKey, Key, float, Value);

/** Last value seen for one gamepad key on one input device. */
struct FShooterUITestsMirroredKeyState
{
	float Value = 0.0f;

	/** FPlatformTime::Cycles64 stamp of the event that last changed Value. */
	uint64 EventTimestamp = 0;
};

/**
 * Mirrors every gamepad key and axis Slate sees, before anything can consume it, so test widgets can draw the pad state.
 * The pre-processor it registers never handles an event, so gameplay and UI input routing are unaffected.
 */
UCLASS()
class UShooterUITestsInputMirrorSubsystem : public ULocalPlayerSubsystem
{
	GENERATED_BODY()

public:

	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	/** 1 while a digital key is held, the raw axis value for analog keys, 0 if the key was never seen. */
	UFUNCTION(BlueprintPure, Category = "ShooterUITests|InputMirror")
	float GetKeyValue(FKey Key) const;

	UFUNCTION(BlueprintPure, Category = "ShooterUITests|InputMirror")
	bool IsKeyDown(FKey Key) const;

	/** Raw stick position in [-1, 1] with no deadzone applied. Y is up. */
	UFUNCTION(BlueprintPure, Category = "ShooterUITests|InputMirror")
	FVector2D GetStick(bool bLeftStick) const;

	/** Raw analog trigger value in [0, 1]. */
	UFUNCTION(BlueprintPure, Category = "ShooterUITests|InputMirror")
	float GetTrigger(bool bLeftTrigger) const;

	/** The gamepad key that changed most recently on the mirrored device. */
	UFUNCTION(BlueprintPure, Category = "ShooterUITests|InputMirror")
	FKey GetLastChangedKey() const;

	/** Milliseconds between the most recent change's input event timestamp and now, or -1 before any input. */
	UFUNCTION(BlueprintPure, Category = "ShooterUITests|InputMirror")
	float GetMillisecondsSinceLastChange() const;

	/** Fires on the game thread for every gamepad key or axis whose value changed on the mirrored device. */
	UPROPERTY(BlueprintAssignable, Category = "ShooterUITests|InputMirror")
	FOnMirrorKeyChanged OnKeyChanged;

	/** Called by the pre-processor for every gamepad key or axis event. */
	void RecordKeyValue(FInputDeviceId DeviceId, const FKey& Key, float Value, uint64 EventTimestamp);

private:

	/** The local player's primary device, or the device that sent input last when the primary has sent nothing. */
	FInputDeviceId GetMirroredDeviceId() const;

	const FShooterUITestsMirroredKeyState* FindKeyState(const FKey& Key) const;

	TSharedPtr<FShooterUITestsInputMirrorProcessor> InputProcessor;

	TMap<FInputDeviceId, TMap<FKey, FShooterUITestsMirroredKeyState>> DeviceKeyStates;

	FInputDeviceId LastActiveDeviceId;

	FKey LastChangedKey;

	uint64 LastChangedTimestamp = 0;
};
