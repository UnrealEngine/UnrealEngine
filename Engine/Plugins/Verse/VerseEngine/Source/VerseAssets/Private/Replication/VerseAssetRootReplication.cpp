// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Replication/VerseAssetRootReplication.h"

#include "Assets/AssetTypes.h"
#include "Async/Async.h"
#include "Engine/Level.h"
#include "Engine/NetDriver.h"
#include "Engine/World.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/CoreDelegates.h"
#include "Net/Iris/ReplicationSystem/NetRootObjectFactory.h"
#include "Net/Iris/ReplicationSystem/NetRootObjectFactoryConfig.h"
#include "UObject/ObjectKey.h"
#include "UObject/UnrealType.h"
#include "UObject/WeakObjectPtr.h"
#include "VerseAssetsModule.h"

#if UE_WITH_IRIS
#include "Iris/ReplicationSystem/NetObjectFactory.h"
#include "Iris/ReplicationSystem/NetObjectFactoryRegistry.h"
#include "Iris/ReplicationSystem/ReplicationSystemTypes.h"
#include "Net/Iris/ReplicationSystem/EngineReplicationBridge.h"
#include "Net/Iris/ReplicationSystem/ReplicationSystemUtil.h"
#endif // UE_WITH_IRIS

#include UE_INLINE_GENERATED_CPP_BY_NAME(VerseAssetRootReplication)

void UVerseAssetRootObjectFactoryExtension::FillRootObjectReplicationParams(const UE::Net::FRootObjectReplicationParamsContext& Context, UE::Net::FRootObjectReplicationParams& OutParams) const
{
	static const FName NotRoutedFilterName(TEXT("NotRouted"));

	OutParams.bUseClassConfigDynamicFilter = false;
	OutParams.PollFrequency = UNetRootObjectFactory::GetDefaultNetUpdateFrequency();

	// Only a process that links the asset routes it through its links. Elsewhere (e.g. a MultiServer proxy forwarding it) it isn't filtered, as with the adapter.
	if (UE::VerseAssets::Private::FVerseAssetRootReplication::HasLinks(Context.Object))
	{
		OutParams.bUseExplicitDynamicFilter = true;
		OutParams.ExplicitDynamicFilterName = NotRoutedFilterName;
	}
}

namespace UE::VerseAssets::Private
{

namespace RootReplication
{

struct FLink
{
	FObjectKey RootObject;
	uint32 Count = 0;
};

struct FReplicatedAsset
{
	TWeakObjectPtr<ULevel> Level;
	TArray<FLink, TInlineAllocator<1>> Links;
};

static FDelegateHandle ConfigSectionsChangedHandle;

static bool AddFactoryExtensionConfigEntry()
{
	FNetRootObjectFactoryExtensionConfig ExtensionConfig;
	ExtensionConfig.ObjectClassName = UVerseAssetPtr::StaticClass()->GetPathName();
	ExtensionConfig.InterfaceClassName = UVerseAssetRootObjectFactoryExtension::StaticClass()->GetPathName();
	ExtensionConfig.bCacheSubclasses = true;

	const UClass* ConfigClass = UNetRootObjectFactoryConfig::StaticClass();
	const FArrayProperty* ConfigsProperty = CastFieldChecked<FArrayProperty>(ConfigClass->FindPropertyByName(TEXT("FactoryExtensionConfigs")));

	FString ExtensionConfigText;
	ConfigsProperty->Inner->ExportTextItem_Direct(ExtensionConfigText, &ExtensionConfig, nullptr, nullptr, PPF_None);

	return GConfig->AddUniqueToSection(*ConfigClass->GetPathName(), ConfigsProperty->GetFName(), ExtensionConfigText, ConfigClass->GetConfigName());
}

static void ReloadFactoryConfig()
{
	GetMutableDefault<UNetRootObjectFactoryConfig>()->ReloadConfig();
}

static void AddFactoryExtensionConfig()
{
	if (AddFactoryExtensionConfigEntry())
	{
		ReloadFactoryConfig();
	}
}

// A reload of the section from its files (hotfix, dynamic layers) loses the entry: add it back for replication systems created later.
static void OnConfigSectionsChanged(const FString& IniFilename, const TSet<FString>& SectionNames)
{
	const UClass* ConfigClass = UNetRootObjectFactoryConfig::StaticClass();
	if (IniFilename != ConfigClass->GetConfigName() || !SectionNames.Contains(ConfigClass->GetPathName()))
	{
		return;
	}

	if (!AddFactoryExtensionConfigEntry())
	{
		return;
	}

	if (IsInGameThread())
	{
		ReloadFactoryConfig();
	}
	else
	{
		AsyncTask(ENamedThreads::GameThread, &ReloadFactoryConfig);
	}
}

static TMap<FObjectKey, FReplicatedAsset>& GetReplicatedAssets()
{
	static TMap<FObjectKey, FReplicatedAsset> ReplicatedAssets;
	return ReplicatedAssets;
}

static ULevel* FindLevel(const UObject* Asset, const UObject* RootObject)
{
	UWorld* World = Asset->GetWorld();
	if (!World && RootObject)
	{
		World = RootObject->GetWorld();
	}
	return World ? World->PersistentLevel.Get() : nullptr;
}

static bool CanStartReplication(UObject* Asset, ULevel* Level)
{
	if (!Asset->IsSupportedForNetworking())
	{
		ensureMsgf(false, TEXT("Can't replicate %s unless IsSupportedForNetworking is true"), *GetNameSafe(Asset));
		return false;
	}

	if (Asset->IsNameStableForNetworking() && !Asset->IsFullNameStableForNetworking())
	{
		ensureMsgf(false, TEXT("Cannot replicate %s as a root object because it's stable but not all of its outers are stable."), *GetNameSafe(Asset));
		return false;
	}

	UWorld* World = Level ? Level->GetWorld() : nullptr;
	if (!World)
	{
		ensureMsgf(false, TEXT("Cannot find a world to replicate %s in"), *GetNameSafe(Asset));
		return false;
	}

	if (World->bIsTearingDown)
	{
		UE_LOGF(LogVerseAssets, Warning, "Not replicating %ls: its world is being torn down.", *GetNameSafe(Asset));
		return false;
	}

	// Without Iris there are no server bridges to replicate through.
	if (World->GetNetDriver() && !World->GetNetDriver()->IsUsingIrisReplication())
	{
		return false;
	}

	return true;
}

} // namespace RootReplication

bool FVerseAssetRootReplication::AddLink(UObject* Asset, const UObject* RootObject)
{
#if UE_WITH_IRIS
	using namespace UE::Net;
	using namespace RootReplication;

	check(IsInGameThread());
	check(Asset && RootObject);

	if (Asset == RootObject)
	{
		ensureMsgf(false, TEXT("Cannot link %s to itself"), *GetNameSafe(Asset));
		return false;
	}

	TMap<FObjectKey, FReplicatedAsset>& ReplicatedAssets = GetReplicatedAssets();
	const FObjectKey AssetKey(Asset);
	FReplicatedAsset* Replicated = ReplicatedAssets.Find(AssetKey);

	// The Iris state of an asset whose world went away went with it, so start over in the current world.
	if (Replicated && !Replicated->Level.IsValid())
	{
		ReplicatedAssets.Remove(AssetKey);
		Replicated = nullptr;
	}

	ULevel* Level = Replicated ? Replicated->Level.Get() : FindLevel(Asset, RootObject);
	if (!CanStartReplication(Asset, Level))
	{
		return false;
	}

	const FNetObjectFactoryId FactoryId = FNetObjectFactoryRegistry::GetFactoryIdFromName(UNetRootObjectFactory::GetFactoryName());
	if (!ensure(FactoryId != InvalidNetObjectFactoryId))
	{
		return false;
	}

	const bool bWasReplicating = Replicated != nullptr;
	if (!bWasReplicating)
	{
		// The factory extension reads the entry when the first bridge starts replicating the asset.
		ReplicatedAssets.Add(AssetKey, FReplicatedAsset{ .Level = Level });
	}

	FReplicationSystemUtil::ForEachServerBridge(Level->GetWorld(), [&](UEngineReplicationBridge* Bridge)
	{
		const FNetRefHandle OtherHandle = Bridge->GetReplicatedRefHandle(RootObject);
		if (!OtherHandle.IsValid())
		{
			ensureMsgf(false, TEXT("Cannot replicate %s with %s because the other object is not replicating"), *GetNameSafe(Asset), *GetNameSafe(RootObject));
			return;
		}

		const FNetRefHandle ParentHandle = Bridge->GetRootObjectOfAnyObject(OtherHandle);
		if (!ParentHandle.IsValid())
		{
			ensureMsgf(false, TEXT("Could not find the root object handle to replicate %s with %s"), *GetNameSafe(Asset), *GetNameSafe(RootObject));
			return;
		}

		FNetRefHandle AssetHandle = Bridge->GetReplicatedRefHandle(Asset);
		if (!AssetHandle.IsValid())
		{
			AssetHandle = Bridge->StartReplicatingRootObject(Asset, FactoryId);
			if (!AssetHandle.IsValid())
			{
				ensureMsgf(false, TEXT("Error starting replication for %s"), *GetNameSafe(Asset));
				return;
			}

			Bridge->AddRootObjectToContainerGroup(Asset, Level);
		}

		Replicated = &ReplicatedAssets.FindChecked(AssetKey);

		const FObjectKey ParentKey(Bridge->GetReplicatedObject(ParentHandle));
		FLink* Link = Replicated->Links.FindByPredicate([&ParentKey](const FLink& Candidate) { return Candidate.RootObject == ParentKey; });
		if (!Link)
		{
			Link = &Replicated->Links.Add_GetRef(FLink{ .RootObject = ParentKey });
		}

		if (++Link->Count == 1)
		{
			Bridge->AddDependentObject(ParentHandle, AssetHandle);
		}
	});

	Replicated = ReplicatedAssets.Find(AssetKey);
	if (Replicated && Replicated->Links.IsEmpty())
	{
		ReplicatedAssets.Remove(AssetKey);
		Replicated = nullptr;
	}

	return !bWasReplicating && Replicated != nullptr;
#else
	return false;
#endif // UE_WITH_IRIS
}

bool FVerseAssetRootReplication::RemoveLink(UObject* Asset, const UObject* RootObject)
{
#if UE_WITH_IRIS
	using namespace UE::Net;
	using namespace RootReplication;

	check(IsInGameThread());

	FReplicatedAsset* Replicated = GetReplicatedAssets().Find(FObjectKey(Asset));
	if (!Replicated)
	{
		return false;
	}

	ULevel* Level = Replicated->Level.Get();
	if (!Level || !Level->GetWorld())
	{
		ensureMsgf(false, TEXT("Cannot remove the replication link of %s: its level is gone"), *GetNameSafe(Asset));
		GetReplicatedAssets().Remove(FObjectKey(Asset));
		return true;
	}

	FReplicationSystemUtil::ForEachServerBridge(Level->GetWorld(), [&](UEngineReplicationBridge* Bridge)
	{
		const FNetRefHandle OtherHandle = Bridge->GetReplicatedRefHandle(RootObject);
		const FNetRefHandle ParentHandle = Bridge->GetRootObjectOfAnyObject(OtherHandle);

		// An invalid parent usually means the other object stopped replicating first, which already removed the Iris dependency.
		const FObjectKey ParentKey = ParentHandle.IsValid() ? FObjectKey(Bridge->GetReplicatedObject(ParentHandle)) : FObjectKey(RootObject);

		const int32 LinkIndex = Replicated->Links.IndexOfByPredicate([&ParentKey](const FLink& Candidate) { return Candidate.RootObject == ParentKey; });
		ensureMsgf(LinkIndex != INDEX_NONE, TEXT("%s is not linked to %s"), *GetNameSafe(Asset), *GetNameSafe(RootObject));

		if (LinkIndex == INDEX_NONE || Replicated->Links[LinkIndex].Count <= 1)
		{
			const FNetRefHandle AssetHandle = Bridge->GetReplicatedRefHandle(Asset);
			ensureMsgf(AssetHandle.IsValid(), TEXT("No net ref handle assigned to %s"), *GetNameSafe(Asset));

			if (AssetHandle.IsValid() && ParentHandle.IsValid())
			{
				Bridge->RemoveDependentObject(ParentHandle, AssetHandle);
			}

			if (LinkIndex != INDEX_NONE)
			{
				Replicated->Links.RemoveAtSwap(LinkIndex);
			}
		}
		else
		{
			--Replicated->Links[LinkIndex].Count;
		}
	});

	if (Replicated->Links.IsEmpty())
	{
		StopReplication(Asset);
		return true;
	}

	return false;
#else
	return false;
#endif // UE_WITH_IRIS
}

void FVerseAssetRootReplication::StopReplication(UObject* Asset)
{
#if UE_WITH_IRIS
	using namespace UE::Net;
	using namespace RootReplication;

	check(IsInGameThread());

	FReplicatedAsset Replicated;
	if (!GetReplicatedAssets().RemoveAndCopyValue(FObjectKey(Asset), Replicated))
	{
		return;
	}

	ULevel* Level = Replicated.Level.Get();
	UWorld* World = Level ? Level->GetWorld() : nullptr;
	if (!World)
	{
		ensureMsgf(false, TEXT("StopReplication for %s called after its level was destroyed"), *GetNameSafe(Asset));
		return;
	}

	FReplicationSystemUtil::ForEachServerBridge(World, [Asset](UEngineReplicationBridge* Bridge)
	{
		const FNetRefHandle AssetHandle = Bridge->GetReplicatedRefHandle(Asset, EGetRefHandleFlags::EvenIfGarbage);
		if (AssetHandle.IsValid())
		{
			Bridge->StopReplicatingNetRefHandle(AssetHandle, EEndReplicationFlags::Destroy | EEndReplicationFlags::DestroyNetHandle | EEndReplicationFlags::ClearNetPushId);
		}
	});
#endif // UE_WITH_IRIS
}

bool FVerseAssetRootReplication::HasLinks(const UObject* Asset)
{
	return RootReplication::GetReplicatedAssets().Contains(FObjectKey(Asset));
}

SIZE_T FVerseAssetRootReplication::GetAllocatedSize(const UObject* Asset)
{
	using namespace RootReplication;

	const TMap<FObjectKey, FReplicatedAsset>& ReplicatedAssets = GetReplicatedAssets();
	if (const FReplicatedAsset* Replicated = ReplicatedAssets.Find(FObjectKey(Asset)))
	{
		return sizeof(TPair<FObjectKey, FReplicatedAsset>) + Replicated->Links.GetAllocatedSize();
	}
	return 0;
}

void FVerseAssetRootReplication::RegisterFactoryExtension()
{
	using namespace RootReplication;

	AddFactoryExtensionConfig();
	ConfigSectionsChangedHandle = FCoreDelegates::TSOnConfigSectionsChanged().AddStatic(&OnConfigSectionsChanged);
}

void FVerseAssetRootReplication::UnregisterFactoryExtension()
{
	FCoreDelegates::TSOnConfigSectionsChanged().Remove(RootReplication::ConfigSectionsChangedHandle);
	RootReplication::ConfigSectionsChangedHandle.Reset();
}

} // namespace UE::VerseAssets::Private
