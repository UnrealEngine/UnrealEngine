// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreEventSubscribers/SubsonicGeneratorSourceSubscriber.h"

#include "Algo/Transform.h"
#include "AudioDeviceManager.h"
#include "AudioDevice.h"
#include "AudioMixerDevice.h"
#include "Engine/Engine.h"
#include "IAudioMixerGeneratorSource.h"
#include "SubsonicLog.h"
#include "SubsonicSubsystem.h"
#include "SubsonicWaveGenerator.h"
#include "UObject/UObjectGlobals.h"


namespace UE::Subsonic
{
	namespace SubscriberPrivate
	{
		template <typename HandleType>
		Audio::IAudioMixerGeneratorSource* PlaySound(
			USubsonicGeneratorSourceSubscriber& Subscriber,
			USoundWave& Sound,
			const HandleType& InHandle,
			TMap<HandleType, FGeneratorSourceCache>& OutSourceCache,
			FName Name,
			bool bReleaseExisting)
		{
			Audio::IAudioMixerGeneratorSource* ReturnSource = nullptr;

			if (FAudioDeviceManager* AudioDeviceManager = FAudioDeviceManager::Get())
			{
				if (Audio::FMixerDevice* AudioDevice = Subscriber.GetMutableMixerDevice())
				{
					FGeneratorSourceCache& Cache = OutSourceCache.FindOrAdd(InHandle);
					FInstanceSources& InstanceSources = Cache.FindOrAdd(Name);

					TSharedRef<FWaveGenerator> Generator = MakeShared<FWaveGenerator>(Sound.GetSoundWaveProxy()->GetSoundWaveDataRef(), AudioDevice);
					TUniquePtr<Audio::IAudioMixerGeneratorSource> NewSource = AudioDevice->CreateGeneratorSource(Generator);
					if (NewSource.IsValid())
					{
						ReturnSource = NewSource.Get();
						if (InstanceSources.ActiveSource != nullptr)
						{
							InstanceSources.ReleasedSources.Add(MoveTemp(InstanceSources.ActiveSource));
						}

						NewSource->Play();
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

					Instances.ReleasedSources.RemoveAll([](TUniquePtr<Audio::IAudioMixerGeneratorSource>& Source)
						{
							return Source->IsDone();
						});
					if (Instances.ActiveSource != nullptr && Instances.ActiveSource->IsDone())
					{
						Instances.ActiveSource.Reset();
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
			const HandleType& InHandle,
			TMap<HandleType, FGeneratorSourceCache>& OutSourceCache,
			FName Name)
		{
			FGeneratorSourceCache* Cache = OutSourceCache.Find(InHandle);
			if (Cache != nullptr)
			{
				Cache->Remove(Name);
			}
		}
	} // namespace SubscriberPrivate

	USubsonicGeneratorSourceSubscriber::USubsonicGeneratorSourceSubscriber()
		: FTickableGameObject(ETickableTickType::Never)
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

	void USubsonicGeneratorSourceSubscriber::PlaySound(FName Name, USoundWave& Sound, bool bReleaseExisting)
	{
		const int32 FakeHandle = 0;
		SubscriberPrivate::PlaySound(*this, Sound, FakeHandle, GlobalSources, Name, bReleaseExisting);
	}

	void USubsonicGeneratorSourceSubscriber::PlaySound(const FCollectionHandle& InHandle, FName Name, USoundWave& Sound, bool bReleaseExisting)
	{
		SubscriberPrivate::PlaySound(*this, Sound, InHandle, CollectionSources, Name, bReleaseExisting);
	}

	void USubsonicGeneratorSourceSubscriber::PlaySound(const FEventHandle& InHandle, FName Name, USoundWave& Sound, bool bReleaseExisting)
	{
		SubscriberPrivate::PlaySound(*this, Sound, InHandle, EventSources, Name, bReleaseExisting);
	}

	void USubsonicGeneratorSourceSubscriber::PlaySound(const FActionHandle& InHandle, FName Name, USoundWave& Sound, bool bReleaseExisting)
	{
		SubscriberPrivate::PlaySound(*this, Sound, InHandle, ActionSources, Name, bReleaseExisting);
	}

	void USubsonicGeneratorSourceSubscriber::StopSound(FName Name)
	{
		const int32 FakeHandle = 0;
		SubscriberPrivate::StopSound(FakeHandle, GlobalSources, Name);
	}

	void USubsonicGeneratorSourceSubscriber::StopSound(const FCollectionHandle& InHandle, FName Name)
	{
		SubscriberPrivate::StopSound(InHandle, CollectionSources, Name);
	}

	void USubsonicGeneratorSourceSubscriber::StopSound(const FEventHandle& InHandle, FName Name)
	{
		SubscriberPrivate::StopSound(InHandle, EventSources, Name);
	}

	void USubsonicGeneratorSourceSubscriber::StopSound(const FActionHandle& InHandle, FName Name)
	{
		SubscriberPrivate::StopSound(InHandle, ActionSources, Name);
	}

	void USubsonicGeneratorSourceSubscriber::Tick(float DeltaTime)
	{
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
