// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Subsystems/EngineSubsystem.h"

#include "Components/AudioComponent.h"
#include "Containers/Map.h"
#include "StandardDataStores/SubsonicDataStoreBase.h"
#include "SubsonicDataStoreInterface.h"
#include "SubsonicExecutor.h"
#include "Subsystems/AudioEngineSubsystem.h"
#include "Templates/SharedPointer.h"

#include "SubsonicAudioComponentDataStore.generated.h"

#define UE_API SUBSONICENGINE_API


// Forward Declarations
namespace UE::Subsonic
{
	namespace AudioComponentDataStorePrivate
	{
		class FDataStoreImpl;
	} // namespace AudioComponentDataStorePrivate

	/**
	 * Subsonic data store managing AudioComponent instances, events, and related data.
	 */
	UCLASS(MinimalAPI)
	class USubsonicAudioComponentDataStore final : public USubsonicDataStoreBase
	{
		GENERATED_BODY()

	public:
		//~ Begin USubsonicDataStoreBase interface
		UE_API virtual void Initialize(FSubsystemCollectionBase& Collection) override;
		UE_API virtual void Deinitialize() override;
		//~ End USubsonicDataStoreBase interface

		UE_INTERNAL virtual const UScriptStruct* GetAudioHandleType() const override;

		UE_INTERNAL virtual void OnExecutorRegistered(const Core::FSubsonicExecutor& InExecutor) override;
		UE_INTERNAL virtual void OnExecutorUnregistered(const Core::FSubsonicExecutor& InExecutor) override;

		UE_INTERNAL UAudioComponent* AddComponent(UObject* Parent, const Core::FExecutorScopeKey& InKey, FName Name, bool bReleaseExisting = true);

		UE_INTERNAL UAudioComponent* FindComponent(const Core::FExecutorScopeKey& InKey, FName Name);

		UE_INTERNAL void RemoveComponent(const Core::FExecutorScopeKey& InKey, FName Name);

	private:
		TSharedPtr<AudioComponentDataStorePrivate::FDataStoreImpl> Impl;
	};
} // namespace UE::Subsonic

#undef UE_API // SUBSONICENGINE_API
