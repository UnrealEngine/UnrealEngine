// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "IAudioMixerGeneratorSource.h"
#include "StandardEventSubscribers/SubsonicEventSubscriberBase.h"
#include "StandardEventSubscribers/SubsonicRelay.h"
#include "SubsonicHandles.h"
#include "SubsonicParameterStore.h"
#include "Tickable.h"

#include "SubsonicGeneratorSourceSubscriber.generated.h"

// Forward Declarations
class USoundWave;

namespace UE::Subsonic
{
	class FSubsonicGenerator;

	// A source that is no longer addressable from actions but still playing.
	// Paired with its generator so ClearStaleSounds can check completion.
	struct FReleasedSource
	{
		TUniquePtr<Audio::IAudioMixerGeneratorSource> Source;
		TSharedPtr<FSubsonicGenerator> Generator;
	};

	struct FInstanceSources
	{
		// Currently addressable generator source via handle
		TUniquePtr<Audio::IAudioMixerGeneratorSource> ActiveSource;

		// Sources no longer addressable from actions but actively playing.
		TArray<FReleasedSource> ReleasedSources;

		// The active generator, shared with the relay command queue so that
		// SetParameters commands can target it directly on the render thread.
		TSharedPtr<FSubsonicGenerator> Generator;

		FSubsonicParameterStore AuthoredParams;   // from action definition (lowest priority)
		FSubsonicParameterStore RuntimeParams;    // from post-playback SetParameters (highest priority)

		// Merges all three layers (authored < trigger < runtime) and enqueues a
		// SetParameters command into the relay's global command queue.
		void ApplyParameters(FSubsonicRelay& Relay);
	};

	using FGeneratorSourceCache = TMap<FName, FInstanceSources>;

	/**
	 * Interface to GeneratorSource playback Subsonic implementation.
	 */
	UCLASS()
	class USubsonicGeneratorSourceSubscriber final : public USubsonicEventSubscriberBase, public FTickableGameObject
	{
		GENERATED_BODY()

	public:
		using FActionHandle = Core::FActionHandle;
		using FEventHandle = Core::FEventHandle;
		using FCollectionHandle = Core::FCollectionHandle;

		USubsonicGeneratorSourceSubscriber();

		//~ Begin USubsystem interface
		virtual void Initialize(FSubsystemCollectionBase& Collection) override;
		virtual void Deinitialize() override;
		//~ End USubsystem interface

		virtual void OnCollectionRegistered(const FCollectionHandle& InEvent) override;
		virtual void OnCollectionUnregistered(const FCollectionHandle& InEvent) override;

		void PlaySound(FName Name, USoundWave& Sound, const FSubsonicParameterStore& Params, bool bReleaseExisting = true);
		void PlaySound(const FCollectionHandle& InHandle, FName Name, USoundWave& Sound, const FSubsonicParameterStore& Params, bool bReleaseExisting = true);
		void PlaySound(const FEventHandle& InHandle, FName Name, USoundWave& Sound, const FSubsonicParameterStore& Params, bool bReleaseExisting = true);
		void PlaySound(const FActionHandle& InHandle, FName Name, USoundWave& Sound, const FSubsonicParameterStore& Params, bool bReleaseExisting = true);

		void StopSound(FName Name);
		void StopSound(const FCollectionHandle& InHandle, FName Name);
		void StopSound(const FEventHandle& InHandle, FName Name);
		void StopSound(const FActionHandle& InHandle, FName Name);

		void SetParameters(FName SourceName, const FSubsonicParameterStore& Params);
		void SetParameters(const FCollectionHandle& InHandle, FName SourceName, const FSubsonicParameterStore& Params);
		void SetParameters(const FEventHandle& InHandle, FName SourceName, const FSubsonicParameterStore& Params);
		void SetParameters(const FActionHandle& InHandle, FName SourceName, const FSubsonicParameterStore& Params);

		SUBSONICENGINE_API void SetAuthoredParameters(FName SourceName, const FSubsonicParameterStore& Params);
		SUBSONICENGINE_API void SetAuthoredParameters(const FCollectionHandle& InHandle, FName SourceName, const FSubsonicParameterStore& Params);
		SUBSONICENGINE_API void SetAuthoredParameters(const FEventHandle& InHandle, FName SourceName, const FSubsonicParameterStore& Params);
		SUBSONICENGINE_API void SetAuthoredParameters(const FActionHandle& InHandle, FName SourceName, const FSubsonicParameterStore& Params);

		// FTickableGameObject interface
		virtual void Tick(float DeltaTime) override;
		virtual bool IsTickableInEditor() const override { return true; }
		virtual TStatId GetStatId() const override;

	private:
		TSharedRef<FSubsonicRelay> Relay;

		TMap<int32, FGeneratorSourceCache> GlobalSources;
		TMap<FCollectionHandle, FGeneratorSourceCache> CollectionSources;
		TMap<FEventHandle, FGeneratorSourceCache> EventSources;
		TMap<FActionHandle, FGeneratorSourceCache> ActionSources;
	};
} // namespace UE::Subsonic
