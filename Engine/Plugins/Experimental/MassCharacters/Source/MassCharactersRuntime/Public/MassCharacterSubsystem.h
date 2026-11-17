// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Map.h"
#include "Containers/Set.h"
#include "CoreMinimal.h"
#include "InstanceDataTypes.h"
#include "InstancedStaticMeshDelegates.h"
#include "Delegates/IDelegateInstance.h"
#include "Iris/ReplicationSystem/NetRefHandle.h"
#include "Mass/Requirements.h"
#include "Net/Core/Connection/ConnectionHandle.h"
#include "MassCharacterClientConfig.h"
#include "MassCharacterComponent.h"
#include "MassCharacterTypes.h"
#include "MassSubsystemBase.h"
#include "MassRepresentationSubsystem.h"
#include "UObject/ObjectKey.h"
#include "UObject/WeakObjectPtr.h"
#include "UObject/WeakObjectPtrTemplates.h"
#include "MassSystem.h"
#include "MassCharacterSubsystem.generated.h"

#define UE_API MASSCHARACTERSRUNTIME_API

class APlayerController;
class UReplicationSystem;
class UMassSpawnerSubsystem;
class UMassSimulationSubsystem;
class ACharacter;
class UMassCharacterPawnReplicationFilterProcessor;
class UMassEntityConfigAsset;
class UMassVisualizationComponent;
class UMassNetGenericProxy;

/**
 *
 */
UCLASS(MinimalAPI)
class UMassCharacterSubsystem : public UMassRepresentationSubsystem
{
	GENERATED_BODY()

public:
	FMassEntityTemplateID RegisterCharacterComponent(UMassCharacterComponent* CharacterComponent);
	void UnregisterCharacterComponent(UMassCharacterComponent* CharacterComponent);

	void NotifyCharacterComponentReplicated(UMassCharacterComponent* CharacterComponent);
	void NotifyCharacterComponentDestroyed(const UMassCharacterComponent* CharacterComponent);
	bool IsPawnLocallySpawnedForEntity(FMassNetworkID EntityNetID) const;
	bool IsPawnVisualizationReadyForEntity(FMassNetworkID EntityNetID) const;
	void SetPawnVisualizationEnabledForEntity(FMassNetworkID EntityNetID, bool bVisible);
	bool IsPawnVisualizationEnabledForEntity(FMassNetworkID EntityNetID) const;
	ACharacter* GetPawnForEntity(FMassNetworkID EntityNetID) const;

	// Combined single-lookup version: checks readiness, sets mesh visibility, and returns the spawned pawn.
	// Returns true and sets OutPawn if visualization is ready; returns false (OutPawn = nullptr) otherwise.
	// Prefer this over calling IsPawnVisualizationReadyForEntity + SetPawnVisualizationEnabledForEntity + GetPawnForEntity separately.
	bool UpdatePawnVisualizationStatus(FMassNetworkID EntityNetID, ACharacter*& OutPawn);

	// Client-side suppression of the Mass entity's local visualization (ISM/ISKM instance).
	// Set true when game code is providing its own visual for the underlying pawn (e.g. a local
	// ragdoll on death) and the Mass instance would otherwise double up. The visualization processor
	// honors this on its next tick, tearing down any existing skinned-mesh instance.
	// Passing false is for teardown only. Re-enabling a live entity renders nothing until a later reference update re-tags it.
	UE_API void SetLocalVisualizationDisabledForEntity(FMassNetworkID EntityNetID, bool bDisabled);
	UE_API bool IsLocalVisualizationDisabledForEntity(FMassNetworkID EntityNetID) const;

	FTransform GetSpawnedPawnTransformForEntity(FMassNetworkID EntityNetID) const;

	void SetPawnReplicatedToConnection(UE::Net::FNetRefHandle NetRefHandle, uint32 ConnectionId, bool bShouldReplicate);

	struct FPawnReplicationUpdateInfo
	{
		UE::Net::FNetRefHandle NetRefHandle;
		uint32 ConnectionId;
		bool bShouldReplicate;
	};
	const TArray<FPawnReplicationUpdateInfo>& GetPendingPawnReplicationUpdateInfos();
	void ClearPendingPawnReplicationUpdateInfos();

	/** Replicates NetRefHandle to every connection on the Mass grid filter, subject only to distance
	 *  culling. For an owner left on the filter with no entity. */
	void SetPawnAlwaysReplicated(UE::Net::FNetRefHandle NetRefHandle);
	const TArray<UE::Net::FNetRefHandle>& GetPendingAlwaysReplicatedRefHandles() const;
	void ClearPendingAlwaysReplicatedRefHandles();

	/** Puts OwnerRefHandle on the Mass grid filter with UMassCharacterSettings::PawnGridFilterProfile.
	 *  Joining again after a leave re-adds the object, so clients lose it until the new entity's first
	 *  pawn replication pass. */
	bool TryRegisterForIrisFilter(const AActor* Owner, UE::Net::FNetRefHandle OwnerRefHandle, UReplicationSystem* ReplicationSystem);

	UE_API bool MakeSkinnedMeshVisualizationDescFromDataAsset(const UMassCharacterISKMDataAsset* InDataAsset, FSkinnedMeshInstanceVisualizationDesc& OutDesc);

	/** Client only. Resolves VisObject through the entity's visualization handler and caches a valid desc for VisObject. */
	FSkinnedMeshInstanceVisualizationDescHandle ResolveVisualizationDesc(const UObject* VisObject, FMassEntityHandle Entity, EMassCharacterVisualizationStatus& OutStatus);

	/** True when a visualization handler resolved VisObject to Handle. */
	UE_API bool IsDescForVisualizationObject(FSkinnedMeshInstanceVisualizationDescHandle Handle, const UObject* VisObject) const;

	/** Desc handle for DataAsset, built and registered on first use. Invalid for an asset that fails to build a desc. */
	UE_API FSkinnedMeshInstanceVisualizationDescHandle FindOrAddDescHandleForDataAsset(const UMassCharacterISKMDataAsset* DataAsset);

	/** Server-side. Clamps Config against the per-trait ranges and replaces the (PC, prefix) entry.
	 *  bOptedIn OFF->ON transitions are recorded for ConsumePendingReplicationInit. */
	UE_API void SetClientConfig(APlayerController* PC, FName CVarPrefix, const FMassCharacterClientConfig& Config);

	/** False signals "use trait fallback values, treat bOptedIn as false". */
	UE_API bool TryGetClientConfig(const APlayerController* PC, FName CVarPrefix, FMassCharacterClientConfig& OutConfig) const;

	/** Returns true exactly once per OFF->ON bOptedIn transition for (PC, prefix). */
	UE_API bool ConsumePendingReplicationInit(APlayerController* PC, FName CVarPrefix);

protected:

	// USubsystem BEGIN
	UE_API virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	UE_API virtual void PostInitialize() override;
	UE_API virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	UE_API virtual void Deinitialize() override;
	// USubsystem END

	void OnProcessingPhaseStarted(const float DeltaSeconds, const EMassProcessingPhase Phase);

private:
	// The replication filter processor consumes ConnectionId-keyed cleanup state queued here.
	friend class UMassCharacterPawnReplicationFilterProcessor;

	/** Called every PrePhysics tick. Resubscribes and full-resets on RepSystem create/destroy/recreate. */
	void SyncReplicationSystemSubscription();
	/** Cleans up subscription state when the current ReplicationSystem is being abandoned (destroyed, swapped, or torn down). */
	void UnsubscribeFromReplicationSystem();
	/** Subscribes to a freshly-discovered ReplicationSystem so we receive connection-removed events. */
	void SubscribeToReplicationSystem(UReplicationSystem* RepSystem);
	/** Handler invoked by Iris when a parent connection is removed. Strips queued replication updates
	 *  synchronously and queues per-entity cleanup for the next processor tick. */
	void HandleIrisConnectionRemoved(UE::Net::FConnectionHandle ConnectionHandle);

	/** Connection IDs that need per-entity PawnSpawnTime / OwningConnectionId cleanup on the next processor tick. */
	const TSet<uint32>& GetPendingConnectionRemovals() const;
	void ClearPendingConnectionRemovals();

	/** True when the ReplicationSystem was destroyed/recreated since the last processor tick. */
	bool IsFullResetPending() const;
	void ClearFullResetPending();

	TMap<FMassEntityTemplateID, TArray<UMassCharacterComponent*>> PendingCharacterEntities;
	
	TSharedPtr<FMassEntityManager> EntityManager;
	
	UPROPERTY(Transient)
	TObjectPtr<UMassSpawnerSubsystem> SpawnerSystem;

	UPROPERTY(Transient)
	TObjectPtr<UMassSimulationSubsystem> SimulationSystem;

	// The configs registered from UMassCharacterSettings. Their templates reference the visualization handler only
	// weakly, so the configs are kept loaded to keep the handler class alive.
	UPROPERTY(Transient)
	TArray<TObjectPtr<UMassEntityConfigAsset>> RegisteredEntityConfigs;

	TMap<FMassNetworkID, TWeakObjectPtr<UMassCharacterComponent>> ReplicatedPawns;

	// Client-side NetIDs whose Mass visualization is currently suppressed by game code. The flag
	// outlives the owning character component (the pawn can be locally destroyed before the Mass
	// entity is); entries are cleared by UMassCharacterVisualizationInstanceRemover when the
	// underlying Mass entity is finally destroyed.
	TSet<FMassNetworkID> LocallyDisabledVisualizations;

	void HandlePendingInitialization();

	/** Copies the server entity's FMassNetworkIDFragment NetID onto the allocated proxy, which
	 *  MassIrisReplication then carries to the client in the creation header. */
	void HandleServerProxyAllocated(FMassEntityHandle EntityHandle, UMassNetGenericProxy* Proxy);

	/** Writes the proxy's replicated NetID into the client entity's FMassNetworkIDFragment so the
	 *  client pawn/entity correlation keyed on FMassNetworkID (ReplicatedPawns) resolves. */
	void HandleClientProxyAttached(UMassNetGenericProxy* Proxy);

	/** Tags a character entity for UMassCharacterVisInitProcessor when its proxy's object references change and it is
	 *  unbound or bound to a different key. */
	void RequestVisualizationInit(UMassNetGenericProxy* Proxy);


	// Handle for our subscription to UMassNetServerSubsystem::OnServerProxyAllocated.
	FDelegateHandle ServerProxyAllocatedHandle;
	// Handle for our subscription to UMassNetClientSubsystem::OnClientProxyAttached.
	FDelegateHandle ClientProxyAttachedHandle;
	FDelegateHandle ClientProxyObjectRefsAppliedHandle;

	// Built from UMassCharacterVisInitProcessor::AddBindingRequirements, so only entities the processor binds get tagged.
	FMassFragmentRequirements VisInitBindingRequirements;

	// Many entities share a few data assets, so each one builds and registers its desc once. Lives as long as the
	// world, so an edit to a data asset applies from the next world. Each cached handle is pinned, so a trait removing
	// the same desc cannot invalidate it.
	TMap<TObjectKey<UMassCharacterISKMDataAsset>, FSkinnedMeshInstanceVisualizationDescHandle> DescHandleByDataAsset;

	// Descs that visualization handlers resolved, by key; pinned like DescHandleByDataAsset. Handlers with different layouts
	// can resolve one key to different descs. Entries live as long as the world, so handlers should use long-lived keys
	// such as assets.
	TMultiMap<TObjectKey<UObject>, FSkinnedMeshInstanceVisualizationDescHandle> DescHandlesByKeyObject;

	// The visualization component the desc caches were filled against, and its GetClearAllCount() then. Clearing or
	// replacing the component frees every desc along with its pins, so the caches are dropped when either changes.
	TWeakObjectPtr<const UMassVisualizationComponent> DescCacheVisualizationComponent;
	uint32 DescCacheClearAllCount = 0;

	/** Whether the desc caches still hold handles to descs on the current visualization component. */
	bool AreDescCachesCurrent() const;

	/** Empties the desc caches when they hold handles freed by clearing or replacing the visualization component. */
	void ResetStaleDescCaches();

	// Visualization keys no handler resolved, so each one warns once.
	TSet<TObjectKey<UObject>> LoggedInvalidVisualizationObjects;

	TArray<FPawnReplicationUpdateInfo> PendingPawnReplicationUpdateInfos;

	// See SetPawnAlwaysReplicated. Kept separate from PendingPawnReplicationUpdateInfos: entries here
	// have no ConnectionId, and HandleIrisConnectionRemoved's per-ConnectionId cleanup of that array
	// does not apply to them.
	TArray<UE::Net::FNetRefHandle> PendingAlwaysReplicatedRefHandles;

	// Iris connection IDs that need per-entity PawnSpawnTime / OwningConnectionId cleanup on the next processor tick.
	TSet<uint32> PendingConnectionRemovals;

	// Handle for our subscription to UReplicationSystem::OnConnectionRemoved.
	FDelegateHandle ConnectionRemovedHandle;

	// The ReplicationSystem we subscribed to. Used to detect destroy/recreate (e.g. RestartIrisSystem,
	// TryUpgradeNetworkFeatures, hotfix flows) so we can resubscribe and trigger a full state reset.
	TWeakObjectPtr<UReplicationSystem> SubscribedReplicationSystem;

	// Set when the ReplicationSystem was destroyed/recreated. Processor consumes this on next tick.
	bool bFullResetPending = false;

	// Outer key PC, inner key cvar prefix. Per-prefix RPCs merge into the inner map without
	// disturbing other prefixes.
	TMap<TWeakObjectPtr<APlayerController>, TMap<FName, FMassCharacterClientConfig>> ClientConfigs;

	// One-shot flags for OFF->ON bOptedIn transitions; the filter processor consumes them to flush
	// bypass-mode state on the first opted-in tick.
	TMap<TWeakObjectPtr<APlayerController>, TSet<FName>> PendingReplicationInit;
};

USTRUCT()
struct FMassSystem_MassCharacterSubsystem : public FMassSystem
{
	GENERATED_BODY()
};

UE_DECLARE_MASS_SUBSYSTEM_WRAPPER(UMassCharacterSubsystem, FMassSystem_MassCharacterSubsystem, /*GameThreadOnly=*/true, /*ThreadSafeWrite=*/false);

#undef UE_API
