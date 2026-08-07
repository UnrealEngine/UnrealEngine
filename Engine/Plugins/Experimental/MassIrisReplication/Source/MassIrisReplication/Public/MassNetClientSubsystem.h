// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Subsystems/WorldSubsystem.h"
#include "MassNetTypes.h"
#include "MassNetProfile.h"
#include "MassNetProfileRegistry.h"
#include "Mass/ArchetypeCompositionTypes.h"
#include "Mass/EntityHandle.h"
#include "Delegates/Delegate.h"
#include "UObject/UObjectGlobals.h"
#include "MassNetworkEntityProvider.h"
#include "MassCommonTypes.h"
#include "MassNetClientSubsystem.generated.h"

#define UE_API MASSIRISREPLICATION_API

class UMassNetGenericProxy;

/**
 * Extension delegates for the actor-rep companion plugin.
 *
 * OnClientProxyAttached broadcasts BEFORE Iris applies the initial ReplicatedStateBuffer
 * (subscribers must not read replicated fragment data via the proxy on first attach) and
 * BEFORE Mass deferred-command flushes from any composition changes the factory queued
 * during PostInstantiation.
 */
DECLARE_MULTICAST_DELEGATE_OneParam(FOnMassNetClientProxyAttached, UMassNetGenericProxy*);
DECLARE_MULTICAST_DELEGATE_OneParam(FOnMassNetClientProxyDetached, UMassNetGenericProxy*);

/**
 * Client-side network subsystem for MassIrisReplication.
 *
 * Owns:
 *   - The client proxy list (UMassNetGenericProxy instances created from incoming
 *     creation headers, not pool-managed).
 *   - The client's profile registry (FMassNetProfileRegistry - write side: built from
 *     received fragment-type paths by UMassNetObjectFactory::InstantiateReplicatedObjectFromHeader).
 *   - Client-side ECS plumbing: SpawnClientEntity, DestroyClientEntity,
 *     ApplyProxyStateToEntity, BuildClientProfile.
 *
 * Created on NM_Client and NM_ListenServer (the listen-server world simulates both
 * sides). Pure dedicated servers do not get this subsystem.
 */
UCLASS(MinimalAPI)
class UMassNetClientSubsystem : public UWorldSubsystem, public IMassNetEntityProvider
{
	GENERATED_BODY()

public:
	//~ USubsystem
	UE_API virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	UE_API virtual void Deinitialize() override;
	UE_API virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	//~ End USubsystem

	//~ IMassNetEntityProvider
	// client-side NetID -> Entity resolution. UMassAgentSubsystem queries the
	// UMassNetworkSubsystem coordinator, which forwards to this provider when MassIrisReplication is the active
	// replication path for the entity.
	UE_API virtual FMassEntityHandle FindEntityByNetID(FMassNetworkID NetID) const override;
	//~ End IMassNetEntityProvider

	// - NetID -> Entity binding (called by MassIrisReplication companion module) -

	/** Record a NetID -> client-entity binding and broadcast through UMassNetworkSubsystem so
	 *  consumers (UMassAgentSubsystem) can pair the entity with the replicated actor's
	 *  UMassAgentComponent. Internal staleness gate: a re-bind for an existing NetID overwrites
	 *  the entry (the most recent bind wins). */
	UE_API void BindEntityToNetID(FMassNetworkID NetID, FMassEntityHandle Entity);

	/** Mirror of BindEntityToNetID. Removes the binding and broadcasts unbind, but ONLY if the
	 *  stored entity still matches ExpectedEntity. The staleness gate exists because Iris can
	 *  deliver a delayed DetachedFromReplication for ProxyA after the same NetID has already
	 *  been re-bound to ProxyB (out-of-range -> in-range re-relevancy). Without the gate, ProxyA's
	 *  late detach would clobber ProxyB's fresh binding. Pass `Proxy->ClientEntityHandle` from
	 *  the detach site. Passing a default-constructed handle disables the gate (force-remove). */
	UE_API void UnbindNetID(FMassNetworkID NetID, FMassEntityHandle ExpectedEntity);

	// - Profile Registry (client-side mirror) -

	TSharedPtr<const FMassNetReplicationProfile> GetProfile(FMassNetSchemaId SchemaId) const
	{
		return ProfileRegistry.GetProfile(SchemaId);
	}

	void RegisterProfile(TSharedPtr<FMassNetReplicationProfile> Profile)
	{
		ProfileRegistry.RegisterProfile(Profile);
	}

	// - Client Entity Management -

	UE_API TSharedPtr<const FMassNetReplicationProfile> BuildClientProfile(FMassNetSchemaId SchemaId, const TArray<FString>& FragmentTypePaths);
	UE_API FMassEntityHandle SpawnClientEntity(const FMassNetReplicationProfile& Profile);
	UE_API void DestroyClientEntity(FMassEntityHandle Entity);
	/** Apply replicated state from the proxy's buffer to the entity's fragments. Returns true only
	 *  when state was actually applied; false on every early-return (invalid profile/entity, null
	 *  subsystem, no data yet, size mismatch, buffer overrun). Callers should clear the proxy's
	 *  dirty flag only on a true result so a failed apply retries next frame. */
	UE_API bool ApplyProxyStateToEntity(const UMassNetGenericProxy& Proxy, FMassEntityHandle Entity);
	UE_API void RegisterClientProxy(UMassNetGenericProxy* Proxy);
	UE_API void UnregisterClientProxy(UMassNetGenericProxy* Proxy);

	/** Apply state from all registered client proxies to their entities. Called by UMassNetClientApplyProcessor. */
	UE_API void TickClientProxies();

	/** Allocate the next per-client binding-generation counter. Stamped onto a proxy's
	 *  BindingGeneration at attach time, purely for log readability (so the same NetID across
	 *  attach/detach cycles is distinguishable in traces). NOT used as a staleness key - the
	 *  staleness gate on UnbindNetID matches against FMassEntityHandle. Not synced from
	 *  server. int32 overflow is theoretical (~2 billion attach/detach cycles per session). */
	int32 AllocateNextBindingGeneration()
	{
		return ++NextBindingGenerationCounter;
	}

	// - Extension points -

	FOnMassNetClientProxyAttached OnClientProxyAttached;
	FOnMassNetClientProxyDetached OnClientProxyDetached;

private:
#if WITH_HOT_RELOAD || WITH_LIVE_CODING
	UE_API void OnReloadComplete(EReloadCompleteReason Reason);
	FDelegateHandle ReloadCompleteHandle;
#endif

	FMassNetProfileRegistry ProfileRegistry;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UMassNetGenericProxy>> ClientProxies;

	/** NetID -> client entity, written by BindEntityToNetID / UnbindNetID. Source of truth
	 *  for IMassNetEntityProvider lookups on the MassIrisReplication side; orthogonal to ClientProxies
	 *  (which is the iteration anchor for TickClientProxies). */
	TMap<FMassNetworkID, FMassEntityHandle> NetIDToEntity;

	int32 NextBindingGenerationCounter = 0;
};

#undef UE_API
