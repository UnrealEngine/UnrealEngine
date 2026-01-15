// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicSubsystem.h"

#include "Engine/GameInstance.h"
#include "SubsonicEventInstanceImpl.h"
#include "SubsonicTempDataAsset.h"
#include "UObject/GCObject.h"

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