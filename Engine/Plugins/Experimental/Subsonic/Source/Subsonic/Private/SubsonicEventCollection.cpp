// Copyright Epic Games, Inc. All Rights Reserved.

#include "SubsonicEventCollection.h"

#include "Engine/Engine.h"
#include "NativeGameplayTags.h"
#include "StructUtils/StructView.h"
#include "SubsonicHandles.h"
#include "SubsonicLog.h"
#include "SubsonicSubsystem.h"


namespace UE::Subsonic
{
	UE_DEFINE_GAMEPLAY_TAG(TAG_SubsonicEventCorePlay, "Subsonic.Event.Play");
	UE_DEFINE_GAMEPLAY_TAG(TAG_SubsonicEventCoreStop, "Subsonic.Event.Stop");
} // namespace UE::Subsonic


void FSubsonicEvent::Execute(const UE::Subsonic::FEventHandle& InHandle) const
{
	using namespace UE::Subsonic;

	FActionHandle ActionHandle { .Event = InHandle };
	for (int32 Index = 0; Index < Actions.Num(); ++Index)
	{
		ActionHandle.Index = Index;

		TConstStructView<FSubsonicEventActionBase> Action = Actions[Index];
		if (const FSubsonicEventActionBase* ActionPtr = Action.GetPtr())
		{
			ActionPtr->Execute(ActionHandle);
		}
		else
		{
			UE_LOG(LogSubsonic, Warning, TEXT("Action not specified: Skipping action at '%s'"), *ActionHandle.ToString());
		}
	}
}

UE::Subsonic::FCollectionHandle USubsonicEventCollection::GetHandle(const FSubsonicEventCollectionExecutor& Executor) const
{
	using namespace UE::Subsonic;

	FName CollectionName;

#if WITH_EDITORONLY_DATA
	if (const UPackage* CollectionPackage = GetPackage())
	{
		const FTopLevelAssetPath AssetPath(CollectionPackage);
		CollectionName = AssetPath.GetPackageName();
	}
#endif // WITH_EDITORONLY_DATA

	return FCollectionHandle
	{
#if WITH_EDITORONLY_DATA
		.CollectionName = CollectionName,
#endif // WITH_EDITORONLY_DATA
		.CollectionId = GetUniqueID(),
		.DeviceId = Executor.GetDeviceId(),
		.ExecutorId = Executor.GetExecutorId()
	};
}

void USubsonicEventCollection::PostLoad()
{
	Super::PostLoad();

	using namespace UE::Subsonic;

	if (GEngine)
	{
		if (USubsonicSubsystem* Subsystem = GEngine->GetEngineSubsystem<USubsonicSubsystem>())
		{
			FName CollectionName;

#if WITH_EDITORONLY_DATA
			if (const UPackage* CollectionPackage = GetPackage())
			{
				const FTopLevelAssetPath AssetPath(CollectionPackage);
				CollectionName = AssetPath.GetPackageName();
			}
#endif // WITH_EDITORONLY_DATA

			Subsystem->RegisterCollection(FCollectionHandle
			{
#if WITH_EDITORONLY_DATA
				.CollectionName = CollectionName,
#endif // WITH_EDITORONLY_DATA
				.CollectionId = GetUniqueID(),
			});
		}
	}
}

void USubsonicEventCollection::BeginDestroy()
{
	using namespace UE::Subsonic;

	if (GEngine)
	{
		if (USubsonicSubsystem* Subsystem = GEngine->GetEngineSubsystem<USubsonicSubsystem>())
		{
			FName CollectionName;

#if WITH_EDITORONLY_DATA
			if (const UPackage* CollectionPackage = GetPackage())
			{
				const FTopLevelAssetPath AssetPath(CollectionPackage);
				CollectionName = AssetPath.GetPackageName();
			}
#endif // WITH_EDITORONLY_DATA

			Subsystem->UnregisterCollection(FCollectionHandle
			{
#if WITH_EDITORONLY_DATA
				.CollectionName = CollectionName,
#endif // WITH_EDITORONLY_DATA
				.CollectionId = GetUniqueID(),
			});
		}
	}

	Super::BeginDestroy();
}

uint32 FSubsonicEventCollectionExecutor::MaxExecutorId = INDEX_NONE;

FSubsonicEventCollectionExecutor::FSubsonicEventCollectionExecutor(const USubsonicEventCollection* InCollection, Audio::FDeviceId InDeviceId)
	: Collection(InCollection)
	, DeviceId(InDeviceId)
	, ExecutorId(++MaxExecutorId)
{
}

Audio::FDeviceId FSubsonicEventCollectionExecutor::GetDeviceId() const
{
	return DeviceId;
}

const USubsonicEventCollection& FSubsonicEventCollectionExecutor::GetCollectionChecked() const
{
	check(Collection.Get());
	return *Collection.Get();
}

const USubsonicEventCollection* FSubsonicEventCollectionExecutor::GetCollection() const
{
	return Collection.Get();
}

uint32 FSubsonicEventCollectionExecutor::GetExecutorId() const
{
	return ExecutorId;
}

bool FSubsonicEventCollectionExecutor::IsValid() const
{
	return ExecutorId != INDEX_NONE && Collection.Get() != nullptr;
}
