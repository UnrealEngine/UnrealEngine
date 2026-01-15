// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "SubsonicTypes.h"
#include "Subsystems/EngineSubsystem.h"

#include "SubsonicSubsystem.generated.h"

#define UE_API SUBSONIC_API

class FSubsonicEventInstanceImpl;
class FSubsonicSubsystemImpl;
class USubsonicTempDataAsset;

/**
 * Interface to the Subsonic plugin.
 */
UCLASS(MinimalAPI, BlueprintType)
class USubsonicSubsystem final : public UEngineSubsystem
{
	GENERATED_BODY()

public:
	//~ Begin USubsystem interface
	UE_API virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	UE_API virtual void Deinitialize() override;
	//~ End USubsystem interface

	UFUNCTION(BlueprintCallable, Category = "Subsonic")
	UE_API void RegisterHandlers(USubsonicTempDataAsset* Handlers);

	UFUNCTION(BlueprintCallable, Category = "Subsonic", meta=(WorldContext="WorldContextObject"))
	UE_API FSubsonicEventInstance PlayEvent(const UObject* WorldContextObject, const FName EventName);

	UFUNCTION(BlueprintCallable, Category = "Subsonic")
	UE_API void StopEvent(FSubsonicEventInstance EventInstance);
private:
	TPimplPtr<FSubsonicSubsystemImpl> Impl;
};

#undef UE_API
