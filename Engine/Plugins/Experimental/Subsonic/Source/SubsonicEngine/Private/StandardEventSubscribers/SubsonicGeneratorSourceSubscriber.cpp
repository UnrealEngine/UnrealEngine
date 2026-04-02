// Copyright Epic Games, Inc. All Rights Reserved.

#include "StandardEventSubscribers/SubsonicGeneratorSourceSubscriber.h"

#include "Algo/Transform.h"
#include "AudioDevice.h"
#include "AudioDeviceManager.h"
#include "AudioMixerDevice.h"
#include "Engine/Engine.h"
#include "IAudioMixerGeneratorSource.h"
#include "MetasoundSource.h"
#include "StandardEventSubscribers/SubsonicRelay.h"
#include "SubsonicCoreLog.h"
#include "SubsonicGenerator.h"
#include "SubsonicSubsystem.h"
#include "SubsonicWaveGenerator.h"
#include "UObject/UObjectGlobals.h"


namespace UE::Subsonic
{
	void FInstanceSources::ApplyParameters(FSubsonicRelay& Relay)
	{
		if (!Generator)
		{
			return;
		}

		// Always allocate a fresh merged store - the audio thread owns its TSharedPtr.
		TSharedPtr<FSubsonicParameterStore> Merged = MakeShared<FSubsonicParameterStore>();
		Merged->MergeFrom(AuthoredParams);
		Merged->MergeFrom(RuntimeParams);

		// Enqueue for the audio thread via the relay's global command queue.
		FRelayCommand Cmd;
		Cmd.Type = FRelayCommand::EType::SetParameters;
		Cmd.Params = MoveTemp(Merged);
		Cmd.Target = Generator;
		Relay.EnqueueCommand(MoveTemp(Cmd));
	}

	namespace SubscriberPrivate
	{
		// Creates an FSubsonicGenerator from a USoundWave, using the MetaSound path
		// if the sound is a UMetaSoundSource, otherwise the wave path.
		TSharedPtr<FSubsonicGenerator> CreateGenerator(USoundWave& Sound, Audio::FMixerDevice& AudioDevice)
		{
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
				InitParams.InstanceID = 0;
				InitParams.bIsPreviewSound = false;

				TArray<FAudioParameter> DefaultParams;
				MetaSound->InitParameters(DefaultParams, NAME_None);
				ISoundGeneratorPtr MSGenPtr = MetaSound->CreateSoundGenerator(InitParams, MoveTemp(DefaultParams));
				if (!MSGenPtr.IsValid())
				{
					return nullptr;
				}

				return MakeShared<FSubsonicGenerator>(MSGenPtr, SampleRate);
			}

			TSharedRef<FWaveGenerator> WaveGen = MakeShared<FWaveGenerator>(Sound.CreateSoundWaveProxy(), &AudioDevice);
			return MakeShared<FSubsonicGenerator>(WaveGen, SampleRate);
		}

		template <typename HandleType>
		Audio::IAudioMixerGeneratorSource* PlaySound(
			USubsonicGeneratorSourceSubscriber& Subscriber,
			USoundWave& Sound,
			const HandleType& InHandle,
			TMap<HandleType, FGeneratorSourceCache>& OutSourceCache,
			FName Name,
			const FSubsonicParameterStore& Params,
			FSubsonicRelay& Relay,
			bool bReleaseExisting)
		{
			Audio::IAudioMixerGeneratorSource* ReturnSource = nullptr;

			if (FAudioDeviceManager* AudioDeviceManager = FAudioDeviceManager::Get())
			{
				if (Audio::FMixerDevice* AudioDevice = Subscriber.GetMutableMixerDevice())
				{
					TSharedPtr<FSubsonicGenerator> Generator = CreateGenerator(Sound, *AudioDevice);
					if (!Generator.IsValid())
					{
						return nullptr;
					}

					FGeneratorSourceCache& Cache = OutSourceCache.FindOrAdd(InHandle);
					FInstanceSources& InstanceSources = Cache.FindOrAdd(Name);

					TUniquePtr<Audio::IAudioMixerGeneratorSource> NewSource = AudioDevice->CreateGeneratorSource(Generator.ToSharedRef());
					if (NewSource.IsValid())
					{
						ReturnSource = NewSource.Get();
						if (InstanceSources.ActiveSource != nullptr)
						{
							FReleasedSource Released;
							Released.Source = MoveTemp(InstanceSources.ActiveSource);
							Released.Generator = InstanceSources.Generator;
							InstanceSources.ReleasedSources.Add(MoveTemp(Released));
						}

						InstanceSources.Generator = Generator;
						InstanceSources.AuthoredParams = Params;
						InstanceSources.RuntimeParams.Reset();
						InstanceSources.ApplyParameters(Relay);

						Generator->SetSource(NewSource.Get());
						Relay.EnqueueCommand(FRelayCommand{ FRelayCommand::EType::Play, nullptr, Generator });
						InstanceSources.ActiveSource = MoveTemp(NewSource);
					}
				}
			}

			return ReturnSource;
		}

		template <typename HandleType>
		void ClearStaleSounds(TMap<HandleType, FGeneratorSourceCache>& SourceCache)
		{
			TArray<HandleType> HandlesToClear;

			for (TPair<HandleType, FGeneratorSourceCache>& CacheItem : SourceCache)
			{
				TArray<FName> NamesToClear;
				for (TPair<FName, FInstanceSources>& SourcesItem : CacheItem.Value)
				{
					FInstanceSources& Instances = SourcesItem.Value;

					Instances.ReleasedSources.RemoveAll([](const FReleasedSource& Released)
						{
							return !Released.Generator || Released.Generator->GetSource() == nullptr;
						});
					if (Instances.ActiveSource != nullptr && Instances.Generator && Instances.Generator->GetSource() == nullptr)
					{
						Instances.ActiveSource.Reset();
						Instances.Generator.Reset();
					}
					if (Instances.ActiveSource == nullptr && Instances.ReleasedSources.IsEmpty())
					{
						NamesToClear.Add(SourcesItem.Key);
					}
				}

				for (FName Name : NamesToClear)
				{
					CacheItem.Value.Remove(Name);
				}
				if (CacheItem.Value.IsEmpty())
				{
					HandlesToClear.Add(CacheItem.Key);
				}
			}

			for (HandleType Handle : HandlesToClear)
			{
				SourceCache.Remove(Handle);
			}
		}

		template <typename HandleType>
		void StopSound(
			FSubsonicRelay& Relay,
			const HandleType& InHandle,
			TMap<HandleType, FGeneratorSourceCache>& OutSourceCache,
			FName Name)
		{
			FGeneratorSourceCache* Cache = OutSourceCache.Find(InHandle);
			if (Cache != nullptr)
			{
				if (FInstanceSources* Instances = Cache->Find(Name))
				{
					if (Instances->ActiveSource != nullptr)
					{
						FReleasedSource Released;
						Released.Source = MoveTemp(Instances->ActiveSource);
						Released.Generator = Instances->Generator;
						Instances->ReleasedSources.Add(MoveTemp(Released));

						Relay.EnqueueCommand(FRelayCommand{
							FRelayCommand::EType::Stop, nullptr, Instances->Generator
						});

						Instances->Generator.Reset();
					}
				}
			}
		}

		template <typename HandleType>
		void SetParameters(
			FSubsonicRelay& Relay,
			const HandleType& InHandle,
			TMap<HandleType, FGeneratorSourceCache>& SourceCache,
			FName SourceName,
			const FSubsonicParameterStore& Params)
		{
			if (FGeneratorSourceCache* Cache = SourceCache.Find(InHandle))
			{
				if (FInstanceSources* Instances = Cache->Find(SourceName))
				{
					Instances->RuntimeParams.MergeFrom(Params);
					Instances->ApplyParameters(Relay);
				}
			}
		}

		template <typename HandleType>
		void SetAuthoredParameters(
			FSubsonicRelay& Relay,
			const HandleType& InHandle,
			TMap<HandleType, FGeneratorSourceCache>& SourceCache,
			FName SourceName,
			const FSubsonicParameterStore& Params)
		{
			if (FGeneratorSourceCache* Cache = SourceCache.Find(InHandle))
			{
				if (FInstanceSources* Instances = Cache->Find(SourceName))
				{
					Instances->AuthoredParams = Params;
					Instances->ApplyParameters(Relay);
				}
			}
		}
	} // namespace SubscriberPrivate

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

		GlobalSources.Reset();
		CollectionSources.Reset();
		EventSources.Reset();
		ActionSources.Reset();

		Super::Deinitialize();
	}

	void USubsonicGeneratorSourceSubscriber::OnCollectionRegistered(const FCollectionHandle& InHandle)
	{
	}

	void USubsonicGeneratorSourceSubscriber::OnCollectionUnregistered(const FCollectionHandle& InHandle)
	{
		CollectionSources.Remove(InHandle);
	}

	void USubsonicGeneratorSourceSubscriber::PlaySound(FName Name, USoundWave& Sound, const FSubsonicParameterStore& Params, bool bReleaseExisting)
	{
		const int32 FakeHandle = 0;
		SubscriberPrivate::PlaySound(*this, Sound, FakeHandle, GlobalSources, Name, Params, *Relay, bReleaseExisting);
	}

	void USubsonicGeneratorSourceSubscriber::PlaySound(const FCollectionHandle& InHandle, FName Name, USoundWave& Sound, const FSubsonicParameterStore& Params, bool bReleaseExisting)
	{
		SubscriberPrivate::PlaySound(*this, Sound, InHandle, CollectionSources, Name, Params, *Relay, bReleaseExisting);
	}

	void USubsonicGeneratorSourceSubscriber::PlaySound(const FEventHandle& InHandle, FName Name, USoundWave& Sound, const FSubsonicParameterStore& Params, bool bReleaseExisting)
	{
		SubscriberPrivate::PlaySound(*this, Sound, InHandle, EventSources, Name, Params, *Relay, bReleaseExisting);
	}

	void USubsonicGeneratorSourceSubscriber::PlaySound(const FActionHandle& InHandle, FName Name, USoundWave& Sound, const FSubsonicParameterStore& Params, bool bReleaseExisting)
	{
		SubscriberPrivate::PlaySound(*this, Sound, InHandle, ActionSources, Name, Params, *Relay, bReleaseExisting);
	}

	void USubsonicGeneratorSourceSubscriber::StopSound(FName Name)
	{
		const int32 FakeHandle = 0;
		SubscriberPrivate::StopSound(*Relay, FakeHandle, GlobalSources, Name);
	}

	void USubsonicGeneratorSourceSubscriber::StopSound(const FCollectionHandle& InHandle, FName Name)
	{
		SubscriberPrivate::StopSound(*Relay, InHandle, CollectionSources, Name);
	}

	void USubsonicGeneratorSourceSubscriber::StopSound(const FEventHandle& InHandle, FName Name)
	{
		SubscriberPrivate::StopSound(*Relay, InHandle, EventSources, Name);
	}

	void USubsonicGeneratorSourceSubscriber::StopSound(const FActionHandle& InHandle, FName Name)
	{
		SubscriberPrivate::StopSound(*Relay, InHandle, ActionSources, Name);
	}

	void USubsonicGeneratorSourceSubscriber::SetParameters(FName SourceName, const FSubsonicParameterStore& Params)
	{
		const int32 FakeHandle = 0;
		SubscriberPrivate::SetParameters(*Relay, FakeHandle, GlobalSources, SourceName, Params);
	}

	void USubsonicGeneratorSourceSubscriber::SetParameters(const FCollectionHandle& InHandle, FName SourceName, const FSubsonicParameterStore& Params)
	{
		SubscriberPrivate::SetParameters(*Relay, InHandle, CollectionSources, SourceName, Params);
	}

	void USubsonicGeneratorSourceSubscriber::SetParameters(const FEventHandle& InHandle, FName SourceName, const FSubsonicParameterStore& Params)
	{
		SubscriberPrivate::SetParameters(*Relay, InHandle, EventSources, SourceName, Params);
	}

	void USubsonicGeneratorSourceSubscriber::SetParameters(const FActionHandle& InHandle, FName SourceName, const FSubsonicParameterStore& Params)
	{
		SubscriberPrivate::SetParameters(*Relay, InHandle, ActionSources, SourceName, Params);
	}

	void USubsonicGeneratorSourceSubscriber::SetAuthoredParameters(FName SourceName, const FSubsonicParameterStore& Params)
	{
		const int32 FakeHandle = 0;
		SubscriberPrivate::SetAuthoredParameters(*Relay, FakeHandle, GlobalSources, SourceName, Params);
	}

	void USubsonicGeneratorSourceSubscriber::SetAuthoredParameters(const FCollectionHandle& InHandle, FName SourceName, const FSubsonicParameterStore& Params)
	{
		SubscriberPrivate::SetAuthoredParameters(*Relay, InHandle, CollectionSources, SourceName, Params);
	}

	void USubsonicGeneratorSourceSubscriber::SetAuthoredParameters(const FEventHandle& InHandle, FName SourceName, const FSubsonicParameterStore& Params)
	{
		SubscriberPrivate::SetAuthoredParameters(*Relay, InHandle, EventSources, SourceName, Params);
	}

	void USubsonicGeneratorSourceSubscriber::SetAuthoredParameters(const FActionHandle& InHandle, FName SourceName, const FSubsonicParameterStore& Params)
	{
		SubscriberPrivate::SetAuthoredParameters(*Relay, InHandle, ActionSources, SourceName, Params);
	}

	void USubsonicGeneratorSourceSubscriber::Tick(float DeltaTime)
	{
		if (Audio::FMixerDevice* MixerDevice = GetMutableMixerDevice())
		{
			Relay->Tick(*MixerDevice);
		}

		SubscriberPrivate::ClearStaleSounds(GlobalSources);
		SubscriberPrivate::ClearStaleSounds(CollectionSources);
		SubscriberPrivate::ClearStaleSounds(EventSources);
		SubscriberPrivate::ClearStaleSounds(ActionSources);
	}

	TStatId USubsonicGeneratorSourceSubscriber::GetStatId() const
	{
		RETURN_QUICK_DECLARE_CYCLE_STAT(USubsonicGeneratorSourceSubscriber, STATGROUP_Tickables);
	}
}
