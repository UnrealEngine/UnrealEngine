// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicSubsystem.h"

#include "AudioDefines.h"
#include "Engine/GameInstance.h"
#include "Engine/Engine.h"
#include "GameplayTagsManager.h"
#include "Misc/CoreDefines.h"
#include "SubsonicEventInstanceImpl.h"
#include "SubsonicTempDataAsset.h"
#include "SubsonicEventCollection.h"
#include "SubsonicHandles.h"
#include "UObject/GCObject.h"


namespace UE::Subsonic
{
	namespace SubsystemPrivate
	{
		Audio::FDeviceId GetDeviceIdFrom(const UObject* WorldContextObject)
		{
			if (GEngine)
			{
				if (UWorld* World = GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::LogAndReturnNull))
				{
					return World->GetAudioDevice().GetDeviceID();
				}
			}

			return INDEX_NONE;
		};
	} // namespace SubsystemPrivate
} // namespace UE::Subsonic

class FSubsonicSubsystemImpl : FGCObject
{
public:
	FSubsonicEventInstance PlayEvent(const UObject* WorldContextObject, const FName EventName);
	void StopEvent(FSubsonicEventInstance EventInstance);
	void RegisterHandlers(USubsonicTempDataAsset* Handlers);

private:
	virtual void AddReferencedObjects(FReferenceCollector& Collector) override
	{
		Collector.AddStableReferenceArray(&RegisteredHandlers);
	}
	virtual FString GetReferencerName() const override
	{
		return "FSubsonicSubsystemImpl";
	}

	uint32 NextHandle = 1;

	TMap<FSubsonicEventInstance, FSubsonicEventInstanceImpl> ActiveInstances;

	TArray<TObjectPtr<USubsonicTempDataAsset>> RegisteredHandlers;
};

FSubsonicEventInstance FSubsonicSubsystemImpl::PlayEvent(const UObject* WorldContextObject, const FName EventName)
{
	FSubsonicEventInstance NewHandle;
	NewHandle.RawHandle = NextHandle++;

	FSubsonicEventInstanceImpl& NewInstance = ActiveInstances.Emplace(NewHandle, {});
	for (USubsonicTempDataAsset* Handlers : RegisteredHandlers)
	{
		TObjectPtr<USoundBase>* MappedSound = Handlers->EventHandlers.Find(EventName);
		if (MappedSound && *MappedSound)
		{
			NewInstance.PlaySound(WorldContextObject, *MappedSound);
		}
	}

	return NewHandle;
}

void FSubsonicSubsystemImpl::StopEvent(FSubsonicEventInstance EventInstance)
{
	FSubsonicEventInstanceImpl* ActiveInstance = ActiveInstances.Find(EventInstance);
	if (ActiveInstance)
	{
		ActiveInstance->Stop();
	}
}

void FSubsonicSubsystemImpl::RegisterHandlers(USubsonicTempDataAsset* Handlers)
{
	if (Handlers)
	{
		RegisteredHandlers.Add(Handlers);
	}
}

void USubsonicSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	Impl = MakePimpl<FSubsonicSubsystemImpl>();
}

void USubsonicSubsystem::Deinitialize()
{
	Impl.Reset();
	Super::Deinitialize();
}

FSubsonicEventCollectionExecutor USubsonicSubsystem::CreateExecutor(const UObject* WorldContextObject, const USubsonicEventCollection* Collection)
{
	using namespace UE::Subsonic;

	const Audio::FDeviceId DeviceId = SubsystemPrivate::GetDeviceIdFrom(WorldContextObject);
	return FSubsonicEventCollectionExecutor(Collection, DeviceId);
}

void USubsonicSubsystem::ExecuteEvent(const FSubsonicEventCollectionExecutor& Executor, FGameplayTag EventTag)
{
	using namespace UE::Subsonic;

	if (!Executor.IsValid())
	{
		return;
	}

	const USubsonicEventCollection& Collection = Executor.GetCollectionChecked();

	if (const FSubsonicEvent* Event = Collection.CollectionData.Events.Find(EventTag))
	{
		const UE::Subsonic::FEventHandle Handle { .Collection = Collection.GetHandle(Executor), .EventName = EventTag.GetTagName() };

		// Notify associated device event systems event about to begin
		TArray<TScriptInterface<ISubsonicEventSystemInterface>> NotifiedSystems;
		for (const TScriptInterface<ISubsonicEventSystemInterface>& EventSystem : EventSystems)
		{
			const UAudioEngineSubsystem* Subsystem = Cast<UAudioEngineSubsystem>(EventSystem.GetObject());
			const Audio::FDeviceId SystemDeviceId = Subsystem
				? Subsystem->GetAudioDeviceId()
				: SubsystemPrivate::GetDeviceIdFrom(EventSystem.GetObject());

			if (SystemDeviceId == Handle.Collection.DeviceId)
			{
				if (EventSystem.GetObject())
				{
					NotifiedSystems.Add(EventSystem);
					EventSystem->OnEventPreExecute(Handle);
				}
			}
		}

		Event->Execute(Handle);

		// Notify associated device event systems when event is complete
		for (TScriptInterface<ISubsonicEventSystemInterface>& System : NotifiedSystems)
		{
			check(System.GetObject());
			System->OnEventPostExecute(Handle);
		}
	}
}

FSubsonicEventInstance USubsonicSubsystem::PlayEvent(const UObject* WorldContextObject, const FName EventName)
{
	return Impl->PlayEvent(WorldContextObject, EventName);

}

void USubsonicSubsystem::StopEvent(FSubsonicEventInstance EventInstance)
{
	Impl->StopEvent(EventInstance);
}

void USubsonicSubsystem::RegisterHandlers(USubsonicTempDataAsset* Handlers)
{
	Impl->RegisterHandlers(Handlers);
}

void USubsonicSubsystem::RegisterCollection(const UE::Subsonic::FCollectionHandle& InHandle)
{
	using namespace UE::Subsonic;

	FCollectionHandle CollectionHandle = InHandle;
	for (TScriptInterface<ISubsonicEventSystemInterface>& EventSystem : EventSystems)
	{
		if (const UObject* EventSystemObj = EventSystem.GetObject())
		{
			CollectionHandle.DeviceId = SubsystemPrivate::GetDeviceIdFrom(EventSystemObj);
			EventSystem->OnCollectionRegistered(CollectionHandle);
		}
	}
}

void USubsonicSubsystem::RegisterEventSystem(TScriptInterface<ISubsonicEventSystemInterface> EventSystem)
{
	EventSystems.AddUnique(EventSystem);
}

void USubsonicSubsystem::UnregisterCollection(const UE::Subsonic::FCollectionHandle& InHandle)
{
	using namespace UE::Subsonic;

	FCollectionHandle CollectionHandle = InHandle;
	for (TScriptInterface<ISubsonicEventSystemInterface>& EventSystem : EventSystems)
	{
		if (const UObject* EventSystemObj = EventSystem.GetObject())
		{
			CollectionHandle.DeviceId = SubsystemPrivate::GetDeviceIdFrom(EventSystemObj);
			EventSystem->OnCollectionUnregistered(CollectionHandle);
		}
	}
}

void USubsonicSubsystem::UnregisterEventSystem(TScriptInterface<ISubsonicEventSystemInterface> EventSystem)
{
	EventSystems.Remove(EventSystem);
}
