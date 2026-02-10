// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Subsystems/EngineSubsystem.h"

#include "Components/AudioComponent.h"
#include "Containers/Map.h"
#include "CoreEventSubscribers/SubsonicEventSubscriberBase.h"
#include "SubsonicEventSystemInterface.h"
#include "SubsonicHandles.h"
#include "Subsystems/AudioEngineSubsystem.h"
#include "Templates/SharedPointer.h"

#include "AudioComponentEventSubscriber.generated.h"

#define UE_API SUBSONIC_API


// Forward Declarations
namespace UE::Subsonic
{
	struct FSubsonicExecutor;

	namespace AudioComponentEventSubscriberPrivate
	{
		class FSubscriberImpl;
	} // namespace AudioComponentEventSubscriberPrivate

	/**
	 * Subsonic Subscriber managing AudioComponent instances, events, and related data.
	 */
	UCLASS(MinimalAPI, BlueprintType)
	class USubsonicAudioComponentSubscriber final : public USubsonicEventSubscriberBase
	{
		GENERATED_BODY()

	public:
		//~ Begin USubsonicEventSubscriberBase interface
		UE_API virtual void Initialize(FSubsystemCollectionBase& Collection) override;
		UE_API virtual void Deinitialize() override;
		//~ End USubsonicEventSubscriberBase interface

		UE_INTERNAL virtual void OnCollectionUnregistered(const FCollectionHandle& InEvent) override;
		UE_INTERNAL virtual void OnExecutorRegistered(const FSubsonicExecutor& InExecutor) override;
		UE_INTERNAL virtual void OnExecutorUnregistered(const FSubsonicExecutor& InExecutor) override;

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
		TSharedPtr<AudioComponentEventSubscriberPrivate::FSubscriberImpl> Impl;
	};
} // namespace UE::Subsonic

	#undef UE_API
