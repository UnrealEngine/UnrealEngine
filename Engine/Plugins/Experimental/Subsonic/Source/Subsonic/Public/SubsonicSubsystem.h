// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "GameplayTagContainer.h"
#include "SubsonicEventSystemInterface.h"
#include "SubsonicTypes.h"
#include "Subsystems/EngineSubsystem.h"

#include "SubsonicSubsystem.generated.h"

#define UE_API SUBSONIC_API

class FSubsonicEventInstanceImpl;
class FSubsonicSubsystemImpl;
class USubsonicTempDataAsset;
class USubsonicEventCollection;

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

	UE_API void RegisterEventSystem(TScriptInterface<ISubsonicEventSystemInterface> Client);
	UE_API void RegisterCollection(const UE::Subsonic::FCollectionHandle& InHandle);

	UE_API void UnregisterEventSystem(TScriptInterface<ISubsonicEventSystemInterface> Client);
	UE_API void UnregisterCollection(const UE::Subsonic::FCollectionHandle& InHandle);

	UFUNCTION(BlueprintCallable, Category = "Subsonic", meta = (WorldContext = "WorldContextObject"))
	UE_API UPARAM(DisplayName = "Executor") FSubsonicEventCollectionExecutor CreateExecutor(const UObject* WorldContextObject, const USubsonicEventCollection* Collection);

	UFUNCTION(BlueprintCallable, Category = "Subsonic")
	UE_API void ExecuteEvent(const FSubsonicEventCollectionExecutor& Executor, FGameplayTag Event);

private:
	TPimplPtr<FSubsonicSubsystemImpl> Impl;

	UPROPERTY()
	TArray<TScriptInterface<ISubsonicEventSystemInterface>> EventSystems;
};

#undef UE_API
