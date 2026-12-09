// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Subsystems/WorldSubsystem.h"
#include "MassNetTypes.h"
#include "MassNetProfile.h"
#include "MassNetProfileRegistry.h"
#include "Mass/ArchetypeCompositionTypes.h"
#include "Mass/EntityHandle.h"
#include "Delegates/Delegate.h"
#include "UObject/UObjectGlobals.h"
#include "MassNetServerSubsystem.generated.h"

#define UE_API MASSIRISREPLICATION_API

class UMassNetGenericProxy;
class UObjectReplicationBridge;

namespace UE::Net
{
	// Lightweight local re-typedef of the Iris alias (canonically UE::Net::FNetObjectFactoryId in
	// Iris/ReplicationSystem/NetObjectFactoryRegistry.h) so this public header doesn't pull the Iris
	// module - which is a PRIVATE dependency - onto every downstream consumer. Identical underlying
	// type (uint8), so it co-exists with the real Iris header in any TU that includes both.
	using FNetObjectFactoryId = uint8;
}

/**
 * Extension delegate for the actor-rep companion plugin.
 *
 * IMPORTANT: OnServerProxyAllocated fires from inside UMassNetRegistrationProcessor's
 * ForEachEntityChunk. Subscribers must do read-only entity access only - no AddFragment
 * or deferred command-buffer ops from inside the handler.
 */
DECLARE_MULTICAST_DELEGATE_TwoParams(FOnMassNetServerProxyAllocated, FMassEntityHandle, UMassNetGenericProxy*);

/**
 * Server-side network subsystem for MassIrisReplication.
 *
 * Owns:
 *   - The proxy pool (UMassNetGenericProxy instances backing server-driven entities).
 *   - The server's profile registry (FMassNetProfileRegistry - write side: built from
 *     archetype composition on first encounter by UMassNetRegistrationProcessor).
 *   - The template-ID registry mapping FSoftObjectPath -> uint32 for the creation header.
 *   - The Iris bridge accessor.
 *   - The MassNet factory ID (queried by the registration processor when calling
 *     StartReplicatingRootObject).
 *
 * Created on NM_DedicatedServer and NM_ListenServer. Pure clients (NM_Client) do not get
 * this subsystem - they get UMassNetClientSubsystem instead.
 */
UCLASS(MinimalAPI)
class UMassNetServerSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	//~ USubsystem
	UE_API virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	UE_API virtual void Deinitialize() override;
	UE_API virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	//~ End USubsystem

	// - Profile Registry -

	TSharedPtr<const FMassNetReplicationProfile> GetProfile(FMassNetSchemaId SchemaId) const
	{
		return ProfileRegistry.GetProfile(SchemaId);
	}

	void RegisterProfile(TSharedPtr<FMassNetReplicationProfile> Profile)
	{
		ProfileRegistry.RegisterProfile(Profile);
	}

	// - Proxy Pool -

	/** Allocate a proxy from the pool. Returns pool index. */
	UE_API int32 AllocateProxy(TSharedPtr<const FMassNetReplicationProfile> Profile, uint32 TemplateId = 0);

	/** Return a proxy to the pool. */
	UE_API void FreeProxy(int32 PoolIndex);

	/** Get proxy by pool index. */
	UE_API UMassNetGenericProxy* GetProxy(int32 PoolIndex) const;

	// - Iris Bridge -

	UE_API UObjectReplicationBridge* GetBridge() const;

	/** Resolves the MassNet factory id by name (warning once while unregistered). Not cached: ids are provisional until the Iris factory registry locks. */
	UE_API UE::Net::FNetObjectFactoryId GetFactoryId();

	// - Template Registry -

	UE_API uint32 RegisterTemplate(const FSoftObjectPath& ConfigAssetPath);
	UE_API const FSoftObjectPath* ResolveTemplateId(uint32 TemplateId) const;

	// - Extension points -

	FOnMassNetServerProxyAllocated OnServerProxyAllocated;

private:
#if WITH_HOT_RELOAD || WITH_LIVE_CODING
	UE_API void OnReloadComplete(EReloadCompleteReason Reason);
	FDelegateHandle ReloadCompleteHandle;
#endif

	FMassNetProfileRegistry ProfileRegistry;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UMassNetGenericProxy>> ProxyPool;

	// Free pool slots. A TSet (not a TArray) so FreeProxy's already-free guard is an O(1) Contains:
	// FreeProxy runs per-entity from the deregistration observer, so a bulk teardown of K crowd
	// entities sharing an archetype would be O(K^2) with a linear-scan guard.
	TSet<int32> ProxyFreeList;

	// One-shot guard so GetFactoryId's factory-not-registered warning doesn't repeat every call.
	bool bWarnedMissingFactoryId = false;

	TMap<uint32, FSoftObjectPath> TemplateIdToAssetPath;
	TMap<FSoftObjectPath, uint32> AssetPathToTemplateId;
	uint32 NextTemplateId = 1;
};

#undef UE_API
