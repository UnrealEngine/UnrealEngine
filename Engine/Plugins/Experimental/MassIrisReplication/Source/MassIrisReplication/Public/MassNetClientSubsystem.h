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
#include "UObject/WeakObjectPtrTemplates.h"
#include "MassNetworkEntityProvider.h"
#include "MassCommonTypes.h"
#include "Engine/EngineBaseTypes.h"
#include "Misc/Guid.h"
#include "MassNetClientSubsystem.generated.h"

#define UE_API MASSIRISREPLICATION_API

class UMassNetGenericProxy;
class UMassSpawnerSubsystem;
struct FMassEntityManager;

/**
 * Extension delegates for the actor-rep companion plugin. OnClientProxyAttached broadcasts as soon as
 * the client entity exists; UMassNetClientApplyProcessor fills its replicated fragment data later that frame.
 */
DECLARE_MULTICAST_DELEGATE_OneParam(FOnMassNetClientProxyAttached, UMassNetGenericProxy*);
DECLARE_MULTICAST_DELEGATE_OneParam(FOnMassNetClientProxyDetached, UMassNetGenericProxy*);
/** Broadcast after a proxy's replicated object references are written into its entity, including when a
 *  reference that arrived unresolved resolves later. */
DECLARE_MULTICAST_DELEGATE_OneParam(FOnMassNetClientProxyObjectRefsApplied, UMassNetGenericProxy*);

/**
 * Why a creation header was refused. Reporting is gated per (SchemaId, cause), so a transient refusal
 * cannot mask a later one with a different cause for the same archetype.
 */
enum class EMassNetClientRefusal : uint8
{
	NoPaths,
	UnresolvedTypes,
	NonFragmentType,
	NoPayload,
	SchemaMismatch,
	Count
};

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

	/**
	 * Cap on each of the reported-refusal sets. Past it a SchemaId is never recorded, so it logs on every
	 * header that carries it instead of once.
	 */
	static constexpr int32 MaxReportedRefusals = 256;

	// - Client Entity Management -

	/** ExtraScopePaths are scope markers the sender armed that carry no payload, so they are absent from
	 *  FragmentTypePaths; resolution needs both to arm the same rules the sender did. */
	UE_API TSharedPtr<const FMassNetReplicationProfile> BuildClientProfile(FMassNetSchemaId SchemaId
		, const TArray<FString>& FragmentTypePaths
		, const TArray<FString>& ExtraScopePaths = {});
	UE_API FMassEntityHandle SpawnClientEntity(const FMassNetReplicationProfile& Profile);
	UE_API void DestroyClientEntity(FMassEntityHandle Entity);
	/** Apply replicated state from the proxy's buffer to the entity's fragments. Returns true only
	 *  when state was actually applied; false on every early-return (invalid profile/entity, null
	 *  subsystem, no data yet, size mismatch, buffer overrun). Callers should clear the proxy's
	 *  dirty flag only on a true result so a failed apply retries next frame. */
	UE_API bool ApplyProxyStateToEntity(const UMassNetGenericProxy& Proxy, FMassEntityHandle Entity);
	/** Apply the proxy's replicated object references to the entity's fragments. False while the reference array
	 *  length differs from the profile's. */
	UE_API bool ApplyProxyObjectRefsToEntity(const UMassNetGenericProxy* Proxy, FMassEntityHandle Entity);
	/** Retain the proxy and create its entity, deferring until a named template is available. */
	UE_API void RegisterClientProxy(UMassNetGenericProxy* Proxy);
	/** Stop tracking the proxy and cancel pending creation. Disposal of an already-attached entity
	 *  stays with the caller. */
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
	FOnMassNetClientProxyObjectRefsApplied OnClientProxyObjectRefsApplied;
	FOnMassNetClientProxyDetached OnClientProxyDetached;

private:
	/** World-scoped lookups resolved once per creation pass and shared by every proxy in it. */
	struct FClientEntityCreationPass
	{
		UWorld* World = nullptr;
		FMassEntityManager* EntityManager = nullptr;
		UMassSpawnerSubsystem* SpawnerSubsystem = nullptr;
	};

	/** Fills OutPass when this world can create client entities right now. */
	bool TryBeginCreationPass(FClientEntityCreationPass& OutPass);

	/** Creates an entity for every proxy whose template is registered and requeues the rest. Proxies
	 *  whose creation can never succeed in this world are dropped. */
	void CreateClientEntities(TConstArrayView<TWeakObjectPtr<UMassNetGenericProxy>> Proxies
		, const FClientEntityCreationPass& Pass);

	/** Warns once per template whose proxies stay queued past the configured threshold. */
	void ReportSlowPendingCreation(float DeltaSeconds);

	void OnWorldPreActorTick(UWorld* World, ELevelTick TickType, float DeltaSeconds);
	FDelegateHandle WorldPreActorTickHandle;

	/** ClientProxies owns these objects; this list only tracks creation retries. */
	TArray<TWeakObjectPtr<UMassNetGenericProxy>> PendingClientProxies;

	/** Swapped with PendingClientProxies for the duration of a retry pass, so a pass reaching the
	 *  queue's high-water mark allocates nothing on later frames. */
	TArray<TWeakObjectPtr<UMassNetGenericProxy>> PendingProxiesScratch;

	/** A template that queued proxies are waiting on. Dropped once none of its proxies are queued. */
	struct FPendingTemplateWait
	{
		FGuid TemplateConfigGuid;
		uint32 TemplateFlavorHash = 0;
		/** How long this template has had queued proxies without a break, in seconds. */
		float WaitSeconds = 0.f;
		int32 NumQueuedProxies = 0;
		bool bReported = false;
	};
	TArray<FPendingTemplateWait> PendingTemplateWaits;

	/** Set by Deinitialize. A late Iris PostInstantiation is dropped once it is true, since the
	 *  subsystem will never run another creation pass. */
	bool bDeinitialized = false;

#if WITH_HOT_RELOAD || WITH_LIVE_CODING
	UE_API void OnReloadComplete(EReloadCompleteReason Reason);
	FDelegateHandle ReloadCompleteHandle;
#endif

	FMassNetProfileRegistry ProfileRegistry;

	/**
	 * Causes already reported per refused SchemaId, one bit per EMassNetClientRefusal. Every entity of a
	 * refused archetype arrives with the same header, so without this the rejection would log once per entity.
	 * Diagnostics only: no classification or profile-building decision consults it, so a refused header is
	 * rebuilt in full every time it arrives and a later header carrying the same SchemaId gets a full,
	 * independent attempt. Grows with the number of distinct archetypes the server sends, bounded by
	 * MaxReportedRefusals. Cleared wherever ProfileRegistry is.
	 */
	TMap<FMassNetSchemaId, uint8> ReportedRefusalCauses;
	static_assert(static_cast<uint8>(EMassNetClientRefusal::Count) <= 8, "Cause mask is a uint8.");

	/** SchemaIds whose reference array length mismatch has been logged, so the per-frame retry logs once. */
	TSet<FMassNetSchemaId> ReportedObjectRefMismatches;

	/** SchemaIds whose resolved reference class mismatch has been logged. */
	TSet<FMassNetSchemaId> ReportedObjectRefClassMismatches;

	/** Whether this SchemaId has yet to report this cause. */
	bool ShouldReportRefusal(FMassNetSchemaId SchemaId, EMassNetClientRefusal Cause) const;

	/** Records the cause and returns null, so each refusal site ends in one return. */
	TSharedPtr<const FMassNetReplicationProfile> RefuseProfile(FMassNetSchemaId SchemaId, EMassNetClientRefusal Cause);

	UPROPERTY(Transient)
	TArray<TObjectPtr<UMassNetGenericProxy>> ClientProxies;

	/** NetID -> client entity, written by BindEntityToNetID / UnbindNetID. Source of truth
	 *  for IMassNetEntityProvider lookups on the MassIrisReplication side; orthogonal to ClientProxies
	 *  (which is the iteration anchor for TickClientProxies). */
	TMap<FMassNetworkID, FMassEntityHandle> NetIDToEntity;

	int32 NextBindingGenerationCounter = 0;

	TSharedPtr<FMassEntityManager> EntityManager;
};

#undef UE_API
