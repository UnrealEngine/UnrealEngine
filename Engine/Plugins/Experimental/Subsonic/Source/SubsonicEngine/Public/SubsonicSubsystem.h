// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Kismet/BlueprintFunctionLibrary.h"
#include "SubsonicEventCollectionObjects.h"
#include "Subsystems/EngineSubsystem.h"

#include "SubsonicSubsystem.generated.h"

#define UE_API SUBSONICENGINE_API


namespace UE::Subsonic
{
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

		UFUNCTION(BlueprintCallable, Category = "Subsonic", meta = (DisplayName = "Create Executor", WorldContext = "WorldContextObject"))
		UE_API UPARAM(DisplayName = "Executor") USubsonicEventCollectionExecutor* CreateExecutorBP(UObject* WorldContextObject, FName Name, const USubsonicEventCollection* Collection);
	};

	/**
	 * Static entry points to the Subsonic plugin, so callers do not have to fetch the subsystem first.
	 */
	UCLASS(MinimalAPI)
	class USubsonicSubsystemBlueprintLibrary final : public UBlueprintFunctionLibrary
	{
		GENERATED_BODY()

	public:
		/**
		 * Creates an executor for the given event Collection, bound to the audio device of the world
		 * that owns WorldContextObject. Returns null when the Collection or world context is invalid.
		 */
		UFUNCTION(BlueprintCallable, Category = "Subsonic", meta = (DisplayName = "Create Subsonic Executor", WorldContext = "WorldContextObject", Keywords = "Collection"))
		static UE_API UPARAM(DisplayName = "Executor") USubsonicEventCollectionExecutor* CreateExecutor(UObject* WorldContextObject, FName Name, const USubsonicEventCollection* Collection);
	};
} // namespace UE::Subsonic
#undef UE_API
