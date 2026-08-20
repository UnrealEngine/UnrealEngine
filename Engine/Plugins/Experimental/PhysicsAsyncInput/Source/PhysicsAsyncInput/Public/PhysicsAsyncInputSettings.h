// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Engine/DeveloperSettings.h"
#include "UObject/SoftObjectPtr.h"

#include "PhysicsAsyncInputSettings.generated.h"

class UEnhancedPlayerInput;

UCLASS(MinimalAPI, Config = Input, DefaultConfig, meta = (DisplayName = "Physics Async Input"))
class UPhysicsAsyncInputSettings final : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	UPhysicsAsyncInputSettings();
	
	/**
	 * The UClass to spawn for async physics input processing
	 */
	[[nodiscard]] UClass* GetPhysicsPlayerInputClass() const;

private:
	/**
	 * The class to spawn for async physics input processing.
	 * It must inherit from UEnhancedPlayerInput AND implement EnhancedPlayerInputAsyncMirror.
	 */
	UPROPERTY(Config, EditAnywhere, Category = "Physics Async Input", meta = (MustImplement = "/Script/EnhancedInput.EnhancedPlayerInputAsyncMirror"))
	TSoftClassPtr<UEnhancedPlayerInput> PhysicsPlayerInputClass;
};
