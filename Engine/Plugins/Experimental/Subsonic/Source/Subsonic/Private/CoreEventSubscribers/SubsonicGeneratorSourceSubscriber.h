// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreEventSubscribers/SubsonicEventSubscriberBase.h"
#include "IAudioMixerGeneratorSource.h"
#include "SubsonicEventSystemInterface.h"
#include "SubsonicHandles.h"
#include "Subsystems/AudioEngineSubsystem.h"
#include "Tickable.h"

#include "SubsonicGeneratorSourceSubscriber.generated.h"

// Forward Declarations
class USoundWave;

namespace UE::Subsonic
{
	struct FInstanceSources
	{
		// Currently addressable generator source via handle
		TUniquePtr<Audio::IAudioMixerGeneratorSource> ActiveSource;

		// Sources no longer addressable from actions but actively playing.
		TArray<TUniquePtr<Audio::IAudioMixerGeneratorSource>> ReleasedSources;
	};

	using FGeneratorSourceCache = TMap<FName, FInstanceSources>;

	/**
	 * Interface to GeneratorSource playback Subsonic implementation.
	 */
	UCLASS(MinimalAPI, BlueprintType)
		class USubsonicGeneratorSourceSubscriber final : public USubsonicEventSubscriberBase, public FTickableGameObject
	{
		GENERATED_BODY()

	public:
		USubsonicGeneratorSourceSubscriber();

		//~ Begin USubsystem interface
		virtual void Initialize(FSubsystemCollectionBase& Collection) override;
		virtual void Deinitialize() override;
		//~ End USubsystem interface

		virtual void OnCollectionRegistered(const FCollectionHandle& InEvent) override;
		virtual void OnCollectionUnregistered(const FCollectionHandle& InEvent) override;

		void PlaySound(FName Name, USoundWave& Sound, bool bReleaseExisting = true);
		void PlaySound(const FCollectionHandle& InHandle, FName Name, USoundWave& Sound, bool bReleaseExisting = true);
		void PlaySound(const FEventHandle& InHandle, FName Name, USoundWave& Sound, bool bReleaseExisting = true);
		void PlaySound(const FActionHandle& InHandle, FName Name, USoundWave& Sound, bool bReleaseExisting = true);

		void StopSound(FName Name);
		void StopSound(const FCollectionHandle& InHandle, FName Name);
		void StopSound(const FEventHandle& InHandle, FName Name);
		void StopSound(const FActionHandle& InHandle, FName Name);

		// FTickableGameObject interface
		virtual void Tick(float DeltaTime) override;
		virtual TStatId GetStatId() const override;
	private:
		TMap<int32, FGeneratorSourceCache> GlobalSources;
		TMap<FCollectionHandle, FGeneratorSourceCache> CollectionSources;
		TMap<FEventHandle, FGeneratorSourceCache> EventSources;
		TMap<FActionHandle, FGeneratorSourceCache> ActionSources;
	};
}

#undef UE_API
