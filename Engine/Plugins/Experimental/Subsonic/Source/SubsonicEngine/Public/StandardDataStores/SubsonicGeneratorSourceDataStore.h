// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "IAudioMixerGeneratorSource.h"
#include "IAudioParameterTransmitter.h"
#include "AudioDeviceHandle.h"
#include "Containers/Map.h"
#include "Delegates/IDelegateInstance.h"
#include "Misc/CoreMiscDefines.h"
#include "Misc/Optional.h"
#include "StandardActions/SubsonicAction_GeneratorSource.h"
#include "StandardDataStores/SubsonicDataStoreBase.h"
#include "StandardDataStores/SubsonicRelay.h"
#include "SubsonicDataStoreMap.h"
#include "SubsonicExecutor.h"
#include "SubsonicGeneratorSourceParameterStore.h"
#include "SubsonicHandles.h"
#include "Tickable.h"
#include "UObject/WeakObjectPtrTemplates.h"

#include "SubsonicGeneratorSourceDataStore.generated.h"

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

		// Whether it was sent a Stop. A stopped source plays until its release ends, but no longer counts toward Max Count,
		// and Steal cannot pick it again.
		bool bStopped = false;
	};

	struct FInstanceSources
	{
		// Currently addressable generator source via handle
		TSharedPtr<::Audio::IAudioMixerGeneratorSource> ActiveSource;

		// Sources no longer addressable from actions but actively playing, in the order they were released, which is the
		// order they started, so Steal finds the oldest first.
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

		// Whether the next play stops ActiveSource as it releases it: one the play's trigger stops by next play (see
		// FGeneratorSourceTrigger::bStoppedByNextPlay), or one a Steal picked. Read only while ActiveSource is set.
		bool bActiveSourceStoppedByNextPlay = false;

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
	class USubsonicGeneratorSourceDataStore final : public USubsonicDataStoreBase, public FTickableGameObject
	{
		GENERATED_BODY()

	public:
		using FExecutorScopeKey = Core::FExecutorScopeKey;
		using FCollectionHandle = Core::FCollectionHandle;

		USubsonicGeneratorSourceDataStore();

		//~ Begin USubsystem interface
		virtual void Initialize(FSubsystemCollectionBase& Collection) override;
		virtual void Deinitialize() override;
		//~ End USubsystem interface

		virtual const UScriptStruct* GetAudioHandleType() const override;

		virtual void OnCollectionRegistered(const FCollectionHandle& InEvent) override;

		virtual void OnExecutorRegistered(const Core::FSubsonicExecutor& InExecutor) override;
		virtual void OnExecutorUnregistered(const Core::FSubsonicExecutor& InExecutor) override;

		// Makes Sound the name's addressable sound. The one it displaces is stopped if the next play stops it (see
		// FGeneratorSourceTrigger::bStoppedByNextPlay), and otherwise left to play out. When the name already has Trigger's
		// MaxCount sounds playing, Steal stops its oldest once the new sound is sure to start, and Limit plays nothing, with
		// a warning. A set StackedValues gives the sound level, pitch and filter values of its own, which every value Params
		// or a later SetParameters writes stacks with (see FSubsonicGenerator::SetStackedValues). Returns whether the sound
		// started: false when Limit refuses it, or when no device, generator or free mixer generator source can play it,
		// which leaves the name's sounds as they were.
		UE_INTERNAL bool PlaySound(const FExecutorScopeKey& InKey, FName Name, USoundWave& Sound, const FGeneratorSourceParameterStore& Params, const FGeneratorSourceTrigger& Trigger, const FSoundContainerEntryPlaybackMetadata* StackedValues = nullptr);

		UE_INTERNAL UE_API void SetParameters(const FExecutorScopeKey& InKey, FName SourceName, FGeneratorSourceParameterStore Params);

		// Frees the mixer generator sources of the name's sounds that finished, as PlaySound does before it counts, and
		// returns how many it has still playing, addressable or released: what Trigger's MaxCount bounds in PlaySound. A
		// sound already stopped is left out, as is one the next play stops.
		UE_INTERNAL UE_API int32 ReleaseFinishedAndCountPlaying(const FExecutorScopeKey& InKey, FName Name);

		// The sound the name's addressable source plays, the one SetParameters reaches; null while it has none.
		UE_INTERNAL UE_API const USoundBase* FindPlayingSound(const FExecutorScopeKey& InKey, FName Name) const;

		// A set ReleaseTime replaces the release the source was played with, for this stop only.
		UE_INTERNAL void StopSound(const FExecutorScopeKey& InKey, FName Name, TOptional<float> ReleaseTime = { });

		// FTickableGameObject interface
		virtual void Tick(float DeltaTime) override;
		virtual bool IsTickableInEditor() const override { return true; }
		virtual TStatId GetStatId() const override;

	private:
		// Stops and destroys every source on the associated audio device.
		void StopAllSounds();

		// At engine exit a device's subsystems deinitialize only after its mixer is destroyed, so this releases first.
		void OnPreAudioDeviceDestroyed(Audio::FDeviceId InDeviceId);

		FDelegateHandle PreDeviceDestroyedHandle;

		TSharedRef<FSubsonicRelay> Relay;

		Core::TDataStoreMap<FInstanceSources> Sources;
	};
} // namespace UE::Subsonic
#undef UE_API
