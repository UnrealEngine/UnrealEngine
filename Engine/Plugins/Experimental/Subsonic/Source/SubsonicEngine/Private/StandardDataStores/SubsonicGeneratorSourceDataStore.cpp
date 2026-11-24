// Copyright Epic Games, Inc. All Rights Reserved.

#include "StandardDataStores/SubsonicGeneratorSourceDataStore.h"

#include "Algo/Transform.h"
#include "AudioDevice.h"
#include "AudioDeviceManager.h"
#include "AudioMixerDevice.h"
#include "AudioParameter.h"
#include "AudioThread.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "IAudioMixerGeneratorSource.h"
#include "IAudioParameterTransmitter.h"
#include "MetasoundSource.h"
#include "Misc/App.h"
#include "Sound/SoundBase.h"
#include "StandardDataStores/SubsonicRelay.h"
#include "StandardDataStores/SubsonicStandardDataStoreHandles.h"
#include "StructUtils/PropertyBag.h"
#include "SubsonicAudioParameterConversion.h"
#include "SubsonicCoreLog.h"
#include "SubsonicGenerator.h"
#include "SubsonicGeneratorSourceParameterStore.h"
#include "SubsonicSubsystem.h"
#include "SubsonicWaveGenerator.h"
#include "UObject/UObjectGlobals.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SubsonicGeneratorSourceDataStore)

#include <atomic>


namespace UE::Subsonic
{
	namespace GeneratorSourceDataStorePrivate
	{
		// Monotonic counter feeding FSoundGeneratorInitParams::InstanceID and
		// FParameterTransmitterInitParams::InstanceID. The MetaSound DataChannel router pairs
		// generator (reader) and transmitter (writer) by (AudioDeviceID, InstanceID), so each
		// Subsonic generator MUST have a unique InstanceID; sharing causes parameter cross-talk.
		// Starts at 1 so 0 stays unused (matches the FSoundGeneratorInitParams default sentinel).
		static std::atomic<uint64> NextInstanceID { 1 };

		// Splits ParameterStore into isolated generator parameters (for the render-thread relay)
		// and an FAudioParameter array (for the FAudioThread transmitter dispatch). These should
		// ideally follow the same path through the relay, but this requires a refactor from the
		// transmitter system. Generator parameters are sent to the transmitter if the associated
		// sound supports direct parameter transmission (ex. MetaSound has an input with the shared
		// name).
		static void SplitTransmitterParameters(const FGeneratorSourceParameterStore& ParameterStore, const FSubsonicGenerator& Generator, FGeneratorSourceParameterStore& OutBuiltInParams, TArray<FAudioParameter>& OutInputs)
		{
			const FInstancedPropertyBag& Bag = ParameterStore.GetConstParameters();
			const UPropertyBag* BagStruct = Bag.GetPropertyBagStruct();
			if (!BagStruct)
			{
				return;
			}

			// Bag descriptors carry sanitized names; ParameterInfo is keyed identically
			// (sanitized) and carries the associated Sound asset parameter name on
			// FSourceParameterInfo::ParameterName, so the recovery is a direct lookup.
			const TMap<FName, FSourceParameterInfo>& ParamInfo = ParameterStore.GetParameterInfo();

			TArray<FPropertyBagPropertyDesc> BuiltInDescs;
			for (const FPropertyBagPropertyDesc& Desc : BagStruct->GetPropertyDescs())
			{
				const FSourceParameterInfo* Info = ParamInfo.Find(Desc.Name);
				const FName OriginalName = Info ? Info->ParameterName : Desc.Name;

				if (FSubsonicGenerator::IsBuiltInParameter(OriginalName))
				{
					if (!Generator.HasGraphInput<float>(OriginalName))
					{
						BuiltInDescs.Add(Desc);
						continue;
					}
				}

				FAudioParameter Param;
				if (BagEntryToAudioParameter(Bag, Desc, OriginalName, Param))
				{
					OutInputs.Add(MoveTemp(Param));
				}
			}

			if (!BuiltInDescs.IsEmpty())
			{
				OutBuiltInParams.Parameters.AddProperties(BuiltInDescs);
				OutBuiltInParams.Parameters.CopyMatchingValuesByName(Bag);
			}
		}

		// Result of CreateMetaSoundGenerator or CreateWaveGenerator: the generator + (for MetaSounds)
		// the paired transmitter, plus the InstanceID that wired the two together via the Router.
		struct FCreatedGenerator
		{
			TSharedPtr<FSubsonicGenerator> Generator;
			TSharedPtr<Audio::IParameterTransmitter> Transmitter;
			uint64 InstanceID = 0;
		};

#if WITH_EDITOR
		bool IsEditorPreviewDevice(Audio::FDeviceId DeviceId)
		{
			if (const FAudioDeviceManager* DeviceManager = FAudioDeviceManager::Get())
			{
				for (const UWorld* World : DeviceManager->GetWorldsUsingAudioDevice(DeviceId))
				{
					if (World && World->WorldType == EWorldType::EditorPreview)
					{
						return true;
					}
				}
			}

			return false;
		}
#endif // WITH_EDITOR

		// Creates an FSubsonicGenerator on the MetaSound path, plus a parameter transmitter paired
		// with it through a new InstanceID.
		FCreatedGenerator CreateMetaSoundGenerator(UMetaSoundSource& MetaSound, Audio::FMixerDevice& AudioDevice)
		{
			FCreatedGenerator Result;
			Result.InstanceID = NextInstanceID.fetch_add(1, std::memory_order_relaxed);

			const float SampleRate = AudioDevice.GetSampleRate();

			// Ensure the MetaSound graph is registered and compiled.
			MetaSound.InitResources();

			FSoundGeneratorInitParams InitParams;
			InitParams.AudioDeviceID = AudioDevice.DeviceID;
			InitParams.SampleRate = SampleRate;
			InitParams.AudioMixerNumOutputFrames = AudioDevice.GetNumOutputFrames();
			InitParams.NumChannels = MetaSound.NumChannels;
			InitParams.NumFramesPerCallback = AudioDevice.GetNumOutputFrames();
			InitParams.AudioComponentId = 0;
			InitParams.InstanceID = Result.InstanceID;

#if WITH_EDITOR
			InitParams.bIsPreviewSound = IsEditorPreviewDevice(AudioDevice.DeviceID);
#endif // WITH_EDITOR

			TArray<FAudioParameter> DefaultParams;
			MetaSound.InitParameters(DefaultParams, NAME_None);
			ISoundGeneratorPtr MSGenPtr = MetaSound.CreateSoundGenerator(InitParams, MoveTemp(DefaultParams));
			if (!MSGenPtr.IsValid())
			{
				return FCreatedGenerator{ };
			}

			// Pair a parameter transmitter on the same DataChannel via matching InstanceID.
			// DefaultParams was moved into CreateSoundGenerator; the transmitter doesn't
			// need them again - they're already living on the generator side.
			Audio::FParameterTransmitterInitParams TransmitterParams;
			TransmitterParams.InstanceID = Result.InstanceID;
			TransmitterParams.SampleRate = SampleRate;
			TransmitterParams.AudioDeviceID = AudioDevice.DeviceID;
			Result.Transmitter = MetaSound.CreateParameterTransmitter(MoveTemp(TransmitterParams));

			Result.Generator = MakeShared<FSubsonicGenerator>(MSGenPtr, SampleRate);
			return Result;
		}

		// Creates an FSubsonicGenerator on the wave path, which loops the wave when bLoop is set.
		// A wave has no transmitter, so it takes no InstanceID.
		FCreatedGenerator CreateWaveGenerator(USoundWave& Sound, Audio::FMixerDevice& AudioDevice, bool bLoop)
		{
			// Skip the wave path in non-audio contexts. USoundWave::GetSoundWaveProxy()
			// returns a default-initialized proxy when !FApp::CanEverRenderAudio(), and
			// while the deref is technically safe (TSharedRef is non-null), the data
			// behind it is empty and not useful for playback. Mirror the gate applied
			// elsewhere in this CL for the codec path.
			if (!FApp::CanEverRenderAudio())
			{
				return FCreatedGenerator{ };
			}

			const TSharedRef<const FSoundWaveProxy> Proxy = Sound.GetSoundWaveProxy();
			TSharedRef<FWaveGenerator> WaveGen = MakeShared<FWaveGenerator>(Proxy->GetSoundWaveDataRef(), &AudioDevice);
			return FCreatedGenerator{ .Generator = MakeShared<FSubsonicGenerator>(WaveGen, AudioDevice.GetSampleRate(), bLoop) };
		}

		// Returns true if the instance is fully empty and can be removed from the store.
		bool ClearStaleSoundsOnInstance(FInstanceSources& Instances)
		{
			Instances.ReleasedSources.RemoveAll([](const FReleasedSource& Released)
			{
				return !Released.Source || Released.Source->IsDone();
			});

			if (Instances.ActiveSource != nullptr && Instances.ActiveSource->IsDone())
			{
				Instances.ActiveSource.Reset();
				Instances.Generator.Reset();
				Instances.Transmitter.Reset();
			}

			return Instances.ActiveSource == nullptr && Instances.ReleasedSources.IsEmpty();
		}

		// The sounds of Instances still playing, addressable or released; a source that is done does not count.
		int32 CountPlayingSounds(const FInstanceSources& Instances)
		{
			int32 NumPlaying = Instances.ActiveSource && !Instances.ActiveSource->IsDone() ? 1 : 0;
			for (const FReleasedSource& Released : Instances.ReleasedSources)
			{
				NumPlaying += Released.Source && !Released.Source->IsDone() ? 1 : 0;
			}
			return NumPlaying;
		}

		// Whether the sound started: false while Trigger's MaxCount sounds play, or when no device, generator or free mixer
		// generator source can play it.
		bool PlaySoundOnInstance(
			USubsonicGeneratorSourceDataStore& DataStore,
			FName Name,
			USoundWave& Sound,
			FInstanceSources& InstanceSources,
			FSubsonicRelay& Relay,
			const FGeneratorSourceParameterStore& Params,
			const FGeneratorSourceTrigger& Trigger,
			const FSoundContainerEntryPlaybackMetadata* StackedValues)
		{
			// Sounds that finished since the last tick do not count.
			ClearStaleSoundsOnInstance(InstanceSources);
			const int32 NumPlaying = CountPlayingSounds(InstanceSources);
			if (!Trigger.CanPlay(NumPlaying))
			{
				UE_LOGF(LogSubsonic, Warning,
					"Ignoring play of '%ls' on GeneratorSource '%ls': "
						"%d of its sounds are playing, which is its One Shot Max Count.",
					*Sound.GetName(), *Name.ToString(), NumPlaying)
				return false;
			}

			if (FAudioDeviceManager* AudioDeviceManager = FAudioDeviceManager::Get())
			{
				if (Audio::FMixerDevice* AudioDevice = DataStore.GetMutableMixerDevice())
				{
					UMetaSoundSource* MetaSound = Cast<UMetaSoundSource>(&Sound);
					FCreatedGenerator Created = MetaSound
						? CreateMetaSoundGenerator(*MetaSound, *AudioDevice)
						: CreateWaveGenerator(Sound, *AudioDevice, Trigger.bLoop);
					if (!Created.Generator.IsValid())
					{
						return false;
					}

					// Before any command reaches the generator, so its first parameters already stack with them.
					if (StackedValues)
					{
						Created.Generator->SetStackedValues(*StackedValues);
					}

					TSharedPtr<Audio::IAudioMixerGeneratorSource> NewSource = TSharedPtr<Audio::IAudioMixerGeneratorSource>(AudioDevice->CreateGeneratorSource(Created.Generator.ToSharedRef()).Release());

					// A source the mixer could not allocate, as when every generator source is busy, is done before it plays
					// and would play nothing, so the name keeps the sound it has.
					if (NewSource.IsValid() && NewSource->IsDone())
					{
						UE_LOGF(LogSubsonic, Warning,
							"Ignoring play of '%ls' on GeneratorSource '%ls': the mixer has no free generator source.",
							*Sound.GetName(), *Name.ToString())
						return false;
					}

					if (NewSource.IsValid())
					{
						if (InstanceSources.ActiveSource != nullptr)
						{
							if (InstanceSources.bActiveSourceLoops)
							{
								const USoundBase* DisplacedSound = InstanceSources.Sound.Get();
								if (DisplacedSound && DisplacedSound->IsA<UMetaSoundSource>())
								{
									UE_LOGF(LogSubsonic, Warning,
										"Releasing MetaSound '%ls' on GeneratorSource '%ls': "
											"Sound is not one shot and continued play would result in leaked playback.",
										*DisplacedSound->GetName(), *Name.ToString())
								}

								Relay.EnqueueCommand(FRelayCommand
								{
									.Type = FRelayCommand::EType::Stop,
									.Target = InstanceSources.Generator
								});
							}

							FReleasedSource Released;
							Released.Source = MoveTemp(InstanceSources.ActiveSource);
							Released.Generator = InstanceSources.Generator;
							InstanceSources.ReleasedSources.Add(MoveTemp(Released));
						}

						InstanceSources.Generator = MoveTemp(Created.Generator);
						InstanceSources.Transmitter = MoveTemp(Created.Transmitter);
						InstanceSources.InstanceID = Created.InstanceID;
						InstanceSources.Sound = &Sound;
						InstanceSources.bActiveSourceLoops = Trigger.bLoop;
						InstanceSources.ParameterStore = { };
						Params.MergeInto(InstanceSources.ParameterStore);
						InstanceSources.ApplyParameters(Relay);

						InstanceSources.Generator->SetSource(NewSource.ToWeakPtr());
						Relay.EnqueueCommand(FRelayCommand { FRelayCommand::EType::Play, { } /* payload */, InstanceSources.Generator});

						InstanceSources.ActiveSource = MoveTemp(NewSource);
						return true;
					}
				}
			}

			return false;
		}

		void StopSoundOnInstance(FInstanceSources& Instances, FSubsonicRelay& Relay, TOptional<float> ReleaseTime)
		{
			if (Instances.ActiveSource != nullptr)
			{
				FReleasedSource Released;
				Released.Source = MoveTemp(Instances.ActiveSource);
				Released.Generator = Instances.Generator;
				Instances.ReleasedSources.Add(MoveTemp(Released));

				Relay.EnqueueCommand(FRelayCommand
				{
					.Type = FRelayCommand::EType::Stop,
					.Target = Instances.Generator,
					.ReleaseTime = ReleaseTime
				});

				Instances.Generator.Reset();
				Instances.Transmitter.Reset();
			}
		}

		void StopAllOnInstance(FInstanceSources& Instances, FSubsonicRelay& Relay)
		{
			if (Instances.Generator)
			{
				Relay.EnqueueCommand(FRelayCommand
				{
					.Type = FRelayCommand::EType::Stop,
					.Target = Instances.Generator
				});
			}

			for (FReleasedSource& Released : Instances.ReleasedSources)
			{
				if (Released.Generator)
				{
					Relay.EnqueueCommand(FRelayCommand
					{
						.Type = FRelayCommand::EType::Stop,
						.Target = Released.Generator
					});
				}
			}

			Instances.ActiveSource.Reset();
			Instances.Generator.Reset();
			Instances.Transmitter.Reset();
			Instances.ReleasedSources.Empty();
		}
	} // namespace GeneratorSourceDataStorePrivate

	void FInstanceSources::ApplyParameters(FSubsonicRelay& Relay)
	{
		using namespace GeneratorSourceDataStorePrivate;

		if (!Generator)
		{
			return;
		}

		FGeneratorSourceParameterStore SourceParams;
		TArray<FAudioParameter> TransmitterParams;
		SplitTransmitterParameters(ParameterStore, *Generator, SourceParams, TransmitterParams);

		// Source Params -> render thread via the existing relay command queue.
		if (!SourceParams.IsEmpty())
		{
			TSharedPtr<FGeneratorSourceParameterStore> Payload = MakeShared<FGeneratorSourceParameterStore>(MoveTemp(SourceParams));
			FRelayCommand Cmd;
			Cmd.Type = FRelayCommand::EType::SetParameters;
			Cmd.Payload = MoveTemp(Payload);
			Cmd.Target = Generator;
			Relay.EnqueueCommand(MoveTemp(Cmd));
		}

		// Convert UObject pointers to ProxyData and deliver them through the Sound's parameter transmitter.
		USoundBase* SoundPtr = Sound.Get();
		if (Transmitter.IsValid() && !TransmitterParams.IsEmpty() && SoundPtr)
		{
			SoundPtr->InitParameters(TransmitterParams, FName("Subsonic"));

			TWeakPtr<Audio::IParameterTransmitter> TransmitterWeak = Transmitter;
			FAudioThread::RunCommandOnAudioThread([TransmitterWeak, Params = MoveTemp(TransmitterParams)]() mutable
			{
				if (TSharedPtr<Audio::IParameterTransmitter> Pinned = TransmitterWeak.Pin())
				{
					Pinned->SetParameters(MoveTemp(Params));
				}
			});
		}
	}

	USubsonicGeneratorSourceDataStore::USubsonicGeneratorSourceDataStore()
		: FTickableGameObject(ETickableTickType::Never)
		, Relay(MakeShared<FSubsonicRelay>())
	{
	}

	void USubsonicGeneratorSourceDataStore::Initialize(FSubsystemCollectionBase& Collection)
	{
		Super::Initialize(Collection);
		SetTickableTickType(ETickableTickType::Always);
		PreDeviceDestroyedHandle = FAudioDeviceManagerDelegates::OnPreAudioDeviceDestroyed.AddUObject(this, &USubsonicGeneratorSourceDataStore::OnPreAudioDeviceDestroyed);
	}

	void USubsonicGeneratorSourceDataStore::Deinitialize()
	{
		SetTickableTickType(ETickableTickType::Never);

		FAudioDeviceManagerDelegates::OnPreAudioDeviceDestroyed.Remove(PreDeviceDestroyedHandle);
		PreDeviceDestroyedHandle.Reset();

		StopAllSounds();
		WaveShuffles.Empty();

		Super::Deinitialize();
	}

	void USubsonicGeneratorSourceDataStore::OnPreAudioDeviceDestroyed(Audio::FDeviceId InDeviceId)
	{
		if (InDeviceId == GetAudioDeviceId())
		{
			StopAllSounds();
		}
	}

	void USubsonicGeneratorSourceDataStore::StopAllSounds()
	{
		auto StopAll = [this](FName, FInstanceSources& Instances)
		{
			GeneratorSourceDataStorePrivate::StopAllOnInstance(Instances, *Relay);
		};
		Sources.Empty(StopAll);
	}

	const UScriptStruct* USubsonicGeneratorSourceDataStore::GetAudioHandleType() const
	{
		return FGeneratorSourceHandle::StaticStruct();
	}

	void USubsonicGeneratorSourceDataStore::OnCollectionRegistered(const FCollectionHandle& InHandle)
	{
	}

	void USubsonicGeneratorSourceDataStore::OnCollectionUnregistered(const FCollectionHandle& InHandle)
	{
		for (TMap<FWaveShuffleKey, FSoundContainerShuffle>::TIterator It = WaveShuffles.CreateIterator(); It; ++It)
		{
			if (It.Key().Action.Event.Collection == InHandle)
			{
				It.RemoveCurrent();
			}
		}
	}

	void USubsonicGeneratorSourceDataStore::OnExecutorRegistered(const Core::FSubsonicExecutor& InExecutor)
	{
	}

	void USubsonicGeneratorSourceDataStore::OnExecutorUnregistered(const Core::FSubsonicExecutor& InExecutor)
	{
		const FExecutorScopeKey Key(InExecutor);
		Sources.ForEach(Key, [this](FName, FInstanceSources& Instances)
		{
			GeneratorSourceDataStorePrivate::StopAllOnInstance(Instances, *Relay);
		});
		Sources.Remove(Key);

		for (TMap<FWaveShuffleKey, FSoundContainerShuffle>::TIterator It = WaveShuffles.CreateIterator(); It; ++It)
		{
			if (It.Key().Executor == Key)
			{
				It.RemoveCurrent();
			}
		}
	}

	FSoundContainerShuffle& USubsonicGeneratorSourceDataStore::FindOrAddWaveShuffle(const FExecutorScopeKey& InKey, const Core::FActionHandle& Action)
	{
		return WaveShuffles.FindOrAdd(FWaveShuffleKey{ .Executor = InKey, .Action = Action });
	}

	bool USubsonicGeneratorSourceDataStore::PlaySound(const FExecutorScopeKey& InKey, FName Name, USoundWave& Sound, const FGeneratorSourceParameterStore& Params, const FGeneratorSourceTrigger& Trigger, const FSoundContainerEntryPlaybackMetadata* StackedValues)
	{
		FInstanceSources& Instances = Sources.FindOrAdd(InKey, Name);
		return GeneratorSourceDataStorePrivate::PlaySoundOnInstance(*this, Name, Sound, Instances, *Relay, Params, Trigger, StackedValues);
	}

	void USubsonicGeneratorSourceDataStore::StopSound(const FExecutorScopeKey& InKey, FName Name, TOptional<float> ReleaseTime)
	{
		if (FInstanceSources* Instances = Sources.Find(InKey, Name))
		{
			GeneratorSourceDataStorePrivate::StopSoundOnInstance(*Instances, *Relay, ReleaseTime);
		}
	}

	void USubsonicGeneratorSourceDataStore::SetParameters(const FExecutorScopeKey& InKey, FName SourceName, FGeneratorSourceParameterStore Params)
	{
		if (FInstanceSources* Instances = Sources.Find(InKey, SourceName))
		{
			Instances->ParameterStore = MoveTemp(Params);
			Instances->ApplyParameters(*Relay);
		}
	}

	int32 USubsonicGeneratorSourceDataStore::ReleaseFinishedAndCountPlaying(const FExecutorScopeKey& InKey, FName Name)
	{
		FInstanceSources* Instances = Sources.Find(InKey, Name);
		if (!Instances)
		{
			return 0;
		}

		// As a play does before it counts, so a refusal leaves no finished sound's mixer source allocated until the tick.
		GeneratorSourceDataStorePrivate::ClearStaleSoundsOnInstance(*Instances);
		return GeneratorSourceDataStorePrivate::CountPlayingSounds(*Instances);
	}

	const USoundBase* USubsonicGeneratorSourceDataStore::FindPlayingSound(const FExecutorScopeKey& InKey, FName Name) const
	{
		const FInstanceSources* Instances = Sources.Find(InKey, Name);
		return Instances && Instances->ActiveSource.IsValid() ? Instances->Sound.Get() : nullptr;
	}

	void USubsonicGeneratorSourceDataStore::Tick(float DeltaTime)
	{
		// In editor, the device handle can briefly go invalid during
		// live coding session, so wait to report until a valid mixer
		// device is rebound or the data store is reinitialized.
		if (!GetAudioDeviceHandle().IsValid())
		{
			return;
		}

		if (Audio::FMixerDevice* MixerDevice = GetMutableMixerDevice())
		{
			Relay->Tick(*MixerDevice);
		}

		// Clear stale sounds.
		TArray<TPair<FExecutorScopeKey, FName>> ToRemove;
		Sources.ForEach([&ToRemove](const FExecutorScopeKey& Key, const FName& Name, FInstanceSources& Instances)
		{
			if (GeneratorSourceDataStorePrivate::ClearStaleSoundsOnInstance(Instances))
			{
				ToRemove.Emplace(Key, Name);
			}
		});

		for (const TPair<FExecutorScopeKey, FName>& Entry : ToRemove)
		{
			Sources.Remove(Entry.Key, Entry.Value);
		}
	}

	TStatId USubsonicGeneratorSourceDataStore::GetStatId() const
	{
		RETURN_QUICK_DECLARE_CYCLE_STAT(USubsonicGeneratorSourceDataStore, STATGROUP_Tickables);
	}
}
