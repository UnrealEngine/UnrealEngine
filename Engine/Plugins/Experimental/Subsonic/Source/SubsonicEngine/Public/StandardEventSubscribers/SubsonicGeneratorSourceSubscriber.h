// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "IAudioMixerGeneratorSource.h"
#include "IAudioParameterTransmitter.h"
#include "Containers/Map.h"
#include "Misc/CoreMiscDefines.h"
#include "Misc/Optional.h"
#include "StandardActions/SubsonicAction_GeneratorSource.h"
#include "StandardEventSubscribers/SubsonicEventSubscriberBase.h"
#include "StandardEventSubscribers/SubsonicRelay.h"
#include "SubsonicExecutor.h"
#include "SubsonicGeneratorSourceParameterStore.h"
#include "SubsonicHandles.h"
#include "SubsonicSubscriberDataStore.h"
#include "Tickable.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "SubsonicGeneratorSourceSubscriber.generated.h"

// Forward Declarations
class USoundBase;
class USoundWave;
namespace Audio { class FMixerDevice; }

#define UE_API SUBSONICENGINE_API

namespace UE::Subsonic
{
	class FSubsonicGenerator;

	// A source that is no longer addressable from actions but still playing.
	// Paired with its generator so stopping all sounds can still stop it.
	struct FReleasedSource
	{
		TSharedPtr<::Audio::IAudioMixerGeneratorSource> Source;
		TSharedPtr<FSubsonicGenerator> Generator;
	};

	struct FInstanceSources
	{
		// Currently addressable generator source via handle
		TSharedPtr<::Audio::IAudioMixerGeneratorSource> ActiveSource;

		// Sources no longer addressable from actions but actively playing.
		TArray<FReleasedSource> ReleasedSources;

		// The active generator, shared with the relay command queue so that built-in DSP
		// SetParameters commands can target it directly on the render thread.
		TSharedPtr<FSubsonicGenerator> Generator;

		// Parameter transmitter paired with Generator via the MetaSound DataChannel router
		// (matched by InstanceID). Null on the wave-only path; null when graph not ready.
		TSharedPtr<::Audio::IParameterTransmitter> Transmitter;

		// Unique InstanceID assigned at generator creation, threaded into both
		// CreateSoundGenerator's FSoundGeneratorInitParams::InstanceID and
		// CreateParameterTransmitter's FParameterTransmitterInitParams::InstanceID so the
		// Router pairs them on the same DataChannel.
		uint64 InstanceID = 0;

		// SoundBase that produced Generator + Transmitter. Held weakly so a destroyed action
		// doesn't keep the asset alive; needed at ApplyParameters time for game-thread
		// Sound->InitParameters proxy-creation calls.
		TWeakObjectPtr<USoundBase> Sound;

		// Local source parameter store housing all mutable source parameters.
		FGeneratorSourceParameterStore ParameterStore;

		// Whether ActiveSource never ends by itself (see FGeneratorSourceTrigger::bLoop). Read only while ActiveSource is set.
		bool bActiveSourceLoops = false;

		// Splits ParameterStore into DSP entries (built-in handler names not overridden by a
		// MetaSound graph input) and graph-input entries; dispatches each bucket to its
		// thread - DSP via the relay (render thread), graph inputs via FAudioThread to the
		// transmitter.
		UE_INTERNAL void ApplyParameters(FSubsonicRelay& Relay);
	};

	/**
	 * Interface to GeneratorSource playback Subsonic implementation.
	 */
	UCLASS()
	class USubsonicGeneratorSourceSubscriber final : public USubsonicEventSubscriberBase, public FTickableGameObject
	{
		GENERATED_BODY()

	public:
		using FExecutorScopeKey = Core::FExecutorScopeKey;
		using FCollectionHandle = Core::FCollectionHandle;

		USubsonicGeneratorSourceSubscriber();

		//~ Begin USubsystem interface
		virtual void Initialize(FSubsystemCollectionBase& Collection) override;
		virtual void Deinitialize() override;
		//~ End USubsystem interface

		virtual void OnCollectionRegistered(const FCollectionHandle& InEvent) override;
		virtual void OnCollectionUnregistered(const FCollectionHandle& InEvent) override;

		virtual void OnExecutorRegistered(const Core::FSubsonicExecutor& InExecutor) override;
		virtual void OnExecutorUnregistered(const Core::FSubsonicExecutor& InExecutor) override;

		// Makes Sound the name's addressable sound. The one it displaces is released if it loops, and otherwise left to play
		// out. Nothing plays, with a warning, while the name already has Trigger's MaxCount sounds playing.
		UE_INTERNAL void PlaySound(FName Name, USoundWave& Sound, const FGeneratorSourceParameterStore& Params, const FGeneratorSourceTrigger& Trigger);
		UE_INTERNAL void PlaySound(const FExecutorScopeKey& InKey, FName Name, USoundWave& Sound, const FGeneratorSourceParameterStore& Params, const FGeneratorSourceTrigger& Trigger);

		UE_INTERNAL UE_API void SetParameters(FName SourceName, FGeneratorSourceParameterStore Params);
		UE_INTERNAL UE_API void SetParameters(const FExecutorScopeKey& InKey, FName SourceName, FGeneratorSourceParameterStore Params);

		// Stops and destroys every source on the associated audio device, including
		// those globally scoped that outlive the executor that created them.
		UE_INTERNAL UE_API void StopAllSounds();

		// A set ReleaseTime replaces the release the source was played with, for this stop only.
		UE_INTERNAL void StopSound(FName Name, TOptional<float> ReleaseTime = { });
		UE_INTERNAL void StopSound(const FExecutorScopeKey& InKey, FName Name, TOptional<float> ReleaseTime = { });

		// Where Action's Shuffle stands within the executor scope InKey; a default-constructed key is the global
		// scope. Dropped when that executor or the action's collection unregisters.
		UE_INTERNAL FGeneratorSourceWaveShuffle& FindOrAddWaveShuffle(const FExecutorScopeKey& InKey, const Core::FActionHandle& Action);

		// FTickableGameObject interface
		virtual void Tick(float DeltaTime) override;
		virtual bool IsTickableInEditor() const override { return true; }
		virtual TStatId GetStatId() const override;

	private:
		TSharedRef<FSubsonicRelay> Relay;

		Core::TSubscriberDataStore<FInstanceSources> SourcesDataStore;

		struct FWaveShuffleKey
		{
			FExecutorScopeKey Scope;
			Core::FActionHandle Action;

			friend uint32 GetTypeHash(const FWaveShuffleKey& Key)
			{
				return HashCombineFast(GetTypeHash(Key.Scope), GetTypeHash(Key.Action));
			}

			friend bool operator==(const FWaveShuffleKey& A, const FWaveShuffleKey& B)
			{
				return A.Scope == B.Scope && A.Action == B.Action;
			}
		};

		TMap<FWaveShuffleKey, FGeneratorSourceWaveShuffle> WaveShuffles;
	};
} // namespace UE::Subsonic
#undef UE_API
