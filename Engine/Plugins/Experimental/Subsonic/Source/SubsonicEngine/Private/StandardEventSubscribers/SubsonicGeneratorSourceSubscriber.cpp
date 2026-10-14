// Copyright Epic Games, Inc. All Rights Reserved.

#include "StandardEventSubscribers/SubsonicGeneratorSourceSubscriber.h"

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
#include "StandardEventSubscribers/SubsonicRelay.h"
#include "StructUtils/PropertyBag.h"
#include "SubsonicAudioParameterConversion.h"
#include "SubsonicCoreLog.h"
#include "SubsonicGenerator.h"
#include "SubsonicGeneratorSourceParameterStore.h"
#include "SubsonicSubsystem.h"
#include "SubsonicWaveGenerator.h"
#include "UObject/UObjectGlobals.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(SubsonicGeneratorSourceSubscriber)

#include <atomic>


namespace UE::Subsonic
{
	namespace SubscriberPrivate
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

		void PlaySoundOnInstance(
			USubsonicGeneratorSourceSubscriber& Subscriber,
			FName Name,
			USoundWave& Sound,
			FInstanceSources& InstanceSources,
			FSubsonicRelay& Relay,
			const FGeneratorSourceParameterStore& Params,
			const FGeneratorSourceTrigger& Trigger)
		{
			// Sounds that finished since the last tick do not count.
			ClearStaleSoundsOnInstance(InstanceSources);
			const int32 NumPlaying = (InstanceSources.ActiveSource ? 1 : 0) + InstanceSources.ReleasedSources.Num();
			if (!Trigger.CanPlay(NumPlaying))
			{
				UE_LOGF(LogSubsonic, Warning,
					"Ignoring play of '%ls' on GeneratorSource '%ls': "
						"%d of its sounds are playing, which is its One Shot Max Count.",
					*Sound.GetName(), *Name.ToString(), NumPlaying)
				return;
			}

			if (FAudioDeviceManager* AudioDeviceManager = FAudioDeviceManager::Get())
			{
				if (Audio::FMixerDevice* AudioDevice = Subscriber.GetMutableMixerDevice())
				{
					UMetaSoundSource* MetaSound = Cast<UMetaSoundSource>(&Sound);
					FCreatedGenerator Created = MetaSound
						? CreateMetaSoundGenerator(*MetaSound, *AudioDevice)
						: CreateWaveGenerator(Sound, *AudioDevice, Trigger.bLoop);
					if (!Created.Generator.IsValid())
					{
						return;
					}

					TSharedPtr<Audio::IAudioMixerGeneratorSource> NewSource = TSharedPtr<Audio::IAudioMixerGeneratorSource>(AudioDevice->CreateGeneratorSource(Created.Generator.ToSharedRef()).Release());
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
					}
				}
			}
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
	} // namespace SubscriberPrivate

	void FInstanceSources::ApplyParameters(FSubsonicRelay& Relay)
	{
		using namespace SubscriberPrivate;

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

	USubsonicGeneratorSourceSubscriber::USubsonicGeneratorSourceSubscriber()
		: FTickableGameObject(ETickableTickType::Never)
		, Relay(MakeShared<FSubsonicRelay>())
	{
	}

	void USubsonicGeneratorSourceSubscriber::Initialize(FSubsystemCollectionBase& Collection)
	{
		Super::Initialize(Collection);
		SetTickableTickType(ETickableTickType::Always);
	}

	void USubsonicGeneratorSourceSubscriber::Deinitialize()
	{
		SetTickableTickType(ETickableTickType::Never);

		StopAllSounds();
		WaveShuffles.Empty();

		Super::Deinitialize();
	}

	void USubsonicGeneratorSourceSubscriber::StopAllSounds()
	{
		auto StopAll = [this](FName, FInstanceSources& Instances)
		{
			SubscriberPrivate::StopAllOnInstance(Instances, *Relay);
		};
		SourcesDataStore.Empty(StopAll);
	}

	void USubsonicGeneratorSourceSubscriber::OnCollectionRegistered(const FCollectionHandle& InHandle)
	{
	}

	void USubsonicGeneratorSourceSubscriber::OnCollectionUnregistered(const FCollectionHandle& InHandle)
	{
		for (TMap<FWaveShuffleKey, FGeneratorSourceWaveShuffle>::TIterator It = WaveShuffles.CreateIterator(); It; ++It)
		{
			if (It.Key().Action.Event.Collection == InHandle)
			{
				It.RemoveCurrent();
			}
		}
	}

	void USubsonicGeneratorSourceSubscriber::OnExecutorRegistered(const Core::FSubsonicExecutor& InExecutor)
	{
	}

	void USubsonicGeneratorSourceSubscriber::OnExecutorUnregistered(const Core::FSubsonicExecutor& InExecutor)
	{
		const FExecutorScopeKey Key(InExecutor);
		SourcesDataStore.ForEach(Key, [this](FName, FInstanceSources& Instances)
		{
			SubscriberPrivate::StopAllOnInstance(Instances, *Relay);
		});
		SourcesDataStore.Remove(Key);

		for (TMap<FWaveShuffleKey, FGeneratorSourceWaveShuffle>::TIterator It = WaveShuffles.CreateIterator(); It; ++It)
		{
			if (It.Key().Scope == Key)
			{
				It.RemoveCurrent();
			}
		}
	}

	FGeneratorSourceWaveShuffle& USubsonicGeneratorSourceSubscriber::FindOrAddWaveShuffle(const FExecutorScopeKey& InKey, const Core::FActionHandle& Action)
	{
		return WaveShuffles.FindOrAdd(FWaveShuffleKey{ .Scope = InKey, .Action = Action });
	}

	void USubsonicGeneratorSourceSubscriber::PlaySound(FName Name, USoundWave& Sound, const FGeneratorSourceParameterStore& Params, const FGeneratorSourceTrigger& Trigger)
	{
		FInstanceSources& Instances = SourcesDataStore.FindOrAdd(Name);
		SubscriberPrivate::PlaySoundOnInstance(*this, Name, Sound, Instances, *Relay, Params, Trigger);
	}

	void USubsonicGeneratorSourceSubscriber::PlaySound(const FExecutorScopeKey& InKey, FName Name, USoundWave& Sound, const FGeneratorSourceParameterStore& Params, const FGeneratorSourceTrigger& Trigger)
	{
		FInstanceSources& Instances = SourcesDataStore.FindOrAdd(InKey, Name);
		SubscriberPrivate::PlaySoundOnInstance(*this, Name, Sound, Instances, *Relay, Params, Trigger);
	}

	void USubsonicGeneratorSourceSubscriber::StopSound(FName Name, TOptional<float> ReleaseTime)
	{
		if (FInstanceSources* Instances = SourcesDataStore.Find(Name))
		{
			SubscriberPrivate::StopSoundOnInstance(*Instances, *Relay, ReleaseTime);
		}
	}

	void USubsonicGeneratorSourceSubscriber::StopSound(const FExecutorScopeKey& InKey, FName Name, TOptional<float> ReleaseTime)
	{
		if (FInstanceSources* Instances = SourcesDataStore.Find(InKey, Name))
		{
			SubscriberPrivate::StopSoundOnInstance(*Instances, *Relay, ReleaseTime);
		}
	}

	void USubsonicGeneratorSourceSubscriber::SetParameters(FName SourceName, FGeneratorSourceParameterStore Params)
	{
		if (FInstanceSources* Instances = SourcesDataStore.Find(SourceName))
		{
			Instances->ParameterStore = MoveTemp(Params);
			Instances->ApplyParameters(*Relay);
		}
	}

	void USubsonicGeneratorSourceSubscriber::SetParameters(const FExecutorScopeKey& InKey, FName SourceName, FGeneratorSourceParameterStore Params)
	{
		if (FInstanceSources* Instances = SourcesDataStore.Find(InKey, SourceName))
		{
			Instances->ParameterStore = MoveTemp(Params);
			Instances->ApplyParameters(*Relay);
		}
	}

	void USubsonicGeneratorSourceSubscriber::Tick(float DeltaTime)
	{
		// In editor, the device handle can briefly go invalid during
		// live coding session, so wait to report until a valid mixer
		// device is rebound or the subscriber is reinitialized.
		if (!GetAudioDeviceHandle().IsValid())
		{
			return;
		}

		if (Audio::FMixerDevice* MixerDevice = GetMutableMixerDevice())
		{
			Relay->Tick(*MixerDevice);
		}

		// Clear stale sounds at global scope.
		TArray<FName> GlobalNamesToClear;
		SourcesDataStore.ForEach([&GlobalNamesToClear](FName Name, FInstanceSources& Instances)
		{
			if (SubscriberPrivate::ClearStaleSoundsOnInstance(Instances))
			{
				GlobalNamesToClear.Add(Name);
			}
		});

		for (FName Name : GlobalNamesToClear)
		{
			SourcesDataStore.Remove(Name);
		}

		// Clear stale sounds at executor scope.
		TArray<TPair<FExecutorScopeKey, FName>> ToRemove;
		SourcesDataStore.ForEach([&ToRemove](const FExecutorScopeKey& Key, const FName& Name, FInstanceSources& Instances)
		{
			if (SubscriberPrivate::ClearStaleSoundsOnInstance(Instances))
			{
				ToRemove.Emplace(Key, Name);
			}
		});

		for (const TPair<FExecutorScopeKey, FName>& Entry : ToRemove)
		{
			SourcesDataStore.Remove(Entry.Key, Entry.Value);
		}
	}

	TStatId USubsonicGeneratorSourceSubscriber::GetStatId() const
	{
		RETURN_QUICK_DECLARE_CYCLE_STAT(USubsonicGeneratorSourceSubscriber, STATGROUP_Tickables);
	}
}
