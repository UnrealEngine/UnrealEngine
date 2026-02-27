// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "GameplayTagContainer.h"
#include "SubsonicEventCollection.h"
#include "SubsonicEventSystemInterface.h"
#include "SubsonicExecutor.h"
#include "SubsonicTypes.h"
#include "Subsystems/EngineSubsystem.h"

#include "SubsonicSubsystem.generated.h"

#define UE_API SUBSONIC_API


namespace UE::Subsonic
{
	// Forward Declarations
	class FSubsonicEventInstanceImpl;
	class USubsonicEventCollection;

	namespace SubsystemPrivate
	{
		class FSubsonicSubsystemImpl;
	} // namespace SubsystemPrivate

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

		UFUNCTION(BlueprintCallable, Category = "Subsonic", meta = (DisplayName = "Execute Event"))
		UE_API void ExecuteEventBP(const USubsonicEventCollectionExecutor* Executor, FGameplayTag Event);

	private:
		friend struct FSubsonicExecutor;
		friend struct FSubsonicEventCollectionDefinition;
		friend class USubsonicEventSubscriberBase;

		void OnCollectionRegistered(const FCollectionHandle& InHandle);
		void OnCollectionUnregistered(const FCollectionHandle& InHandle);

		void OnEventPreExecute(const FSubsonicExecutor& Executor, const FEventHandle& InEventHandle);
		void OnEventPostExecute(const FSubsonicExecutor& Executor, const FEventHandle& InEventHandle);

		void OnEventSubscriberRegistered(TScriptInterface<ISubsonicEventSubscriberInterface> Subscriber);
		void OnEventSubscriberUnregistered(TScriptInterface<ISubsonicEventSubscriberInterface> Subscriber);

		void OnExecutorRegistered(const FSubsonicExecutor& InExecutor);
		void OnExecutorUnregistered(const FSubsonicExecutor& InExecutor);

		TPimplPtr<SubsystemPrivate::FSubsonicSubsystemImpl> Impl;
	};
} // namespace UE::Subsonic
#undef UE_API
