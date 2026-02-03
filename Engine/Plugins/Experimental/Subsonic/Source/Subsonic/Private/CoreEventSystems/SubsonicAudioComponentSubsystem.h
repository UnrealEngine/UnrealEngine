// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Subsystems/EngineSubsystem.h"

#include "Components/AudioComponent.h"
#include "Containers/Map.h"
#include "SubsonicEventSystemInterface.h"
#include "SubsonicHandles.h"
#include "Subsystems/AudioEngineSubsystem.h"
#include "UObject/GCObject.h"

#include "SubsonicAudioComponentSubsystem.generated.h"

#define UE_API SUBSONIC_API

// Forward Declarations
class FSubsonicAudioComponentSubsystemImpl;

namespace UE::Subsonic
{
	struct FInstanceAudioComponents
	{
		// Currently addressable component via handle
		TStrongObjectPtr<UAudioComponent> ActiveComponent;

		// Components no longer addressable from actions but actively
		// playing. Continually tracked here to avoid GC while finishing.
		TArray<TStrongObjectPtr<UAudioComponent>> ReleasedComponents;

		bool IsEmpty() const;
		void ReleaseComponent();
		void StopAll();
	};

	using FAudioComponentsCache = TMap<FName, FInstanceAudioComponents>;
} // namespace UE::Subsonic

/**
 * Interface to AudioComponent playback Subsonic implementation.
 */
UCLASS(MinimalAPI, BlueprintType)
class USubsonicAudioComponentSubsystem final : public UAudioEngineSubsystem, public ISubsonicEventSystemInterface
{
	GENERATED_BODY()

private:
	using FCollectionHandle = UE::Subsonic::FCollectionHandle;
	using FEventHandle = UE::Subsonic::FEventHandle;
	using FActionHandle = UE::Subsonic::FActionHandle;
	using FAudioComponentsCache = UE::Subsonic::FAudioComponentsCache;

public:
	//~ Begin USubsystem interface
	UE_API virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	UE_API virtual void Deinitialize() override;
	//~ End USubsystem interface

	UE_API virtual void OnEventPreExecute(const FEventHandle& InHandle) override;
	UE_API virtual void OnEventPostExecute(const FEventHandle& InHandle) override;

	UE_API virtual void OnCollectionRegistered(const FCollectionHandle& InEvent) override;
	UE_API virtual void OnCollectionUnregistered(const FCollectionHandle& InEvent) override;

	UE_INTERNAL UAudioComponent* AddComponent(FName Name, bool bReleaseExisting = true);
	UE_INTERNAL UAudioComponent* AddComponent(const FCollectionHandle& InHandle, FName Name, bool bReleaseExisting = true);
	UE_INTERNAL UAudioComponent* AddComponent(const FEventHandle& InHandle, FName Name, bool bReleaseExisting = true);
	UE_INTERNAL UAudioComponent* AddComponent(const FActionHandle& InHandle, FName Name, bool bReleaseExisting = true);

	UE_INTERNAL bool ContainsComponent(FName Name) const;
	UE_INTERNAL bool ContainsComponent(const FCollectionHandle& InHandle, FName Name) const;
	UE_INTERNAL bool ContainsComponent(const FEventHandle& InHandle, FName Name) const;
	UE_INTERNAL bool ContainsComponent(const FActionHandle& InHandle, FName Name) const;

	UE_INTERNAL UAudioComponent* FindComponent(FName Name);
	UE_INTERNAL UAudioComponent* FindComponent(const FCollectionHandle& InHandle, FName Name);
	UE_INTERNAL UAudioComponent* FindComponent(const FEventHandle& InHandle, FName Name);
	UE_INTERNAL UAudioComponent* FindComponent(const FActionHandle& InHandle, FName Name);

	UE_INTERNAL void RemoveComponent(FName Name);
	UE_INTERNAL void RemoveComponent(const FCollectionHandle& InHandle, FName Name);
	UE_INTERNAL void RemoveComponent(const FEventHandle& InHandle, FName Name);

private:
	FAudioComponentsCache GlobalComponents;
	TMap<FCollectionHandle, FAudioComponentsCache> CollectionComponents;
	TMap<FEventHandle, FAudioComponentsCache> EventComponents;
	TMap<FActionHandle, FAudioComponentsCache> ActionComponents;
};

#undef UE_API
