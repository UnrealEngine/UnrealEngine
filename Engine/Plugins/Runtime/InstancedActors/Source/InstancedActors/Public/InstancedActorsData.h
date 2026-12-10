// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "InstancedActorsTypes.h"
#include "InstancedActorsReplication.h"
#include "MassEntityConfigAsset.h"
#include "MassEntityTemplate.h"
#include "HAL/CriticalSection.h"
#include "Containers/BitArray.h"
#include "Interfaces/Interface_ActorSubobject.h"

#include "InstancedActorsData.generated.h"

#define UE_API INSTANCEDACTORS_API

class AInstancedActorsManager;
class UMassSpawnerSubsystem;
struct FInstancedActorsMassSpawnData;
struct FInstancedActorsSettings;
struct FMassRepresentationFragment;
struct FMassExecutionContext;

namespace UE::InstancedActors
{
	struct FDeferredDespawnResources;
	namespace CVars
	{
		extern bool bFlagSharedFragmentInsteadOfNullify;
	}
}

namespace UE::InstancedActors
{
struct FExemplarActorData
{
	~FExemplarActorData();

	TObjectPtr<AActor> Actor;
private:
	FExemplarActorData(AActor* InActor, UInstancedActorsSubsystem* InInstancedActorSubsystem)
		: Actor(InActor)
		, InstancedActorsSubsystem(InInstancedActorSubsystem)
	{
	}

	UInstancedActorsSubsystem* InstancedActorsSubsystem;

	friend class ::UInstancedActorsSubsystem;
};
} // UE::InstancedActors

/** Requested class, tags, ID and manager array slot replicated for an injected IAD */
USTRUCT()
struct FInstancedActorsInjectedSource
{
	GENERATED_BODY()

	UPROPERTY()
	TSubclassOf<AActor> SourceActorClass;

	UPROPERTY()
	FInstancedActorsTagSet AdditionalTags;

	UPROPERTY()
	uint16 InstanceDataID = 0;

	// Composite actor instance handles use the server array slot, not InstanceDataID
	UPROPERTY()
	int32 InstanceDataSlot = INDEX_NONE;
};

// @todo there's a lot of public variables in this class, and properties are mixed with functions. A refactor is coming soon.

/**
 * Instances of one actor class, addressed by stable indices within this data
 * Cooked instances load from InstanceTransforms, injected instances are appended on authority and replicated to clients
 * @see AInstancedActorsManager
 */
UCLASS(MinimalAPI, DefaultToInstanced)
class UInstancedActorsData : public UObject, public IInterface_ActorSubobject
{
	GENERATED_BODY()

public:
	friend AInstancedActorsManager;

	// Initialize settings, default visualization and the Mass template for initial startup or a new injected source
	// Source or manager teardown during template construction callbacks is not supported
	UE_API void Initialize();

	// Called in AInstancedActorsManager::InitializeModifyAndSpawnEntities to spawn Mass entities for each instance
	// Requires Initialize for the current life, a spawn attempt may create no entities
	UE_API void SpawnEntities();
	// Retire this life's entities and visualizations, rebuilding working transforms for a possible local respawn
	// Sources detached from replication never respawn, so they skip the rebuild and keep no valid instances
	// Received injected sources re-cache their {InstanceIndex, Actor} links in CachedSetReplicatedActorRequests for the next spawn
	// Does not update replicated injected transforms or end the received source's lifetime
	// When deferred destruction is enabled and Mass disallows synchronous mutation, a command owns resource cleanup
	// Lifecycle callbacks are synchronous and do not signal completion of deferred destruction
	// Deinitialize retires shared state and releases resources still owned by this IAD
	UE_API void DespawnEntities();

	UE_DEPRECATED(5.8, "Using DespawnEntities with a parameter is deprecated.")
	UE_API void DespawnEntities(bool bIsSwitchingSubsystems);

	// Call after DespawnEntities to retire shared state and release remaining resources under the release policy
	// Resources already transferred to a Mass command remain owned by that command
	// Received injected sources notify OnDeinitialize at most once per initialized life
	UE_API void Deinitialize();

	UFUNCTION(BlueprintPure, Category = InstancedActors)
	UE_API AInstancedActorsManager* GetManager() const;

	UE_API AInstancedActorsManager& GetManagerChecked() const;

	/** True for injected additions rather than populations loaded from cooked content */
	bool IsInjectedInstanceData() const { return bInjectedInstanceData; }

	/** Requested class before IA settings replace ActorClass, null for cooked data */
	TSubclassOf<AActor> GetInjectedSourceActorClass() const { return bInjectedInstanceData ? InjectedSource.SourceActorClass : TSubclassOf<AActor>(); }

	/** 
	 * Source identity sent when this IAD starts replicating
	 * The server assigns InstanceDataSlot when adding this IAD to its array, clients use the same slot
	 * Client array insertion and entity spawning wait for subsystem ticks
	 */
	const FInstancedActorsInjectedSource& GetInjectedSource() const { return InjectedSource; }

	/**
	 * Stored injected transforms in manager local space, appends invalidate the view
	 * Authority retains live originals, clients store decoded live transforms
	 * Removed or not yet received slots have zero scale, indices are never compacted or reused
	 * Client storage need not include the server's trailing removed slots
	 * Entity movement does not update these records
	 * @see AInstancedActorsManager::InjectActorInstance
	 */
	TConstArrayView<FTransform> GetInjectedLocalTransforms() const { return InjectedLocalTransforms; }

	// Accepted membership on authority or last imported membership on clients, not local prediction
	UE_API bool IsInjectedInstanceLive(FInstancedActorsInstanceIndex InstanceIndex) const;

	/** Replicated live transforms grouped by stable index range, not one UObject per instance */
	TConstArrayView<FInstancedActorsInjectedTransformChunk> GetReplicatedInjectedTransformChunks() const { return ReplicatedInjectedTransforms.GetChunks(); }

	// Returns the 'owning' UInstancedActorsData for EntityHandle by checking it's FInstancedActorsFragment (if any)
	// returning nullptr for unknown entities.
	static UE_API UInstancedActorsData* GetInstanceDataForEntity(const FMassEntityManager& EntityManager, const FMassEntityHandle EntityHandle);

	UE_API FInstancedActorsInstanceIndex GetInstanceIndexForEntity(const FMassEntityHandle EntityHandle) const;

	UE_API FMassEntityHandle GetEntity(FInstancedActorsInstanceIndex InstanceIndex) const;

	UE_API void SetSharedInstancedActorDataStruct(FSharedStruct InSharedStruct);

	/**
	 * Per-life re-init of this IAD's shared fragment (re-point InstanceData, clear the despawned flag, reset BulkLOD).
	 * Returns the shared struct; the caller decides whether to cache it via SetSharedInstancedActorDataStruct. Shared by
	 * BuildTemplate and CreateEntityTemplate (base-template reuse skips BuildTemplate on respawn).
	 */
	UE_API FSharedStruct RefreshSharedFragmentForCurrentLife(FMassEntityManager& EntityManager);

	/**
	 * Stamps the per-life representation default (default visualization's StaticMeshDescHandle + low-res->high-res
	 * fallback) onto an entity template's FMassRepresentationFragment. Shared by BuildTemplate and CreateEntityTemplate.
	 */
	UE_API void StampDefaultRepresentation(FMassRepresentationFragment& RepresentationFragment) const;

	/** @return current Bulk LOD of this InstancedActorData instance */
	EInstancedActorsBulkLOD GetBulkLOD() const
	{
		if (const FInstancedActorsDataSharedFragment* DataFragment = SharedInstancedActorDataStruct.GetPtr<FInstancedActorsDataSharedFragment>())
		{
			return DataFragment->BulkLOD;
		}
		ensureMsgf(bHasEverInitialized == false, TEXT("We expect to hit this path only if the IAD instance has not been initialized yet."));
		return EInstancedActorsBulkLOD::MAX;
	}

	// Identifying integer, unique within outer IAM, used for identifying matching persistence records
	// Incrementally assigned in GetOrCreateActorInstanceData
	// Injected IDs are assigned when added to the server manager, clients copy the replicated ID
	UPROPERTY(VisibleAnywhere, Category=InstancedActors)
	uint16 ID;

	// The fully realized actor type for these instances
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category=InstancedActors)
	TSubclassOf<AActor> ActorClass;

	const FInstancedActorsTagSet& GetAdditionalTags() const
	{
		return AdditionalTags;
	}

	template<typename T>
	const std::remove_const_t<T>* GetSettingsPtr() const
	{
		return SharedSettings.GetPtr<const std::remove_const_t<T>>();
	}

	template<typename T>
	const std::remove_const_t<T>& GetSettings() const
	{
		return SharedSettings.Get<const std::remove_const_t<T>>();
	}

	void SetSharedSettings(const FConstSharedStruct& InSharedSettings)
	{
		SharedSettings = InSharedSettings;
	}

	// This event virtual is public because it is called by InstancedActorsStationaryLODBatchProcessor
	virtual void OnBulkLODChanged(EInstancedActorsBulkLOD NewBulkLOD)
	{
	}

protected:

	virtual void OnInitialize()
	{
	}

	virtual void OnSpawnEntities()
	{
	}

	// Called after each injected batch spawns, once Bounds include it, so possibly several times per life
	// OnSpawnEntities stays a whole population hook and does not run for these batches
	// On clients this fires before ApplyReplicatedStateAfterBatchSpawn runs, so the batch's replicated deltas
	// and cached actor links are not applied yet and the manager is still Initializing
	// Skipped when a creation callback already despawned this source
	// @todo an injected source's first life only runs batches, so it gets OnDespawnEntities without OnSpawnEntities
	virtual void OnInjectedInstanceBatchSpawned()
	{
	}

	virtual void OnDespawnEntities()
	{
	}

	virtual void OnDeinitialize()
	{
	}

#if WITH_EDITOR
	// Called from GetOrCreateActorInstanceData after EditorPreviewISMComponents are first created,
	// allowing subclasses to customize them (e.g. apply material overrides).
	virtual void OnEditorPreviewISMCsCreated()
	{
	}
#endif

	// Delimiting tag set to group sets of instances
	UPROPERTY(VisibleAnywhere, Category=InstancedActors)
	FInstancedActorsTagSet AdditionalTags;
	
	// Compiled settings for these instances, compiled and cached in BeginPlay.
	// Note: Can also be refreshed on demand in PIE, using IA.RefreshSettings CVar
	FConstSharedStruct SharedSettings;
	/*
	@todo note that at the moment Settings do not contain UObjects so we don't need to track the references. But it's a good
	idea to support UObject properties in settings, so we'll add something like the folowing soon:

		void UInstancedActorsData::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
		{
			Super::AddReferencedObjects(InThis, Collector);

			const UInstancedActorsData* Data = Cast<UInstancedActorsData>(InThis);
			check(Data);
		  if (SharedSettings.IsValid())
		  {
			Collector.AddPropertyReferencesWithStructARO(SharedSettings->GetScriptStruct(), SharedSettings->GetMemory(), Data);
		  }
		}	
	*/

public:
	// Working transforms in manager local space, loaded for cooked data or rebuilt when entities despawn
	// Cleared after spawning, zero scale entries represent removed instances
	// Pending injected additions use InjectedLocalTransforms instead
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category=InstancedActors)
	TArray<FTransform> InstanceTransforms;

	// Number of instances to spawn, or remaining tracked entities after spawning
	// Pending injected records are not included
	// @see InstanceTransforms
	UPROPERTY()
	uint16 NumValidInstances = 0;

	// Combined mesh bounds in manager local space, injected batches expand these without shrinking on removal
	UPROPERTY()
	FBox Bounds = FBox(ForceInit);

	// Number of consumed instance slots, including removed instances
	// Set in SetupLoadedInstances and grown by AddInstance and SpawnInjectedInstanceBatch, DespawnEntities restores InstanceTransforms to this size
	// Injected records beyond this count are pending, clients can also have pending holes below it
	UPROPERTY(Transient)
	uint16 NumInstances = 0;

	// Entity slots for consumed instances, removed instances retain invalid handles at their original indices
	// @see AInstancedActorsManager::InitializeModifyAndSpawnEntities
	UPROPERTY(Transient)
	TArray<FMassEntityHandle> Entities;

	// The entity template to spawn Mass entities from
	// @see CreateEntityTemplate
	FMassEntityTemplateID EntityTemplateID;

	// Distance from where the object will be culled out - auto computed from bounding box radius or can be set per via the settings
	float MaxDrawDistance = FLT_MAX;

	// Distance from where the lowest LOD will be rendered - auto computed from bounding box and screen size data stored in the StaticMesh or can be set via the settings
	float LowLODDrawDistance = FLT_MAX;

	// True when entity slots exist, even if every handle has been invalidated by removal
	UE_API bool HasSpawnedEntities() const;

	bool CanHydrate() const;

	// Returns the total instance count, including both valid & invalid instances e.g: GetNumFreeInstances() + NumValidInstances
	// Excludes pending injected records
	// Useful for iterating by FInstancedActorsInstanceIndex or allocating same-sized instance data arrays
	UE_API int32 GetNumInstances() const;

	// Returns the current invalid instance count, if any (i.e: GetNumInstances() - NumValidInstances)
	UE_API int32 GetNumFreeInstances() const;

	// True for a matching handle with a valid entity or working transform
	// False for injected records whose first spawn is still pending
	UE_API bool IsValidInstance(const FInstancedActorsInstanceHandle& InstanceHandle) const;
	
	// Performs setup after all Instances have been loaded. Canonically called from PostLoad(), but may need to be called manually
	// if this UInstancedActorsData is created at cook/runtime
	UE_API void SetupLoadedInstances();

#if WITH_EDITOR
	// Caches the IA visualization description for editor preview purposes.
	UE_API void SetEditorPreviewVisualization(const FInstancedActorsVisualizationDesc& Info);
	// Clears and re-adds all preview ISMC instances from InstanceTransforms, applying each mesh's cached relative transform.
	UE_API void RepopulateEditorInstancePreviews();

	// Add's an instance of this actor type at Transform
	// @see AInstancedActorsManager::AddActorInstance
	UE_API FInstancedActorsInstanceHandle AddInstance(const FTransform& Transform, const bool bWorldSpace = false);

	// Set/update the transform for an instance.
	//
	UFUNCTION(BlueprintCallable, Category = InstancedActors)
	UE_API bool SetInstanceTransform(const FInstancedActorsInstanceHandle& InstanceHandle, const FTransform& Transform, const bool bWorldSpace);

	// Removes all instance data for InstanceHandle.
	//
	// This simply adds this instance to a FreeList which incurs extra cost to process at runtime before instance spawning.
	//
	// Note: By default UInstancedActorsSubsystem::RemoveActorInstance will destroy empty managers on
	// last instance removal, implicitly clearing this for subsequent instance adds which would create
	// a fresh manager.
	//
	// @see IA.CompactInstances console command
	UE_API bool RemoveInstance(const FInstancedActorsInstanceHandle& InstanceToRemove);

	// Iterates all ISMCs created in GetOrCreateActorInstanceData.
	// @param InFunction						The function to call for each ISMC.
	UE_API void ForEachEditorPreviewISMC(TFunctionRef<bool(UInstancedStaticMeshComponent& /*ISMComponent*/)> InFunction) const;
#endif

	// Removes instances without saving player destruction state, repeated removals are safely skipped
	// Invalidates working transforms before spawning or removes existing entities
	// For injected IADs, authority removes live replication entries and cancels pending records
	UE_API void RuntimeRemoveInstances(TConstArrayView<FInstancedActorsInstanceIndex> RuntimeRemoveInstances);

	// Removes all current instances, including pending injected records on the server, and preserves slot indices
	// Uses the same replication and persistence rules as RuntimeRemoveInstances
	// @see RuntimeRemoveInstances
	UE_API void RuntimeRemoveAllInstances();

	// Authority removes the entity and its Mass spawned actor
	// Cooked data records destruction deltas for replication and persistence
	// Injected data removes accepted live records without retaining destruction deltas
	// Clients remove the instance locally to predict replicated destruction
	UE_API void DestroyInstance(FInstancedActorsInstanceIndex InstanceToDestroy);

	// Authority: `Eject` an instance by unlinking it's Actor from Mass, setting the actor to persist itself and
	// then destroying the manager instance. This effectively transfers the actor to the persistence
	// system.
	// Non-authority: Perform the same unlinking and entity removal locally to release the Actor from Mass.
	UE_API virtual void EjectInstanceActor(FInstancedActorsInstanceIndex InstanceToEject, AActor& ActorToEject);

	// Called in UInstancedActorsComponent::OnRep_InstanceHandle on clients to set ReplicatedActor as the current
	// actor for Instance's mass entity. As we set bForceActorRepresentationWhileAvailable in UInstancedActorsVisualizationTrait
	// this then forces the entity to switch to Actor representation on clients.
	UE_API void SetReplicatedActor(FInstancedActorsInstanceIndex Instance, AActor& ReplicatedActor);

	// Called in UInstancedActorsComponent::EndPlay on clients to clear / unset the current
	// actor for Instance's mass entity.
	// As we set bForceActorRepresentationWhileAvailable in UInstancedActorsVisualizationTrait
	// this then allows the natural WantedRepresentationType (ISMC) to restore
	UE_API void ClearReplicatedActor(FInstancedActorsInstanceIndex Instance, AActor& ExpectedActor);

	// Returns the default visualization auto-created in BeginPlay from ActorClass and used
	// by default for all spawned entities in BeginPlay.
	const FInstancedActorsVisualizationInfo& GetDefaultVisualizationChecked() const { return GetVisualizationChecked(0); }

	// Get runtime visualization info by index for visualizations added with AddVisualization.
	// Asserts if VisualizationIndex doesn't correspond to a valid index, or the visualization at that index is
	// invalid (has been removed)
	// @param VisualizationIndex The index of the visualization previously returned by AddVisualization
	const FInstancedActorsVisualizationInfo& GetVisualizationChecked(uint8 VisualizationIndex) const
	{
		check(InstanceVisualizations.IsValidIndex(VisualizationIndex));
		check(InstanceVisualizationAllocationFlags.IsValidIndex(VisualizationIndex));
		const FInstancedActorsVisualizationInfo& VisualizationInfo = InstanceVisualizations[VisualizationIndex];
		check(InstanceVisualizationAllocationFlags[VisualizationIndex] == true);
		return VisualizationInfo;
	}

	// Get runtime visualization info by index for visualizations added with AddVisualization.
	// If VisualizationIndex doesn't correspond to a valid index, or the visualization at that index is
	// invalid (has been removed) nullptr is returned.
	// @param VisualizationIndex The index of the visualization previously returned by AddVisualization
	const FInstancedActorsVisualizationInfo* GetVisualization(uint8 VisualizationIndex) const
	{
		if (InstanceVisualizations.IsValidIndex(VisualizationIndex))
		{
			check(InstanceVisualizationAllocationFlags.IsValidIndex(VisualizationIndex));
			if (InstanceVisualizationAllocationFlags[VisualizationIndex] == true)
			{
				return &InstanceVisualizations[VisualizationIndex];
			}
		}

		return nullptr;
	}

	// Register additional / alternate VisualizationDesc for instances to switch to, creating ISMC's
	// for each VisualizationDesc.InstancedMeshes
	// @warning No more than 254 visualizations may be registered at any time to allow for uint8 indexing.
	// @return Index handle to refer to the registered visualization
	UE_API uint8 AddVisualization(FInstancedActorsVisualizationDesc& InOutVisualizationDesc);

	// Register additional / alternate VisualizationDesc for instances to switch to, creating ISMC's
	// for each VisualizationDesc.InstancedMeshes
	// @warning No more than 254 visualizations may be registered at any time to allow for uint8 indexing.
	// @return Index handle to refer to the registered visualization
	UE_API uint8 AddVisualizationAsync(const FInstancedActorsSoftVisualizationDesc& SoftVisualizationDesc);

	// Iterates all currently 'allocated' visualizations previously added with AddVisualization or AddVisualizationAsync
	// @param InFunction						The function to call for each allocated visualization.
	// @param bSkipAsyncLoadingVisualizations	If true, skips visualizations that are still async loading
	//											(FInstancedActorsVisualizationInfo::IsAsyncLoading() = true) which won't have been
	//											initialized yet i.e: won't yet have a valid Desc, ISMComponents or MassStaticMeshDescIndex
	//											yet.
	UE_API void ForEachVisualization(TFunctionRef<bool(uint8 /*VisualizationIndex*/, const FInstancedActorsVisualizationInfo&  /*Visualization*/)> InFunction
		, bool bSkipAsyncLoadingVisualizations = true) const;

	// Switches InstanceToSwitch to use the 'visualization' at NewVisualizationIndex, previoulsy added via
	// AddVisualzation. ISMC instances will be removed from the current /former visualization for these instances
	// and new instances will be added to the ISMC's of the new visualization.
	//
	// Note: This is performed via a mass deferred command to add a 'pending' FInstancedActorsMeshSwitchFragment
	// to the instances entity. UInstancedActorsVisualizationSwitcherProcessor will then process this switch
	// fragment to remove the current visualization's ISMC instances if any and setup NewVisualizationIndex
	// to be instanced instead.
	UE_API void SwitchInstanceVisualization(FInstancedActorsInstanceIndex InstanceToSwitch, uint8 NewVisualizationIndex);

	// Remove previously registered instance visualization, deleting all ISMC's
	UE_API void RemoveVisualization(uint8 VisualizationIndex);

	// Remove all previously registered instance visualization, deleting all ISMC's
	UE_API void RemoveAllVisualizations();

	// Called by UInstancedActorsRepresentationActorManagement when a managed actor is destroyed
	UE_API void OnInstancedActorDestroyed(AActor& DestroyedActor, const FMassEntityHandle EntityHandle);

	// Called by UInstancedActorsRepresentationActorManagement when a managed actor is moved
	// @return true if MovedActor was ejected
	UE_API bool OnInstancedActorMoved(AActor& MovedActor, const FMassEntityHandle EntityHandle);

	// Called when persistent data has been applied / restored
	UE_API void OnPersistentDataRestored();

	inline FInstancedActorsDeltaList& GetMutableInstanceDeltaList() { return InstanceDeltas; }

	inline const FInstancedActorsDeltaList& GetInstanceDeltaList() const { return InstanceDeltas; }

	// Called by FInstancedActorsDeltaList::PostReplicatedAdd and PostReplicatedChanged on InstanceDelta replication
	UE_API void OnRep_InstanceDeltas(TConstArrayView<int32> UpdatedInstanceDeltaIndices);

	// Called by FInstancedActorsDeltaList::PreReplicatedRemove on InstanceDelta removal replication (just before the actual array element removal)
	UE_API void OnRep_PreRemoveInstanceDeltas(TConstArrayView<int32> RemovedInstanceDeltaIndices);

	// Called on both server and client to apply instance delta changes to mass entities
	// On servers: Called by OnPersistentDataRestored after persistence record has deserialized the delta data
	// On clients: Called by OnRep_InstanceDeltas when new delta data has replicated from the server
	// @param InstanceDeltaIndices Indices into InsanceDeltas.GetInstanceDeltas() of the upated deltas to apply
	UE_API void ApplyInstanceDeltas();
	UE_API void ApplyInstanceDeltas(TConstArrayView<int32> InstanceDeltaIndices);

	// Called on clients by OnRep_PreRemoveInstanceDeltas to revert instance delta change to mass entities
	// @param InstanceDeltaIndices Indices into InsanceDeltas.GetInstanceDeltas() of the deltas to revert
	UE_API void RollbackInstanceDeltas(TConstArrayView<int32> InstanceDeltaIndices);

	// Returns a string useful for identifying this instance data object withing it's owning manager
	// @param bCompact if true, this IAD's pointer is used, otherwise the full manager object path is included
	UE_API FString GetDebugName(bool bCompact = false) const;

	UE_API virtual void UpdateCullDistance();

	// mz@todo IA: move this section back
	// Server-only. Used by LifecycleComponent & LifecycleProcessor to replicate & persist lifecycle changes
	// @todo Provide generic fragment persistence & replication
	UE_API void SetInstanceCurrentLifecyclePhase(FInstancedActorsInstanceIndex InstanceIndex, uint8 InCurrentLifecyclePhaseIndex);

	// mz@todo IA: move this section back
	// Server-only. Used by LifecycleComponent & LifecycleProcessor to remove replicated & persisted lifecycle
	// changes (triggering a rollback to default values on clients)
	// @todo Provide generic fragment persistence & replication
	UE_API void RemoveInstanceLifecyclePhaseDelta(FInstancedActorsInstanceIndex InstanceIndex);

	// mz@todo IA: move this section back
	// Server-only. Used by LifecycleComponent & LifecycleProcessor to remove the lifecycle time elapsed
	// delta record for InstanceIndex from InstanceDeltas (if any)
	// @todo Provide generic fragment persistence & replication
	UE_API void RemoveInstanceLifecyclePhaseTimeElapsedDelta(FInstancedActorsInstanceIndex InstanceIndex);

	int32 GetInstanceDataID() const { return (int32)ID; }

	const FBox& GetCachedLocalBounds() const { return CachedLocalBounds; }

	/** Returns an invalid box when there are no valid slots */
	UE_API FBox CalculateBoundsForTransforms(TConstArrayView<FTransform> Transforms) const;

	FMassEntityHandle GetEntityHandleForIndex(const FInstancedActorsInstanceIndex Index) const
	{
		return Entities.IsValidIndex(Index.GetIndex()) ? Entities[Index.GetIndex()] : FMassEntityHandle();
	}

	UE_API FMassEntityManager& GetMassEntityManagerChecked() const;

	/**
	 * Resolves collision indices on the game thread or a parallel game thread, returns INDEX_NONE on other threads
	 * Parallel callers must use a joined read phase with no instance or representation mutations
	 */
	UE_API int32 GetEntityIndexFromCollisionIndex(const UInstancedStaticMeshComponent& ISMComponent, const int32 CollisionIndex) const;

	const FGameplayTagContainer& GetCombinedTags() const { return CombinedTags; }

	/**
	 * Schedule queued removals on the game thread and mark their representations pending destruction
	 * Teardown retains their resources until the command and its removal observers finish
	 * @see UInstancedActorsRuntimeRemovalProcessor, RuntimeRemoveInstances
	 */
	void DeferEntitiesPendingDestruction(FMassExecutionContext& Context);
	
protected:
	FMassEntityHandle GetEntityHandleForIndex(const int32 Index) const
	{
		return Entities.IsValidIndex(Index) ? Entities[Index] : FMassEntityHandle();
	}

	// Initialize delta ownership before replicated properties are applied
	UE_API virtual void OnCreatedFromReplication() override;
	UE_API virtual void OnDestroyedFromReplication() override;

	//~ Begin UObject Overrides
	UE_API virtual void PostDuplicate(EDuplicateMode::Type DuplicateMode) override;
	UE_API virtual void PostLoad() override;
	UE_API virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	UE_API virtual void RegisterReplicationFragments(UE::Net::FFragmentRegistrationContext& Context, UE::Net::EFragmentRegistrationFlags RegistrationFlags) override;
	virtual bool IsNameStableForNetworking() const override { return !bInjectedInstanceData; }
	virtual bool IsSupportedForNetworking() const override { return bInjectedInstanceData || Super::IsSupportedForNetworking(); }
	//~ End UObject Overrides

	// Called on BeginPlay to create default entity template
	UE_API void CreateEntityTemplate(const AActor& ExemplarActor);
	// Customize the template without tearing down this source or its manager during construction
	UE_API virtual void ModifyEntityTemplate(FMassEntityTemplateData& ModifiedTemplate, const AActor& ExemplarActor);

	// Release the owned base and finalized templates, dependent entities must already be destroyed
	// Does nothing after template ownership has been cleared or transferred to deferred cleanup
	UE_API void ReleaseEntityTemplate();

	// Helper function used in ApplyInstanceDeltas to apply a single delta
	// @see ApplyInstanceDeltas
	UE_API virtual void ApplyInstanceDelta(FMassEntityManager& EntityManager, const FInstancedActorsDelta& InstanceDelta, TArray<FInstancedActorsInstanceIndex>& OutEntitiesToRemove);

	// Helper function used in RollbackInstanceDeltas to rollback a single delta
	// @see RollbackInstanceDeltas
	UE_API virtual void RollbackInstanceDelta(FMassEntityManager& EntityManager, const FInstancedActorsDelta& InstanceDelta);

	// Unlink InstanceToUnlink's Actor (if any) from Mass by clearing the entities reference to it
	// and disconnecting from any subscribed actor signals, essentially 'forgetting' about the actor.
	//
	// Called by EjectInstanceActor to transfer the actor's management to persistence system and OnInstancedActorDestroyed
	// to allow the Actor to complete death process in the background after we've destroyed the Mass entity (which
	// would have otherwise force-destroyed the associated actor)
	//
	// @return The unlinked actor (if one was currently linked, nullptr otherwise)
	UE_API AActor* UnlinkActor(FInstancedActorsInstanceIndex InstanceToUnlink);

	// True if SetupLoadedInstances has ever been called
	bool bHasSetupLoadedInstances : 1 = false;
	
	// True if Initialize has ever been called
	bool bHasEverInitialized : 1 = false;
	enum class ELifecycleState : uint8
	{
		Uninitialized,
		Initialized,
		// Spawning has started, even if no entities were created
		SpawnStarted
	};
	ELifecycleState LifecycleState = ELifecycleState::Uninitialized;

	// Terminal receive state, unlike local despawn during subsystem migration
	bool bDetachedFromReplication : 1 = false;

	// True during RuntimeRemoveInstances to prevent recursion via OnInstancedActorDestroyed
	bool bRemovingInstances : 1 = false;

	// Sets of ISMCs which instances can swap between to change 'visualization' e.g: 'with berries', 'without berries'
	//
	// InstanceVisualizations[0] is the default visualization, auto-created in BeginPlay from ActorClass and used
	// by default for all spawned entities in BeginPlay.
	//
	// Additional visualizations can be registered at runtime with AddVisualization, for instances to switch to (@todo)
	// @see AddVisualization, AddVisualizationAsync
	UPROPERTY(Transient, VisibleAnywhere, Category=InstancedActors)
	TArray<FInstancedActorsVisualizationInfo> InstanceVisualizations;

	// Allocation bit flags for InstanceVisualizations to allow for TSpareArray-like removal of visualization without affecting remaining
	// visualization indices. Size-matched to InstanceVisualizations with a bit per visualization defining whether or not that visualization
	// entry is actually allocated.
	// Note: TSparseArray can't be used directly here as it's not a UPROPERTY type.
	TBitArray<> InstanceVisualizationAllocationFlags;

	// Adds or reuses a previously removed entry in InstanceVisualizations
	// @return The 'visualization index` of the new or reused entry in InstanceVisualizations
	// @see AddVisualization, AddVisualizationAsync
	UE_API uint8 AllocateVisualization();

	// Creates ISMCs for VisualizationDesc.InstancedMeshes, registers them with Mass and sets
	// FInstancedActorsVisualizationInfo::MassStaticMeshDescIndex with the newly registed ISMC decription index
	// @see AddVisualization, AddVisualizationAsync
	UE_API void InitializeVisualization(uint8 AllocatedVisualizationIndex, const FInstancedActorsVisualizationDesc& VisualizationDesc);

#if WITH_EDITORONLY_DATA
	// ISMCs created in GetOrCreateActorInstanceData to match default visualizations ISMComponents for editor only preview of instances
	UPROPERTY()
	TArray<TObjectPtr<UInstancedStaticMeshComponent>> EditorPreviewISMComponents;

	UPROPERTY()
	FInstancedActorsVisualizationDesc EditorPreviewVisualization;
#endif

	UPROPERTY()
	FBox CachedLocalBounds = FBox(ForceInit);

private:
	// Requires validated owned input and manager ownership checked after flushing dormancy
	// Stores initial local transforms without requesting spawning
	// Returns the first index, or an invalid index if the entire batch cannot fit
	FInstancedActorsInstanceIndex AppendInjectedLocalTransforms(TArray<FTransform>&& LocalTransforms);

	// The manager checks Mass mutation safety and blocks source appends during spawning
	void SpawnInjectedInstanceBatch(UMassSpawnerSubsystem& Spawner, int32 NumInstanceSlots, TConstArrayView<int32> InstanceIndices);
	void SpawnEntityRange(UMassSpawnerSubsystem& Spawner, const FInstancedActorsMassSpawnData& SpawnData);
	void RequestImmediateInstanceDataTick();
	void ImportReplicatedInjectedTransforms();
	bool AreAllReplicatedInjectedTransformsImported() const;
	void ApplyReplicatedStateAfterBatchSpawn(TConstArrayView<int32> InstanceIndices);
	void ApplyCachedReplicatedActors();

	UFUNCTION()
	void OnRep_ReplicatedInjectedTransforms();

	// Set by CreateInjectedInstanceData on authority and OnCreatedFromReplication on clients
	UPROPERTY(Transient)
	bool bInjectedInstanceData = false;

	UPROPERTY(Transient)
	TArray<FTransform> InjectedLocalTransforms;

	// Client receive history distinguishes newly live records from local predicted destruction
	TArray<uint32> ImportedInjectedLiveMasks;

	// Retained until spawning can execute, including records arriving below NumInstances
	TBitArray<> PendingReplicatedInjectedSpawns;

	// RepNotify sets this even before the source arrives, reconciliation clears it before callbacks
	bool bReplicatedInjectedTransformsNeedImport = true;

	// Warn once per received snapshot while retaining work for a corrected update
	bool bLoggedInvalidReplicatedInjectedTransforms = false;

	// Current live membership, decoded only in the manager's deferred work path
	UPROPERTY(Transient, ReplicatedUsing=OnRep_ReplicatedInjectedTransforms)
	FInstancedActorsInjectedTransformList ReplicatedInjectedTransforms;

	// Preserve the requested source class even when settings replace ActorClass
	UPROPERTY(Transient, ReplicatedUsing=OnRep_InjectedSource)
	FInstancedActorsInjectedSource InjectedSource;

	UFUNCTION()
	void OnRep_InjectedSource();

	void LogDeferredInstanceDeltas();

	/** Recompute bounds from InstanceTransforms without updating the manager's spatial index */
	void RecalculateBounds() { Bounds = CalculateBoundsForTransforms(InstanceTransforms); }

	// Callers clear instance slots and update counts before destruction callbacks
	void DestroyInstanceEntities(FMassEntityManager& EntityManager, TArray<FMassEntityHandle>&& EntitiesToDestroy);
	void PopAllEntitiesPendingDestruction(TArray<FMassEntityHandle>& InOutEntities);

	mutable FCriticalSection PendingDestructionCS;

	// Guards the per-visualization CollisionIndexToEntityIndexMap caches, which are rebuilt on demand and can be
	// touched concurrently when FActorInstanceHandles are resolved from physics-query worker threads
	mutable FCriticalSection CollisionIndexCacheCS;

	// Removals awaiting the runtime removal processor or teardown
	// @see DestroyInstanceEntities, DeferEntitiesPendingDestruction
	TArray<FMassEntityHandle> EntitiesPendingDestruction;

	// Shared with commands from this life and detached when teardown takes its resources
	TSharedPtr<UE::InstancedActors::FDeferredDespawnResources> DeferredDespawnResources;

	// Represents the shared fragment registered with MassEntityManager, that points back to this UInstancedActorsData instance
	TStructView<FInstancedActorsDataSharedFragment> SharedInstancedActorDataStruct;

	// Instance state changes replicated to clients, including destruction of pending injected records
	// The plugin's persistence path saves and restores deltas only for cooked data
	// @see Serialize
	UPROPERTY(Replicated, SaveGame, Transient)
	FInstancedActorsDeltaList InstanceDeltas;

	UPROPERTY(Transient)
	FMassEntityConfig EntityConfig;

	// Result of combining AdditionalTags with class-based FInstancedActorsSettings::GameplayTags
	UPROPERTY(Transient)
	FGameplayTagContainer CombinedTags;

	bool bCanHydrate = true;

	TSharedPtr<UE::InstancedActors::FExemplarActorData> ExemplarActorData;

	struct FSetReplicatedActorRequests
	{
		FSetReplicatedActorRequests(FInstancedActorsInstanceIndex InInstanceIndex, TWeakObjectPtr<AActor> InActor)
			: InstanceIndex(InInstanceIndex), Actor(InActor)
		{	
		}

		FInstancedActorsInstanceIndex InstanceIndex;
		TWeakObjectPtr<AActor> Actor;
	};
	TArray<FSetReplicatedActorRequests> CachedSetReplicatedActorRequests;

	// Keeps only the latest actor per instance while it waits for its entity
	void CacheSetReplicatedActorRequest(FInstancedActorsInstanceIndex Instance, AActor& ReplicatedActor);
};

//-----------------------------------------------------------------------------
// INLINES
//-----------------------------------------------------------------------------
inline bool UInstancedActorsData::CanHydrate() const
{
	return bCanHydrate;
}

#undef UE_API
