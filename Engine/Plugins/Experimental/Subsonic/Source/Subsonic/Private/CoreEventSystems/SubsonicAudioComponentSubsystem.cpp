// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreEventSystems/SubsonicAudioComponentSubsystem.h"

#include "Algo/Transform.h"
#include "AudioDeviceManager.h"
#include "AudioDevice.h"
#include "Engine/Engine.h"
#include "SubsonicLog.h"
#include "SubsonicSubsystem.h"
#include "UObject/UObjectGlobals.h"


namespace UE::Subsonic
{
	namespace SubsystemPrivate
	{
		UAudioComponent* CreateComponent(USubsonicAudioComponentSubsystem& Subsystem, FName Name)
		{
			const FName ComponentName = MakeUniqueObjectName(&Subsystem, UAudioComponent::StaticClass(), Name);
			UAudioComponent* NewComponent = NewObject<UAudioComponent>(&Subsystem, ComponentName);

			check(NewComponent);
			NewComponent->AudioDeviceID = Subsystem.GetAudioDeviceId();
			NewComponent->bAutoDestroy = true;
			NewComponent->bIsUISound = true;
			NewComponent->bAllowSpatialization = false;
			NewComponent->bReverb = false;
			NewComponent->bCenterChannelOnly = false;

			return NewComponent;
		}

		UAudioComponent* AddCacheComponent(USubsonicAudioComponentSubsystem& Subsystem, FInstanceAudioComponents& InstanceComponents, FName Name, bool bReleaseExisting, bool& bOutStoppedComponent)
		{
			bOutStoppedComponent = false;

			if (bReleaseExisting)
			{
				if (UAudioComponent* Component = InstanceComponents.ActiveComponent.Get(); Component && Component->IsPlaying())
				{
					if (USoundBase* Sound = Component->GetSound(); Sound && !Sound->IsOneShot())
					{
						bOutStoppedComponent = true;
						Component->Stop();
					}
				}

				InstanceComponents.ReleaseComponent();
			}

			TStrongObjectPtr<UAudioComponent>& ComponentRef = InstanceComponents.ActiveComponent;
			if (!ComponentRef.IsValid())
			{
				ComponentRef.Reset(CreateComponent(Subsystem, Name));
			}

			return ComponentRef.Get();
		}

		template <typename HandleType>
		UAudioComponent* AddCacheComponent(
			USubsonicAudioComponentSubsystem& Subsystem,
			const HandleType& InHandle,
			TMap<HandleType, FAudioComponentsCache>& OutComponentCache,
			FName Name,
			bool bReleaseExisting)
		{
			UAudioComponent* CacheComponent = nullptr;

			if (FAudioDeviceManager* AudioDeviceManager = FAudioDeviceManager::Get())
			{
				if (FAudioDevice* AudioDevice = AudioDeviceManager->GetAudioDeviceRaw(Subsystem.GetAudioDeviceId()))
				{
					FAudioComponentsCache& Cache = OutComponentCache.FindOrAdd(InHandle);
					FInstanceAudioComponents& InstanceComponents = Cache.FindOrAdd(Name);

					bool bStoppedComponent = false;
					CacheComponent = AddCacheComponent(Subsystem, InstanceComponents, Name, bReleaseExisting, bStoppedComponent);
					if (bStoppedComponent)
					{
						UE_LOG(LogSubsonic, Warning,
							TEXT("Stopping released sound with handle '%s': "
								"Sound is not one shot and continued play would result in leaked playback."),
							*InHandle.ToString())
					}
					auto RemoveComponentLambda = [&Subsystem, FinishHandle = InHandle, &OutComponentCache, Name](UAudioComponent* FinishingComponent)
					{
						using namespace UE::Subsonic;

						if (FAudioComponentsCache* Cache = OutComponentCache.Find(FinishHandle))
						{
							if (FInstanceAudioComponents* InstanceComponents = Cache->Find(Name))
							{
								if (InstanceComponents->ActiveComponent.Get() == FinishingComponent)
								{
									InstanceComponents->ActiveComponent.Reset();
								}

								InstanceComponents->ReleasedComponents.RemoveAllSwap([&FinishingComponent](const TStrongObjectPtr<UAudioComponent>& Released)
								{
									return Released.Get() == FinishingComponent;
								});

								if (InstanceComponents->IsEmpty())
								{
									Cache->Remove(Name);
								}
							}
							if (Cache->IsEmpty())
							{
								OutComponentCache.Remove(FinishHandle);
							}
						}
					};
					CacheComponent->OnAudioFinishedNative.AddLambda(RemoveComponentLambda);
				}
			}

			return CacheComponent;
		}

		template <typename HandleType>
		UAudioComponent* FindCacheComponent(const TMap<HandleType, FAudioComponentsCache>& ComponentCache, const HandleType& InHandle, FName Name)
		{
			if (const FAudioComponentsCache* Cache = ComponentCache.Find(InHandle))
			{
				if (const FInstanceAudioComponents* InstanceComponents = Cache->Find(Name))
				{
					return InstanceComponents->ActiveComponent.Get();
				}
			}

			return nullptr;
		}

		template <typename HandleType>
		bool ContainsCacheComponent(const TMap<HandleType, FAudioComponentsCache>& ComponentCache, const HandleType& InHandle, FName Name)
		{
			if (const FAudioComponentsCache* Cache = ComponentCache.Find(InHandle))
			{
				if (const FInstanceAudioComponents* InstanceComponents = Cache->Find(Name))
				{
					return InstanceComponents->ActiveComponent.IsValid();
				}
			}

			return false;
		}

		template <typename HandleType>
		void RemoveCacheComponent(TMap<HandleType, FAudioComponentsCache>& ComponentCache, const HandleType& InHandle, FName Name)
		{
			if (FAudioComponentsCache* Cache = ComponentCache.Find(InHandle))
			{
				if (FInstanceAudioComponents* InstanceComponents = Cache->Find(Name))
				{
					InstanceComponents->StopAll();
				}

				Cache->Remove(Name);
				if (Cache->IsEmpty())
				{
					ComponentCache.Remove(InHandle);
				}
			}
		}
	} // namespace SubsystemPrivate

	bool FInstanceAudioComponents::IsEmpty() const
	{
		return !ActiveComponent.IsValid() && ReleasedComponents.IsEmpty();
	}

	void FInstanceAudioComponents::ReleaseComponent()
	{
		if (ActiveComponent.IsValid() && ActiveComponent->IsPlaying())
		{
			ReleasedComponents.Add(ActiveComponent);
		}
		ActiveComponent.Reset();
	}

	void FInstanceAudioComponents::StopAll()
	{
		if (UAudioComponent* Component = ActiveComponent.Get())
		{
			Component->Stop();
		}

		for (TStrongObjectPtr<UAudioComponent>& ReleasedComponent : ReleasedComponents)
		{
			if (UAudioComponent* Component = ReleasedComponent.Get())
			{
				Component->Stop();
			}
		}
	}
} // UE::Subsonic

void USubsonicAudioComponentSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	if (GEngine)
	{
		if (USubsonicSubsystem* EngineSubsystem = GEngine->GetEngineSubsystem<USubsonicSubsystem>())
		{
			EngineSubsystem->RegisterEventSystem(this);
		}
	}
}

void USubsonicAudioComponentSubsystem::Deinitialize()
{
	using namespace UE::Subsonic;

	auto StopAllCacheComponents = [](FAudioComponentsCache& Cache)
	{
		for (TPair<FName, FInstanceAudioComponents>& Pair : Cache)
		{
			FInstanceAudioComponents& InstanceComponents = Pair.Value;
			InstanceComponents.StopAll();
		}
	};


	for (TPair<FCollectionHandle, FAudioComponentsCache>& HandleCachePair : CollectionComponents)
	{
		StopAllCacheComponents(HandleCachePair.Value);
	}

	for (TPair<FEventHandle, FAudioComponentsCache>& HandleCachePair : EventComponents)
	{
		StopAllCacheComponents(HandleCachePair.Value);
	}

	for (TPair<FActionHandle, FAudioComponentsCache>& HandleCachePair : ActionComponents)
	{
		StopAllCacheComponents(HandleCachePair.Value);
	}

	CollectionComponents.Reset();
	EventComponents.Reset();
	ActionComponents.Reset();

	if (GEngine)
	{
		if (USubsonicSubsystem* EngineSubsystem = GEngine->GetEngineSubsystem<USubsonicSubsystem>())
		{
			EngineSubsystem->UnregisterEventSystem(this);
		}
	}
}

UAudioComponent* USubsonicAudioComponentSubsystem::AddComponent(FName Name, bool bReleaseExisting)
{
	using namespace UE::Subsonic;

	FInstanceAudioComponents& InstanceComponents = GlobalComponents.FindOrAdd(Name);

	bool bStoppedComponent = false;
	if (UAudioComponent* CacheComponent = SubsystemPrivate::AddCacheComponent(*this, InstanceComponents, Name, bReleaseExisting, bStoppedComponent))
	{
		if (bStoppedComponent)
		{
			UE_LOG(LogSubsonic, Warning,
				TEXT("Stopping released global sound '%s': "
					"Sound is not one shot and continued play would result in leaked playback."),
				*Name.ToString())
		}

		auto RemoveComponentLambda = [this, Name](UAudioComponent* FinishingComponent)
		{
			using namespace UE::Subsonic;

			if (FInstanceAudioComponents* Components = GlobalComponents.Find(Name))
			{
				if (Components->ActiveComponent.Get() == FinishingComponent)
				{
					Components->ActiveComponent.Reset();
				}

				Components->ReleasedComponents.RemoveAllSwap([&FinishingComponent](const TStrongObjectPtr<UAudioComponent>& Released)
					{
						return Released.Get() == FinishingComponent;
					});

				if (Components->IsEmpty())
				{
					GlobalComponents.Remove(Name);
				}
			}
		};
		CacheComponent->OnAudioFinishedNative.AddLambda(RemoveComponentLambda);
		return CacheComponent;
	}

	return nullptr;
}

UAudioComponent* USubsonicAudioComponentSubsystem::AddComponent(const UE::Subsonic::FCollectionHandle& InHandle, FName Name, bool bReleaseExisting)
{
	using namespace UE::Subsonic;
	return SubsystemPrivate::AddCacheComponent(*this, InHandle, CollectionComponents, Name, bReleaseExisting);
}

UAudioComponent* USubsonicAudioComponentSubsystem::AddComponent(const UE::Subsonic::FEventHandle& InHandle, FName Name, bool bReleaseExisting)
{
	using namespace UE::Subsonic;
	return SubsystemPrivate::AddCacheComponent(*this, InHandle, EventComponents, Name, bReleaseExisting);
}

UAudioComponent* USubsonicAudioComponentSubsystem::AddComponent(const UE::Subsonic::FActionHandle& InHandle, FName Name, bool bReleaseExisting)
{
	using namespace UE::Subsonic;
	return SubsystemPrivate::AddCacheComponent(*this, InHandle, ActionComponents, Name, bReleaseExisting);
}

bool USubsonicAudioComponentSubsystem::ContainsComponent(FName Name) const
{
	return GlobalComponents.Contains(Name);
}

bool USubsonicAudioComponentSubsystem::ContainsComponent(const UE::Subsonic::FCollectionHandle& InHandle, FName Name) const
{
	using namespace UE::Subsonic;
	return SubsystemPrivate::ContainsCacheComponent(CollectionComponents, InHandle, Name);
}

bool USubsonicAudioComponentSubsystem::ContainsComponent(const UE::Subsonic::FEventHandle& InHandle, FName Name) const
{
	using namespace UE::Subsonic;
	return SubsystemPrivate::ContainsCacheComponent(EventComponents, InHandle, Name);
}

bool USubsonicAudioComponentSubsystem::ContainsComponent(const UE::Subsonic::FActionHandle& InHandle, FName Name) const
{
	using namespace UE::Subsonic;
	return SubsystemPrivate::ContainsCacheComponent(ActionComponents, InHandle, Name);
}

UAudioComponent* USubsonicAudioComponentSubsystem::FindComponent(FName Name)
{
	using namespace UE::Subsonic;
	if (FInstanceAudioComponents* InstanceComponents = GlobalComponents.Find(Name))
	{
		return InstanceComponents->ActiveComponent.Get();
	}

	return nullptr;
}

UAudioComponent* USubsonicAudioComponentSubsystem::FindComponent(const UE::Subsonic::FCollectionHandle& InHandle, FName Name)
{
	using namespace UE::Subsonic;
	return SubsystemPrivate::FindCacheComponent(CollectionComponents, InHandle, Name);
}

UAudioComponent* USubsonicAudioComponentSubsystem::FindComponent(const UE::Subsonic::FEventHandle& InHandle, FName Name)
{
	using namespace UE::Subsonic;
	return SubsystemPrivate::FindCacheComponent(EventComponents, InHandle, Name);
}

UAudioComponent* USubsonicAudioComponentSubsystem::FindComponent(const UE::Subsonic::FActionHandle& InHandle, FName Name)
{
	using namespace UE::Subsonic;
	return SubsystemPrivate::FindCacheComponent(ActionComponents, InHandle, Name);
}

void USubsonicAudioComponentSubsystem::RemoveComponent(FName Name)
{
	using namespace UE::Subsonic;

	if (FInstanceAudioComponents* InstanceComponents = GlobalComponents.Find(Name))
	{
		InstanceComponents->StopAll();
		GlobalComponents.Remove(Name);
	}
}

void USubsonicAudioComponentSubsystem::RemoveComponent(const UE::Subsonic::FCollectionHandle& InHandle, FName Name)
{
	using namespace UE::Subsonic;
	return SubsystemPrivate::RemoveCacheComponent(CollectionComponents, InHandle, Name);
}

void USubsonicAudioComponentSubsystem::RemoveComponent(const UE::Subsonic::FEventHandle& InHandle, FName Name)
{
	using namespace UE::Subsonic;
	return SubsystemPrivate::RemoveCacheComponent(EventComponents, InHandle, Name);
}

void USubsonicAudioComponentSubsystem::OnCollectionRegistered(const UE::Subsonic::FCollectionHandle& InHandle)
{
}

void USubsonicAudioComponentSubsystem::OnCollectionUnregistered(const UE::Subsonic::FCollectionHandle& InHandle)
{
	using namespace UE::Subsonic;

	if (FAudioComponentsCache* Cache = CollectionComponents.Find(InHandle))
	{
		for (TPair<FName, FInstanceAudioComponents>& Pair : *Cache)
		{
			FInstanceAudioComponents& InstanceComponents = Pair.Value;
			if (UAudioComponent* Component = InstanceComponents.ActiveComponent.Get())
			{
				Component->Stop();
			}

			for (TStrongObjectPtr<UAudioComponent>& ReleasedComponent: InstanceComponents.ReleasedComponents)
			{
				if (UAudioComponent* Component = ReleasedComponent.Get())
				{
					Component->Stop();
				}
			}
		}

		CollectionComponents.Remove(InHandle);
	}
}

void USubsonicAudioComponentSubsystem::OnEventPreExecute(const UE::Subsonic::FEventHandle& InHandle)
{
}

void USubsonicAudioComponentSubsystem::OnEventPostExecute(const UE::Subsonic::FEventHandle& InHandle)
{
}
