// Copyright Epic Games, Inc. All Rights Reserved.

#include "StandardEventSubscribers/SubsonicGeneratorSourceSubscriber.h"

#include "Algo/Transform.h"
#include "AudioDevice.h"
#include "AudioDeviceManager.h"
#include "AudioMixerDevice.h"
#include "AudioParameter.h"
#include "AudioThread.h"
#include "Engine/Engine.h"
#include "IAudioMixerGeneratorSource.h"
#include "IAudioParameterTransmitter.h"
#include "MetasoundSource.h"
#include "Misc/App.h"
#include "Sound/SoundBase.h"
#include "StandardEventSubscribers/SubsonicRelay.h"
#include "StructUtils/PropertyBag.h"
#include "SubsonicBuiltInParameters.h"
#include "SubsonicCoreLog.h"
#include "SubsonicGenerator.h"
#include "SubsonicGeneratorSourceParameterStore.h"
#include "SubsonicSubsystem.h"
#include "SubsonicWaveGenerator.h"
#include "UObject/UObjectGlobals.h"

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

		// Built-in source parameter names that route to FSubsonicGenerator's DSP handlers
		// (Volume / PitchShift / HighpassCutoff / LowpassCutoff / FadeOutTime). Anything else
		// goes through the parameter transmitter to the MetaSound graph.
		static bool IsBuiltInDspParam(FName Name)
		{
			return Name == BuiltInParameters::Volume
				|| Name == BuiltInParameters::PitchShift
				|| Name == BuiltInParameters::HighpassCutoff
				|| Name == BuiltInParameters::LowpassCutoff
				|| Name == BuiltInParameters::FadeOutTime;
		}

		// Reconstructs an FAudioParameter from a property-bag descriptor + value. ParamName is
		// the unsanitized name the MetaSound side expects; bag descriptors hold sanitized names,
		// so the caller passes the original name through.
		static bool BagEntryToAudioParameter(
			const FInstancedPropertyBag& Bag,
			const FPropertyBagPropertyDesc& Desc,
			FName UnsanitizedName,
			FAudioParameter& OutParam)
		{
			OutParam = FAudioParameter{ };
			OutParam.ParamName = UnsanitizedName;

			switch (Desc.ValueType)
			{
			case EPropertyBagPropertyType::Float:
			{
				TValueOrError<float, EPropertyBagResult> Value = Bag.GetValueFloat(Desc);
				if (!Value.IsValid())
				{
					return false;
				}
				OutParam.ParamType = EAudioParameterType::Float;
				OutParam.FloatParam = Value.GetValue();
				return true;
			}
			case EPropertyBagPropertyType::Double:
			{
				TValueOrError<double, EPropertyBagResult> Value = Bag.GetValueDouble(Desc);
				if (!Value.IsValid())
				{
					return false;
				}
				OutParam.ParamType = EAudioParameterType::Float;
				OutParam.FloatParam = static_cast<float>(Value.GetValue());
				return true;
			}
			case EPropertyBagPropertyType::Int32:
			{
				TValueOrError<int32, EPropertyBagResult> Value = Bag.GetValueInt32(Desc);
				if (!Value.IsValid())
				{
					return false;
				}
				OutParam.ParamType = EAudioParameterType::Integer;
				OutParam.IntParam = Value.GetValue();
				return true;
			}
			case EPropertyBagPropertyType::Bool:
			{
				TValueOrError<bool, EPropertyBagResult> Value = Bag.GetValueBool(Desc);
				if (!Value.IsValid())
				{
					return false;
				}
				OutParam.ParamType = EAudioParameterType::Boolean;
				OutParam.BoolParam = Value.GetValue();
				return true;
			}
			case EPropertyBagPropertyType::String:
			{
				TValueOrError<FString, EPropertyBagResult> Value = Bag.GetValueString(Desc);
				if (!Value.IsValid())
				{
					return false;
				}
				OutParam.ParamType = EAudioParameterType::String;
				OutParam.StringParam = Value.GetValue();
				return true;
			}
			case EPropertyBagPropertyType::Object:
			{
				TValueOrError<UObject*, EPropertyBagResult> Value = Bag.GetValueObject(Desc);
				if (!Value.IsValid())
				{
					return false;
				}
				OutParam.ParamType = EAudioParameterType::Object;
				OutParam.ObjectParam = Value.GetValue();
				return true;
			}
			default:
				return false;
			}
		}

		// Splits ParameterStore into a DSP-only payload (for the render-thread relay) and an
		// FAudioParameter array (for the FAudioThread transmitter dispatch). Built-in DSP names
		// only land in the DSP bucket when the MetaSound graph does NOT have a matching input;
		// if the graph has the same-named input, the graph wins (transmitter bucket).
		static void SplitBagIntoBuckets(
			const FGeneratorSourceParameterStore& ParameterStore,
			const FSubsonicGenerator& Generator,
			FGeneratorSourceParameterStore& OutDspBucket,
			TArray<FAudioParameter>& OutGraphInputs)
		{
			const FInstancedPropertyBag& Bag = ParameterStore.GetConstParameters();
			const UPropertyBag* BagStruct = Bag.GetPropertyBagStruct();
			if (!BagStruct)
			{
				return;
			}

			const TMap<FName, FSourceParameterInfo>& AllInfo = ParameterStore.GetAllParameterInfo();

			// Bag descriptors carry sanitized names; ParameterInfo is keyed on the original
			// (unsanitized) name. Build a sanitized -> original lookup so we can recover names
			// for reconstructed FAudioParameters.
			TMap<FName, FName> SanitizedToOriginal;
			SanitizedToOriginal.Reserve(AllInfo.Num());
			for (const TPair<FName, FSourceParameterInfo>& Pair : AllInfo)
			{
				SanitizedToOriginal.Add(FInstancedPropertyBag::SanitizePropertyName(Pair.Key), Pair.Key);
			}

			TArray<FPropertyBagPropertyDesc> DspDescs;
			for (const FPropertyBagPropertyDesc& Desc : BagStruct->GetPropertyDescs())
			{
				const FName* OriginalNamePtr = SanitizedToOriginal.Find(Desc.Name);
				const FName OriginalName = OriginalNamePtr ? *OriginalNamePtr : Desc.Name;

				const bool bIsDspName = IsBuiltInDspParam(OriginalName);
				const bool bGraphOverridesName = bIsDspName && Generator.HasGraphInput(OriginalName);

				if (bIsDspName && !bGraphOverridesName)
				{
					DspDescs.Add(Desc);
					continue;
				}

				FAudioParameter Param;
				if (BagEntryToAudioParameter(Bag, Desc, OriginalName, Param))
				{
					OutGraphInputs.Add(MoveTemp(Param));
				}
			}

			if (!DspDescs.IsEmpty())
			{
				OutDspBucket.Parameters.AddProperties(DspDescs);
				OutDspBucket.Parameters.CopyMatchingValuesByName(Bag);
			}
		}

		// Result of CreateGenerator: the generator + (for MetaSounds) the paired transmitter,
		// plus the InstanceID that wired the two together via the Router.
		struct FCreatedGenerator
		{
			TSharedPtr<FSubsonicGenerator> Generator;
			TSharedPtr<Audio::IParameterTransmitter> Transmitter;
			uint64 InstanceID = 0;
		};

		// Creates an FSubsonicGenerator from a USoundWave, using the MetaSound path if the
		// sound is a UMetaSoundSource (in which case a paired parameter transmitter is also
		// created), otherwise the wave path.
		FCreatedGenerator CreateGenerator(USoundWave& Sound, Audio::FMixerDevice& AudioDevice)
		{
			FCreatedGenerator Result;
			Result.InstanceID = NextInstanceID.fetch_add(1, std::memory_order_relaxed);

			const float SampleRate = AudioDevice.GetSampleRate();

			if (UMetaSoundSource* MetaSound = Cast<UMetaSoundSource>(&Sound))
			{
				// Ensure the MetaSound graph is registered and compiled.
				MetaSound->InitResources();

				FSoundGeneratorInitParams InitParams;
				InitParams.AudioDeviceID = AudioDevice.DeviceID;
				InitParams.SampleRate = SampleRate;
				InitParams.AudioMixerNumOutputFrames = AudioDevice.GetNumOutputFrames();
				InitParams.NumChannels = MetaSound->NumChannels;
				InitParams.NumFramesPerCallback = AudioDevice.GetNumOutputFrames();
				InitParams.AudioComponentId = 0;
				InitParams.InstanceID = Result.InstanceID;
				InitParams.bIsPreviewSound = false;

				TArray<FAudioParameter> DefaultParams;
				MetaSound->InitParameters(DefaultParams, NAME_None);
				ISoundGeneratorPtr MSGenPtr = MetaSound->CreateSoundGenerator(InitParams, MoveTemp(DefaultParams));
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
				Result.Transmitter = MetaSound->CreateParameterTransmitter(MoveTemp(TransmitterParams));

				Result.Generator = MakeShared<FSubsonicGenerator>(MSGenPtr, SampleRate);
				return Result;
			}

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
			Result.Generator = MakeShared<FSubsonicGenerator>(WaveGen, SampleRate);
			return Result;
		}

		void PlaySoundOnInstance(
			USubsonicGeneratorSourceSubscriber& Subscriber,
			USoundWave& Sound,
			FInstanceSources& InstanceSources,
			FSubsonicRelay& Relay,
			const FGeneratorSourceParameterStore& Params,
			bool bReleaseExisting)
		{
			if (FAudioDeviceManager* AudioDeviceManager = FAudioDeviceManager::Get())
			{
				if (Audio::FMixerDevice* AudioDevice = Subscriber.GetMutableMixerDevice())
				{
					FCreatedGenerator Created = CreateGenerator(Sound, *AudioDevice);
					if (!Created.Generator.IsValid())
					{
						return;
					}

					TSharedPtr<Audio::IAudioMixerGeneratorSource> NewSource = TSharedPtr<Audio::IAudioMixerGeneratorSource>(AudioDevice->CreateGeneratorSource(Created.Generator.ToSharedRef()).Release());
					if (NewSource.IsValid())
					{
						if (InstanceSources.ActiveSource != nullptr)
						{
							FReleasedSource Released;
							Released.Source = MoveTemp(InstanceSources.ActiveSource);
							Released.Generator = InstanceSources.Generator;
							InstanceSources.ReleasedSources.Add(MoveTemp(Released));
						}

						InstanceSources.Generator = MoveTemp(Created.Generator);
						InstanceSources.Transmitter = MoveTemp(Created.Transmitter);
						InstanceSources.InstanceID = Created.InstanceID;
						InstanceSources.Sound = &Sound;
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

		void StopSoundOnInstance(FInstanceSources& Instances, FSubsonicRelay& Relay)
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
					.Target = Instances.Generator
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

		// Returns true if the instance is fully empty and can be removed from the store.
		bool ClearStaleSoundsOnInstance(FInstanceSources& Instances)
		{
			Instances.ReleasedSources.RemoveAll([](const FReleasedSource& Released)
			{
				return !Released.Generator || Released.Generator->GetSource() == nullptr;
			});

			if (Instances.ActiveSource != nullptr && Instances.Generator && Instances.Generator->GetSource() == nullptr)
			{
				Instances.ActiveSource.Reset();
				Instances.Generator.Reset();
				Instances.Transmitter.Reset();
			}

			return Instances.ActiveSource == nullptr && Instances.ReleasedSources.IsEmpty();
		}
	} // namespace SubscriberPrivate

	void FInstanceSources::ApplyParameters(FSubsonicRelay& Relay)
	{
		using namespace SubscriberPrivate;

		if (!Generator)
		{
			return;
		}

		FGeneratorSourceParameterStore DspBucket;
		TArray<FAudioParameter> GraphInputs;
		SplitBagIntoBuckets(ParameterStore, *Generator, DspBucket, GraphInputs);

		// DSP bucket -> render thread via the existing relay command queue.
		if (!DspBucket.IsEmpty())
		{
			TSharedPtr<FGeneratorSourceParameterStore> Payload = MakeShared<FGeneratorSourceParameterStore>(MoveTemp(DspBucket));
			FRelayCommand Cmd;
			Cmd.Type = FRelayCommand::EType::SetParameters;
			Cmd.Payload = MoveTemp(Payload);
			Cmd.Target = Generator;
			Relay.EnqueueCommand(MoveTemp(Cmd));
		}

		// Graph inputs -> FAudioThread via the parameter transmitter. Skip when there's no
		// transmitter (wave-only Sound) or no graph-input candidates.
		if (!Transmitter.IsValid() || GraphInputs.IsEmpty())
		{
			return;
		}

		USoundBase* SoundPtr = Sound.Get();
		if (!SoundPtr)
		{
			return;
		}

		// Game thread: convert UObject pointers to ProxyData. After this, ObjectParam is
		// cleared and ObjectProxies is populated, so the audio thread never touches UObjects.
		SoundPtr->InitParameters(GraphInputs, FName("Subsonic"));

		TWeakPtr<Audio::IParameterTransmitter> TransmitterWeak = Transmitter;
		FAudioThread::RunCommandOnAudioThread([TransmitterWeak, Params = MoveTemp(GraphInputs)]() mutable
		{
			if (TSharedPtr<Audio::IParameterTransmitter> Pinned = TransmitterWeak.Pin())
			{
				Pinned->SetParameters(MoveTemp(Params));
			}
		});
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

		auto StopAll = [this](FName, FInstanceSources& Instances)
		{
			SubscriberPrivate::StopAllOnInstance(Instances, *Relay);
		};
		SourcesDataStore.Empty(StopAll);

		Super::Deinitialize();
	}

	void USubsonicGeneratorSourceSubscriber::OnCollectionRegistered(const FCollectionHandle& InHandle)
	{
	}

	void USubsonicGeneratorSourceSubscriber::OnCollectionUnregistered(const FCollectionHandle& InHandle)
	{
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
	}

	void USubsonicGeneratorSourceSubscriber::PlaySound(FName Name, USoundWave& Sound, const FGeneratorSourceParameterStore& Params, bool bReleaseExisting)
	{
		FInstanceSources& Instances = SourcesDataStore.FindOrAdd(Name);
		SubscriberPrivate::PlaySoundOnInstance(*this, Sound, Instances, *Relay, Params, bReleaseExisting);
	}

	void USubsonicGeneratorSourceSubscriber::PlaySound(const FExecutorScopeKey& InKey, FName Name, USoundWave& Sound, const FGeneratorSourceParameterStore& Params, bool bReleaseExisting)
	{
		FInstanceSources& Instances = SourcesDataStore.FindOrAdd(InKey, Name);
		SubscriberPrivate::PlaySoundOnInstance(*this, Sound, Instances, *Relay, Params, bReleaseExisting);
	}

	void USubsonicGeneratorSourceSubscriber::StopSound(FName Name)
	{
		if (FInstanceSources* Instances = SourcesDataStore.Find(Name))
		{
			SubscriberPrivate::StopSoundOnInstance(*Instances, *Relay);
		}
	}

	void USubsonicGeneratorSourceSubscriber::StopSound(const FExecutorScopeKey& InKey, FName Name)
	{
		if (FInstanceSources* Instances = SourcesDataStore.Find(InKey, Name))
		{
			SubscriberPrivate::StopSoundOnInstance(*Instances, *Relay);
		}
	}

#if WITH_EDITOR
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
#endif // WITH_EDITOR

	void USubsonicGeneratorSourceSubscriber::Tick(float DeltaTime)
	{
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
