// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassNetServerSubsystem.h"
#include "MassNetProxy.h"
#include "MassNetProfile.h"
#include "MassNetObjectFactory.h"
#include "Engine/World.h"
#include "Engine/NetDriver.h"
#include "Iris/ReplicationSystem/ObjectReplicationBridge.h"
#include "Iris/ReplicationSystem/ReplicationSystem.h"
#include "Iris/ReplicationSystem/NetObjectFactoryRegistry.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(MassNetServerSubsystem)

bool UMassNetServerSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
	const UWorld* World = Cast<UWorld>(Outer);
	if (!World)
	{
		return false;
	}
	// Server-side concerns only run on hosts (dedicated server or listen server).
	// Pure NM_Client worlds use UMassNetClientSubsystem.
	const ENetMode NetMode = World->GetNetMode();
	return NetMode == NM_DedicatedServer || NetMode == NM_ListenServer;
}

void UMassNetServerSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	// Verify Iris is active. If Iris isn't enabled, none of the replication infrastructure
	// will work - the bridge will be null, proxies won't register, and nothing replicates.
	const UWorld* World = GetWorld();
	if (World)
	{
		if (const UNetDriver* NetDriver = World->GetNetDriver())
		{
			ensureMsgf(NetDriver->IsUsingIrisReplication()
				, TEXT("MassIrisReplication requires Iris to be enabled on the net driver. "
					 "Add bUseIris=true to the GameNetDriver definition in DefaultEngine.ini. "
					 "NetDriver=%s World=%s")
				, *NetDriver->GetDescription(), *World->GetName());
		}
	}

#if WITH_HOT_RELOAD || WITH_LIVE_CODING
	ReloadCompleteHandle = FCoreUObjectDelegates::ReloadCompleteDelegate.AddUObject(
		this
		, &UMassNetServerSubsystem::OnReloadComplete);
#endif
}

#if WITH_HOT_RELOAD || WITH_LIVE_CODING
void UMassNetServerSubsystem::OnReloadComplete(EReloadCompleteReason /*Reason*/)
{
	UE_LOGF(LogMassIrisReplication, Warning
		, "[ServerSubsystem] OnReloadComplete: flushing %d profile(s). Existing proxies still "
			 "hold the stale layout; a server restart is required for full correctness."
		, ProfileRegistry.Num());
	ProfileRegistry.Empty();
}
#endif

UE::Net::FNetObjectFactoryId UMassNetServerSubsystem::GetFactoryId()
{
	using namespace UE::Net;

	// Resolved by name on every call instead of cached: ids are provisional until the registry
	// locks at the first Iris NetDriver (canonicalization can then reassign them), and this can
	// run before that point. The lookup scans at most MaxFactories entries.
	const FNetObjectFactoryId FactoryId = FNetObjectFactoryRegistry::GetFactoryIdFromName(
		UMassNetObjectFactory::GetFactoryName());

	// Warn exactly once when the factory has not registered. Downstream Iris use is guarded by
	// IsValidFactoryId, so this is not fatal - but StartReplicatingRootObject will be skipped.
	if (FactoryId == InvalidNetObjectFactoryId && !bWarnedMissingFactoryId)
	{
		UE_LOGF(LogMassIrisReplication, Warning
			, "[ServerSubsystem] GetFactoryId: MassNetObjectFactory has not been registered with "
			  "the Iris factory registry. Downstream Iris use is guarded by IsValidFactoryId and "
			  "will be skipped until registration occurs.");
		bWarnedMissingFactoryId = true;
	}

	return FactoryId;
}

void UMassNetServerSubsystem::Deinitialize()
{
	UE_LOGF(LogMassIrisReplication, Log
		, "[ServerSubsystem] Deinitialize: ProxyPool=%d, Profiles=%d"
		, ProxyPool.Num(), ProfileRegistry.Num());

#if WITH_HOT_RELOAD || WITH_LIVE_CODING
	FCoreUObjectDelegates::ReloadCompleteDelegate.Remove(ReloadCompleteHandle);
#endif

	// Tell Iris to drop any pool proxies still registered as net objects. The per-entity
	// UMassNetDeregistrationObserver fires on FMassNetReplicationFragment removal, but bulk
	// subsystem teardown (level transition, NM_Standalone switch, world destruction) can
	// run before all entities are destroyed - leaving Iris holding dangling NetRefHandles
	// pointing at proxies whose ProxyPool slot is about to be Empty()'d.
	// Guard on bRegisteredWithIris so only proxies actually handed to Iris are stopped:
	// free-list slots were Reset() and never registered. Iris would no-op the free-list
	// ones anyway, but the bit makes the intent self-documenting.
	if (UObjectReplicationBridge* Bridge = GetBridge())
	{
		for (UMassNetGenericProxy* Proxy : ProxyPool)
		{
			if (Proxy && Proxy->bRegisteredWithIris)
			{
				Bridge->StopReplicatingNetObject(Proxy);
			}
		}
	}

	ProxyPool.Empty();
	ProxyFreeList.Empty();
	ProfileRegistry.Empty();
	TemplateIdToAssetPath.Empty();
	AssetPathToTemplateId.Empty();
	NextTemplateId = 1;

	Super::Deinitialize();
}

// - Proxy Pool -

int32 UMassNetServerSubsystem::AllocateProxy(TSharedPtr<const FMassNetReplicationProfile> Profile, uint32 TemplateId)
{
	int32 Index;
	if (ProxyFreeList.Num() > 0)
	{
		// Grab any free slot and remove it (TSet has no Pop). RemoveCurrent is amortized O(1).
		TSet<int32>::TIterator It = ProxyFreeList.CreateIterator();
		Index = *It;
		It.RemoveCurrent();
		check(ProxyPool.IsValidIndex(Index));
	}
	else
	{
		Index = ProxyPool.Num();
		UMassNetGenericProxy* NewProxy = NewObject<UMassNetGenericProxy>(this);
		ProxyPool.Add(NewProxy);
	}

	UMassNetGenericProxy* Proxy = ProxyPool[Index];
	check(Proxy);
	Proxy->InitForSchema(Profile, TemplateId);

	UE_LOGF(LogMassIrisReplication, Verbose
		, "[ServerSubsystem] AllocateProxy: Index=%d SchemaId=0x%08X TemplateId=%u SlotSize=%u"
		, Index, Profile.IsValid() ? Profile->SchemaId : InvalidMassNetSchemaId, TemplateId, Profile.IsValid() ? Profile->SlotSize : 0);

	return Index;
}

void UMassNetServerSubsystem::FreeProxy(int32 PoolIndex)
{
	if (ProxyPool.IsValidIndex(PoolIndex))
	{
		// Idempotency guard: a double-free would otherwise push the same index onto the free list
		// twice, so two later AllocateProxy calls would hand the same proxy to two entities and
		// cross-contaminate their replicated state. Bail if this slot is already free.
		if (ProxyFreeList.Contains(PoolIndex))
		{
			UE_LOGF(LogMassIrisReplication, Warning
				, "[ServerSubsystem] FreeProxy: Index=%d already free - ignoring double-free.", PoolIndex);
			return;
		}

		UMassNetGenericProxy* Proxy = ProxyPool[PoolIndex];
		if (Proxy)
		{
			// Safety net: stop Iris replication before recycling the slot. The normal per-entity
			// path (UMassNetDeregistrationObserver) already issues the handle-based
			// StopReplicatingNetRefHandle first, so this is a redundant no-op there. But a direct
			// caller of FreeProxy would otherwise leave Iris replicating a slot about to be reused.
			// Iris no-ops a stop on an already-stopped/unknown object. (Proxy->Reset() below clears
			// bRegisteredWithIris.)
			if (Proxy->bRegisteredWithIris)
			{
				if (UObjectReplicationBridge* Bridge = GetBridge())
				{
					Bridge->StopReplicatingNetObject(Proxy);
				}
			}
			Proxy->Reset();
		}
		ProxyFreeList.Add(PoolIndex);
		UE_LOGF(LogMassIrisReplication, Verbose
			, "[ServerSubsystem] FreeProxy: Index=%d", PoolIndex);
	}
}

UMassNetGenericProxy* UMassNetServerSubsystem::GetProxy(int32 PoolIndex) const
{
	return ProxyPool.IsValidIndex(PoolIndex) ? ProxyPool[PoolIndex] : nullptr;
}

// - Iris Bridge -

UObjectReplicationBridge* UMassNetServerSubsystem::GetBridge() const
{
	const UWorld* World = GetWorld();
	if (World == nullptr)
	{
		return nullptr;
	}

	UNetDriver* NetDriver = World->GetNetDriver();
	if (NetDriver == nullptr)
	{
		return nullptr;
	}

	UReplicationSystem* ReplicationSystem = NetDriver->GetReplicationSystem();
	if (ReplicationSystem == nullptr)
	{
		return nullptr;
	}

	return ReplicationSystem->GetReplicationBridge();
}

// - Template Registry -

uint32 UMassNetServerSubsystem::RegisterTemplate(const FSoftObjectPath& ConfigAssetPath)
{
	if (const uint32* Existing = AssetPathToTemplateId.Find(ConfigAssetPath))
	{
		return *Existing;
	}

	const uint32 NewId = NextTemplateId++;
	TemplateIdToAssetPath.Add(NewId, ConfigAssetPath);
	AssetPathToTemplateId.Add(ConfigAssetPath, NewId);
	return NewId;
}

const FSoftObjectPath* UMassNetServerSubsystem::ResolveTemplateId(uint32 TemplateId) const
{
	return TemplateIdToAssetPath.Find(TemplateId);
}
