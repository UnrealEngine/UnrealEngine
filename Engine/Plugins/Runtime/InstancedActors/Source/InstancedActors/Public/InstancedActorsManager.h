// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/ArrayView.h"
#include "InstancedActorsTypes.h"
#include "InstancedActorsIndex.h"
#include "Mass/EntityQuery.h"
#include "ActorPartition/PartitionActor.h"
#include "Containers/BitArray.h"
#include "Containers/Map.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "UObject/StrongObjectPtr.h"

#include "Engine/ActorInstanceManagerInterface.h"
#include "Elements/SMInstance/SMInstanceManager.h"

#include "InstancedActorsManager.generated.h"

#define UE_API INSTANCEDACTORS_API


class UInstancedActorsModifierVolumeComponent;
class UInstancedActorsSubsystem;
struct FInstancedActorsSettings;
struct FMassEntityManager;
class UInstancedActorsData;
class UMassSpawnerSubsystem;
class UInstancedStaticMeshComponent;

namespace UE::InstancedActors
{
	enum class EInsideBoundsTestResult
	{
		NotInside,
		OverlapLocation,
		OverlapBounds
	};
	
	enum class EBoundsTestType
	{
		Intersect,
		Enclosed,
		
		Default = Intersect
	};

	namespace CVars
	{
		extern INSTANCEDACTORS_API bool bEnablePersistence;
		extern INSTANCEDACTORS_API bool bEnableExperimentalInstanceInjection;
	}

	template <typename TBoundsType>
	bool PassesBoundsTest(const TBoundsType& QueryBounds, EBoundsTestType BoundsTestType, const FInstancedActorsInstanceHandle& InstanceHandle, const FTransform& InstanceTransform);

} // UE::InstancedActors

DECLARE_STATS_GROUP(TEXT("InstanceActor Rendering"), STATGROUP_InstancedActorsRendering, STATCAT_Advanced);

// @todo consider renaming to AStaticInstancedActorsManager. Will require renaming of the instance data type as well along
//	with providing base classes to be used in generic code. 

/**
 * Regional manager of 'instanced actors'.
 *
 * Uses Mass to provide lightweight and efficient instancing of items in the distance, with server-authoritative actor
 * spawning around players
 *
 * UInstancedActorsSubsystem::InstanceActor creates and populates managers offline so clients and servers load the same
 * instance data and refer to instances by stable indices
 *
 * Injected instances are added at game time rather than loaded from level data
 * Each source class and tags combination uses a separate injected IAD, appended after the loaded IADs
 * The server adds these instances and replicates their source, initial transforms and state changes to clients
 * Automatic routing selects partitioned managers by their saved grid identity and cell bounds
 * Callers can explicitly target other managers with saved ownership bounds
 * Managers must complete loaded data setup and BeginPlay before accepting injection, entity spawning may happen later
 * Injected records survive level hiding while the same manager remains in memory
 * They are not saved by the plugin's persistence path
 * @see UInstancedActorsSubsystem::InjectActorInstance
 */
UCLASS(MinimalAPI, Config = Mass)
class AInstancedActorsManager : public APartitionActor, public ISMInstanceManager, public IActorInstanceManagerInterface
{
	GENERATED_BODY()

public:
	UE_API AInstancedActorsManager();

	/** 
	 * Notification from AddManager after successful registration
	 * Adds overlapping modifiers and either calls InitializeModifyAndSpawnEntities to spawn
	 * entities immediately, or schedules deferred call by InInstancedActorSubsystem if IA.DeferSpawnEntities is enabled.
	 * Called either in BeginPlay if InInstancedActorSubsystem was already initialized or latently once it is, in
	 * UInstancedActorsSubsystem::Initialize
	 */
	UE_API void OnAddedToSubsystem(UInstancedActorsSubsystem& InInstancedActorSubsystem, FInstancedActorsManagerHandle InManagerHandle);

	/** Detach before the subsystem releases its resources and retain any registration request */
	UE_API void OnSubsystemDeinitializing(UInstancedActorsSubsystem& Subsystem);

	/**
	 * Request registration after source data is ready. Game thread only, may synchronously initialize entities
	 * Pre-BeginPlay requests are retained until startup completes. Post-EndPlay requests are ignored
	 * Repeated requests retain the current subsystem; they do not initiate migration
	 * @see ShouldAutomaticallyRegister
	 */
	UE_API void RequestRegistration();

	/**
	 * Fulfill an existing request after startup. Without a target, retain the current subsystem or use the configured one
	 * An explicit different target migrates the manager, despawning entities and rebuilding modifiers and instance state
	 * A target in another world is refused with a Warning
	 * Migration must be requested outside initialization and teardown callbacks. Game thread only
	 * @see RequestRegistration
	 */
	UE_API void TryRegisterWithSubsystem(UInstancedActorsSubsystem* TargetSubsystem = nullptr);

	/**
	 * True once registration is requested, remains true until EndPlay, including after initialization
	 * @see RequestRegistration
	 */
	UE_API bool HasRegistrationRequest() const;

	/** Registration eligibility for AddManager, does not create a registration request */
	UE_API bool CanRegisterWithSubsystem(const UInstancedActorsSubsystem& TargetSubsystem) const;

	/**
	 * Insert received injected sources, import their records and spawn pending instances
	 * Also processes authority spawn requests through their requested record counts
	 * Game thread only, execution requires startup and the registered subsystem
	 * Unavailable work stays pending, callbacks may add requests or stop the manager
	 */
	UE_API void ExecutePendingInjectedInstanceWork(UInstancedActorsSubsystem& Subsystem);

	/** True while received sources or authority spawn requests still need processing */
	bool HasPendingInjectedInstanceWork() const { return !PendingInjectedInstanceSpawns.IsEmpty() || !PendingReplicatedInjectedInstanceDataBySlot.IsEmpty(); }

	/**
	 * Queue a received injected IAD for insertion at its server slot, record import and entity spawning
	 * Game thread and client only, rejects detached sources, foreign data and slots owned or requested by another IAD
	 * Source IDs and slots must match authority assignments, repeated notifications coalesce
	 * True means accepted pending work, not completed spawning, false means rejected
	 * Processing waits for eligible subsystem ticks after manager registration
	 * @see ExecutePendingInjectedInstanceWork
	 */
	UE_API bool RequestMaterializeReplicatedInjectedInstanceData(UInstancedActorsData& InstanceData);

	/** Cancel only the matching source's pending receive request, leaving its slot and resources intact */
	UE_API void CancelMaterializeReplicatedInjectedInstanceData(UInstancedActorsData& InstanceData);

	/** Unregister a received injected source owned by this manager
	 * Game thread only, removes its matching pending request, slot and component routing without renumbering slots
	 * Recomputes InstanceBounds from the remaining sources and updates this manager's spatial index entry
	 * Does not make the source terminal or destroy its resources, the caller owns lifecycle teardown
	 */
	UE_API void UnregisterReplicatedInjectedInstanceData(UInstancedActorsData& InstanceData);

	/** Lifecycle eligibility for initialization, Mass mutation safety is checked separately */
	UE_API bool CanInitializeInstances() const;

	/** Refresh bounds before spatial insertion; leave registered bounds unchanged during migration */
	UE_API void RefreshInstanceBoundsForRegistration();

	FInstancedActorsManagerHandle GetManagerHandle() const;

	/** 
	 * Performs setup after all Instances have been loaded. Canonically called from PostLoad(), but may need to be called manually
	 * if this AInstancedActorsManager is created at cook/runtime
	 */
	UE_API void SetupLoadedInstances();

	/** 
	 * Initializes all PerActorClassInstanceData, applies pre-spawn modifiers, spawns entities then applies post-spawn modifiers.
	 * Queues initialization if Mass cannot mutate synchronously, consumes the queued request only when initialization starts
	 * Invalid entry is diagnosed, not retried. Game thread only
	 * 
	 * Called either directly in OnAddedToSubsystem or deferred and time-sliced in UInstancedActorsSubsystem::Tick if
	 * IA.DeferSpawnEntities is enabled.
	 */
	UE_API void InitializeModifyAndSpawnEntities();

	/** @return true if InstanceTransforms have been consumed to spawn Mass entities in InitializeModifyAndSpawnEntities */
	bool HasSpawnedEntities() const;

	/**
	 * Experimental authority instance injection, disabled unless IA.EnableExperimentalInstanceInjection is enabled
	 * Requires game thread, authority, a game world, BeginPlay and completed loaded data setup
	 * World transforms use the current manager transform, which must have invertible scale
	 * Requires finite transforms, normalized rotations and a nonzero scale vector
	 * Injected instances ignore density scaling overrides
	 * Requires saved manager cell bounds and rejects instance origins outside them
	 * Nonpartitioned managers use their source world's bounds and the caller chooses their streaming lifetime
	 * Rejects calls during manager initialization or data iteration, including ForEachInstance callbacks
	 * Returns a handle after storing the initial transform and queuing spawning
	 * The handle passes IsValid immediately, but UInstancedActorsData::IsValidInstance is false while its first spawn is pending
	 * Records are retained for replication, not saved by the plugin's persistence path
	 * Each manager accepts at most 65535 records per class and tags combination
	 * Pending and destroyed records count toward this limit, further additions return an invalid handle
	 * Replicates the starting transform only, later movement is not replicated by this API
	 * Clients receive quantized local position and rotation with exact scale
	 * Manager scale magnifies position error in world space
	 * An invalid handle means no record was stored for this call, successful nested calls are kept
	 * Accepted requests survive subsystem migration and level hiding while the same manager remains in memory
	 * Injection does not request registration
	 * Queues earlier pending records for the same source too, disabling the CVar does not cancel accepted work
	 * Construction may reenter, initialization and spawning wait for subsystem ticks after registration
	 * @see UInstancedActorsSubsystem::InjectActorInstance, GetOrCreateInjectedInstanceData, RequestSpawnPendingInjectedInstances
	 */
	UE_API FInstancedActorsInstanceHandle InjectActorInstance(TSubclassOf<AActor> SourceActorClass, FTransform InstanceTransform, bool bWorldSpace = true, const FInstancedActorsTagSet& AdditionalInstanceTags = FInstancedActorsTagSet());

	/**
	 * Inject a batch with the same authority, lifecycle and ownership rules as InjectActorInstance
	 * Validates the entire batch before storing records and queues spawning once
	 * Returns one handle per input in order, all invalid if the batch is rejected
	 * Invalid transforms, cell rejection or insufficient capacity reject the entire batch
	 * Empty input returns no handles, successful nested calls are kept
	 * @see InjectActorInstance, UInstancedActorsSubsystem::InjectActorInstances
	 */
	UE_API TArray<FInstancedActorsInstanceHandle> InjectActorInstances(TSubclassOf<AActor> SourceActorClass, TConstArrayView<FTransform> InstanceTransforms, bool bWorldSpace = true, const FInstancedActorsTagSet& AdditionalInstanceTags = FInstancedActorsTagSet());

	/** Saved partition grid identity, invalid for managers created without a partition grid */
	FGuid GetManagerGridGuid() const { return ManagerGridGuid; }

	/** Saved runtime grid name for injection routing, NAME_None selects the default World Partition grid */
	FName GetManagerRuntimeGrid() const { return ManagerRuntimeGrid; }

	/** True when ManagerRuntimeGrid was saved alongside ManagerCellBounds */
	bool HasSavedManagerRuntimeGrid() const { return bHasSavedManagerRuntimeGrid; }

	/** Conservative world bounds of the ownership cell, invalid if unavailable
	 * Transform and ownership metadata must stay fixed while registered
	 */
	UE_API FBox GetManagerCellBoundsInWorldSpace() const;

	/** Tests a manager local position against the saved ownership cell */
	UE_API bool IsInsideManagerCell(const FVector& ManagerLocalPosition) const;

#if WITH_EDITOR
	/** Adds an instance of ActorClass at InstanceTransform location to instance data */
	UE_API FInstancedActorsInstanceHandle AddActorInstance(TSubclassOf<AActor> ActorClass, FTransform InstanceTransform, bool bWorldSpace = true, const FInstancedActorsTagSet& AdditionalInstanceTags = FInstancedActorsTagSet());

	/**
	 * Removes all instance data for InstanceHandle.
	 *
	 * This simply adds this instance to a FreeList which incurs extra cost to process at runtime before instance spawning.
	 *
	 * Note: By default UInstancedActorsSubsystem::RemoveActorInstance will destroy empty managers on
	 * last instance removal, implicitly clearing this for subsequent instance adds which would create
	 * a fresh manager.
	 *
	 * @see IA.CompactInstances console command
	 */
	UE_API bool RemoveActorInstance(const FInstancedActorsInstanceHandle& InstanceToRemove);
#endif

	/** Searches PerActorClassInstanceData, returning the IAD with matching UInstancedActorsData::ID, if any(nullptr otherwise) */
	UE_API UInstancedActorsData* FindInstanceDataByID(uint16 InstanceDataID) const;

	/** Borrowed slot view, absent received sources leave null entries
	 * Num includes empty slots, received sources retain their server indices
	 * Do not insert sources while iterating it
	 * @see ForEachInstanceData
	 */
	TConstArrayView<TObjectPtr<UInstancedActorsData>> GetAllInstanceData() const;

	/** Visits non null IADs in slot order on the game thread, including sources not yet initialized
	 * Callbacks must not add, remove or reorder source slots
	 * @return false if Operation stops iteration, true if every non-null IAD was visited
	 * @see GetAllInstanceData
	 */
	UE_API bool ForEachInstanceData(TFunctionRef<bool(UInstancedActorsData&)> Operation) const;

	/**
	 * Removes all current instances without saving player destruction state
	 * On authority, also marks pending injected records destroyed and replicates their removal
	 * Repeated removals are safely skipped
	 * @see UInstancedActorsData::RuntimeRemoveAllInstances
	 */
	UE_API void RuntimeRemoveAllInstances();

	/** @return the current valid instance count (i.e: NumInstances - FreeList.Num()) sum for all instance datas */
	UE_API int32 GetNumValidInstances() const;

	UE_API bool HasAnyValidInstances() const;

	/**
	 * @return true if InstanceHandle refers to this manager and we have current information for an
	 *	instance at InstanceHandle.InstanceIndex in InstanceHandle.InstancedActorData  
	 */
	UE_API bool IsValidInstance(const FInstancedActorsInstanceHandle& InstanceHandle) const;

	/** @return world space cumulative instance bounds. Only valid after BeginPlay. */
	FBox GetInstanceBounds() const;

	/**
	 * Iteration callback for ForEachInstance
	 * @param InstanceHandle	Handle to the current instance in the iteration
	 * @param InstanceTransform If entities have been spawned, this will be taken from the Mass transform fragment, else from UInstancedActorsData::InstanceTransforms
	 * @param InterationContext Provides useful functionality while iterating instances like safe instance deletion
	 * @return Return true to continue iteration to subsequent instances, false to break iteration.
	 */
	using FInstanceOperationFunc = TFunctionRef<bool(const FInstancedActorsInstanceHandle& InstanceHandle, const FTransform& InstanceTransform, FInstancedActorsIterationContext& IterationContext)>;

	/**
	 * Predicate taking a UInstancedActorsData and returns true if IAD matches search criteria, false otherwise.
	 */
	using FInstancedActorDataPredicateFunc = TFunctionRef<bool(const UInstancedActorsData& InstancedActorData)>;

	/**
	 * Call InOperation for each valid instance in this manager. Prior to entity spawning in BeginPlay, this iterates valid UInstancedActorsData::InstanceTransforms.
	 * Once entities have been spawned, UInstancedActorsData::Entities are iterated.
	 * Game thread only, including read-only callbacks
	 * @param Operation Function to call for each instance found within QueryBounds
	 * @return false if InOperation ever returned false to break iteration, true otherwise.
	 */
	UE_API bool ForEachInstance(FInstanceOperationFunc Operation) const;
	UE_API bool ForEachInstance(FInstanceOperationFunc Operation, FInstancedActorsIterationContext& IterationContext, TOptional<FInstancedActorDataPredicateFunc> InstancedActorDataPredicate = TOptional<FInstancedActorDataPredicateFunc>()) const;

	/**
	 * Call InOperation for each valid instance in this manager whose location falls within QueryBounds. Prior to entity spawning in BeginPlay, this iterates valid
	 * UInstancedActorsData::InstanceTransforms. Once entities have been spawned, UInstancedActorsData::Entities are iterated.
	 * Game thread only, including read-only callbacks
	 * @param QueryBounds A world space FBox or FSphere to test instance locations against using QueryBounds.IsInside(InstanceLocation)
	 * @param InOperation Function to call for each instance found within QueryBounds
	 * @return false if InOperation ever returned false to break iteration, true otherwise.
	 */
	template <typename TBoundsType>
	bool ForEachInstance(const TBoundsType& QueryBounds, FInstanceOperationFunc InOperation) const;
	template <typename TBoundsType>
	bool ForEachInstance(const TBoundsType& QueryBounds, FInstanceOperationFunc InOperation, FInstancedActorsIterationContext& IterationContext
		, TOptional<FInstancedActorDataPredicateFunc> InstancedActorDataPredicate = TOptional<FInstancedActorDataPredicateFunc>()) const;

	/**
	 * Checks whether there are any instanced actors within this manager, representing ActorClass or its subclasses inside QueryBounds.
	 * Game thread only
	 * The check doesn't differentiate between hydrated and dehydrated actors (i.e. whether there's an actor instance
	 * associated with the instance or not).
	 * @param bTestActorsIfSpawned if true then when an instance is found to overlap given bounds, and it has an actor 
	 *	spawned associated with it, then the actor itself will be tested against the bounds for more precise test.
	 */
	UE_API bool HasInstancesOfClass(const FBox& QueryBounds, TSubclassOf<AActor> ActorClass, const bool bTestActorsIfSpawned = false
		, const EInstancedActorsBulkLODMask AllowedLODs = EInstancedActorsBulkLODMask::All) const;

	/** 
	 * Determines whether the actor instance given by InstanceHandle overlaps QueryBounds. The test involves calculating 
	 * bounding box of the actor representation of the given instance (i.e. it's not only the transform that's being tested).
	 */
	template <typename TBoundsType>
	static UE::InstancedActors::EInsideBoundsTestResult IsInstanceInsideBounds(const TBoundsType & QueryBounds
		, const FInstancedActorsInstanceHandle& InstanceHandle, const FTransform & InstanceTransform);

	/** Outputs instance metrics to Ar */
	UE_API void AuditInstances(FOutputDevice& Ar, bool bDebugDraw = false, float DebugDrawDuration = 10.0f) const;

	/** Removes empty instance slots in the editor outside play sessions, reordering indices and invalidating existing handles
	 * @see IA.CompactInstances
	 */
	UE_API void CompactInstances(FOutputDevice& Ar);

	UE_API void AddModifierVolume(UInstancedActorsModifierVolumeComponent& ModifierVolume);
	UE_API void RemoveModifierVolume(UInstancedActorsModifierVolumeComponent& ModifierVolume);
	UE_API void RemoveAllModifierVolumes();
	/** True while ModifierVolume is registered with this manager. */
	UE_API bool HasModifierVolume(const UInstancedActorsModifierVolumeComponent& ModifierVolume) const;

	/** Request the persistent data system to re-save this managers persistent data */
	UE_API void RequestPersistentDataSave();

	/** Helper function to deduce appropriate instanced static mesh bounds for ActorClass */
	static UE_API FBox CalculateBounds(TSubclassOf<AActor> ActorClass);

	/** @return the Mass entity manager used to spawn entities. Valid only after BeginPlay */
	TSharedPtr<FMassEntityManager> GetMassEntityManager() const;
	FMassEntityManager& GetMassEntityManagerChecked() const;

	/** @return the Instanced Actor Subsystem this Manager is registered with. Valid only after BeginPlay */
	UInstancedActorsSubsystem* GetInstancedActorSubsystem() const;
	UInstancedActorsSubsystem& GetInstancedActorSubsystemChecked() const;

	//~ Begin APartitionActor Overrides
#if WITH_EDITOR
	UE_API virtual uint32 GetDefaultGridSize(UWorld* InWorld) const override;
	UE_API virtual FGuid GetGridGuid() const override;
	UE_API void SetGridGuid(const FGuid& InGuid);
#endif
	//~ End APartitionActor Overrides

	static UE_API void UpdateInstanceStats(int32 InstanceCount, EInstancedActorsBulkLOD LODMode, bool Increment);

	/**
	 * Register component routing for instance data stored in this manager
	 * Routes by manager array slot, not persistent IAD ID
	 */
	UE_API void RegisterInstanceDatasComponents(const UInstancedActorsData& InstanceData, TConstArrayView<TObjectPtr<UInstancedStaticMeshComponent>> Components);

	/**
	 * Remove Component from instance handle routing
	 * An already absent route is allowed since replication detach can unregister it before resource cleanup
	 */
	UE_API void UnregisterInstanceDatasComponent(UInstancedStaticMeshComponent& Component);

	UE_API virtual void CreateISMComponents(const FInstancedActorsVisualizationDesc& VisualizationDesc, FConstSharedStruct SharedSettings
		, TArray<TObjectPtr<UInstancedStaticMeshComponent>>& OutComponents, const bool bEditorPreviewISMCs = false);

	//~ Begin UObject Overrides
	UE_API virtual void Serialize(FStructuredArchive::FRecord Record) override;
	//~ End UObject Overrides

protected:
	/**
	 * Queue initialization and spawning through this source's current record count
	 * Game thread and authority only, rejects foreign or cooked data and stopped managers
	 * True means the request was accepted, no initialization or spawning occurs during this call
	 * Succeeds without queuing work when no records remain to spawn
	 * Repeated requests merge, later appends need a new request
	 * Subsystem ticks retry registered managers, this call does not request registration
	 * Requests survive migration and same object restart, execution stops at EndPlay
	 * Requests that cannot execute stay pending until execution is allowed
	 * @see TryInitializeInjectedInstanceData, TrySpawnPendingInjectedInstances
	 */
	UE_API bool RequestSpawnPendingInjectedInstances(UInstancedActorsData& InstanceData);

	/**
	 * Consume the next NumInstanceSlots pending records in this manager's injected data
	 * Requires authority, a ready template and a started manager outside Mass processing and observer locks
	 * Returns false without spawning for unavailable execution or invalid counts
	 * Does not initialize or schedule retries, never respawns consumed slots, including removed ones
	 * True means the batch was consumed, callbacks may already have removed entities or stopped the manager
	 * Grows population bounds and reindexes locally before creation callbacks
	 * Bounds stay conservative after removal, entity movement is not tracked
	 * Does not rerun whole population hooks or modifiers, bounds updates only affect local spatial queries
	 * Notifies UInstancedActorsData::OnInjectedInstanceBatchSpawned once the batch has spawned
	 * Must run outside manager data iteration
	 * @see TryInitializeInjectedInstanceData
	 */
	UE_API bool TrySpawnPendingInjectedInstances(UInstancedActorsData& InstanceData, int32 NumInstanceSlots);

	/**
	 * Initialize settings, visualization and the entity template for this manager's stored injected data
	 * Game thread and authority only, after initial population setup
	 * Returns true for a ready template, repeated calls reuse it
	 * Returns false if unavailable or OnInitialize stops the manager
	 * No records consumed or retries queued, caller must retry when allowed
	 * No spawning or bounds updates, must run outside manager data iteration
	 * @see UInstancedActorsData::Initialize
	 */
	UE_API bool TryInitializeInjectedInstanceData(UInstancedActorsData& InstanceData);

	/**
	 * Find injected data by requested class and tags, or create and add it to this manager, never reuse cooked data
	 * Requires game thread, authority, BeginPlay and loaded source data
	 * Returns a manager owned IAD, or null for invalid input, unavailable manager or exhausted IDs/slots
	 * No calls during manager initialization or data array iteration
	 * Adding new data assigns its ID and array slot and registers it for replication
	 * Failed or discarded construction consumes no ID or slot
	 * Does not initialize settings or the Mass template
	 * @see CreateInjectedInstanceData
	 */
	UE_API UInstancedActorsData* GetOrCreateInjectedInstanceData(TSubclassOf<AActor> SourceActorClass, const FInstancedActorsTagSet& AdditionalInstanceTags);

	/**
	 * Create an injected IAD of the configured subclass without adding it to the manager array
	 * Requires game thread, authority, BeginPlay and loaded source data
	 * Returns null for invalid input or unavailable authority, including teardown during construction
	 * The returned strong pointer keeps the IAD alive, the manager Outer alone does not prevent GC
	 * Sets the requested class, tags and delta owner, but does not initialize settings or entities
	 * Does not assign an ID or register the IAD for replication
	 * @see GetOrCreateInjectedInstanceData
	 */
	UE_API TStrongObjectPtr<UInstancedActorsData> CreateInjectedInstanceData(TSubclassOf<AActor> SourceActorClass, const FInstancedActorsTagSet& AdditionalInstanceTags);

	/**
	 * Consulted inside base BeginPlay; use state established before calling that base implementation
	 * Constructor, PostLoad, PreFinishSpawning, or derived BeginPlay before Super are valid setup points
	 * Returning false leaves registration to an explicit RequestRegistration call
	 * @see RequestRegistration
	 */
	virtual bool ShouldAutomaticallyRegister() const { return true; }

	// mz@todo a temp glue to be removed once InstancedActors get moved out of original project for good. It's virtual and I don't like it.
	virtual void RequestActorSave(AActor* Actor) {}

	virtual void OnInitializeModifyAndSpawnEntities() {}

	//~ Begin AActor Overrides
	UE_API virtual void OnReplicationStartedForIris(const FOnReplicationStartedParams&) override;
	UE_API virtual void BeginPlay() override;
	UE_API virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	UE_API virtual bool IsHLODRelevant() const override;
	UE_API virtual void PostLoad() override;
#if WITH_EDITOR
	virtual bool IsUserManaged() const override { return true; }
	UE_API virtual void PreSave(FObjectPreSaveContext SaveContext) override;
	UE_API virtual void GetStreamingBounds(FBox& OutRuntimeBounds, FBox& OutEditorBounds) const override;
#endif
	//~ End AActor Overrides

	//~ Begin IActorInstanceManagerInterface Overrides
	/**
	 * Resolves collision indices on the game thread or a parallel game thread, returns INDEX_NONE on other threads
	 * Parallel callers must use a joined read phase with no instance or representation mutations
	 */
	UE_API virtual int32 ConvertCollisionIndexToInstanceIndex(int32 InIndex, const UPrimitiveComponent* RelevantComponent) const override;
	UE_API virtual AActor* FindActor(const FActorInstanceHandle& Handle) override;
	UE_API virtual AActor* FindOrCreateActor(const FActorInstanceHandle& Handle) override;
	UE_API virtual UClass* GetRepresentedClass(const int32 InstanceIndex) const override;
	UE_API virtual ULevel* GetLevelForInstance(const int32 InstanceIndex) const override;
	UE_API virtual FTransform GetTransform(const FActorInstanceHandle& Handle) const override;
	//~ End IActorInstanceManagerInterface Overrides

	/** 
	 * Called by Serialize for SaveGame archives to save / load IAD persistence data
	 * @param Record		The archive record to read / write IAD save data to
	 * @param InstanceData	The InstanceData to serialize from / to. May be nullptr when loading if Record's IAD has been removed since saving.
	 * 						In this case, we still need to read Record to seek the archive past this IAD record consistently.
	 * @param TimeDelta		Real time in seconds since serialization (0 when saving)
	 */
	UE_API void SerializeInstancePersistenceData(FStructuredArchive::FRecord Record, UInstancedActorsData* InstanceData, int64 TimeDelta) const;

	/** Despawns all entities spawned by individual UInstancedActorsData instances. */
	UE_API virtual void DespawnAllEntities();

	UE_DEPRECATED(5.8, "Using DespawnAllEntities with a parameter is deprecated.")
	UE_API void DespawnAllEntities(bool bIsSwitchingSubsystems);

	/** Attempts to run any 'pending' modifiers in ModifierVolumes where are appropriate to run given HasSpawnedEntities
	 * Called in BeginPlay prior to, and then again after SpawnEntities. Also called in AddModifierVolume.
	 * @see UInstancedActorsModifierBase::bRequiresSpawnedEntities
	 */
	UE_API void TryRunPendingModifiers();

	/** Called when persistent data has been applied / restored */
	UE_API void OnPersistentDataRestored();

	/** Calculate cumulative local space instance bounds for all PerActorClassInstanceData */
	UE_API FBox CalculateLocalInstanceBounds() const;

#if WITH_EDITOR
public:
	/** Helper function to create and initialize per-actor-class UInstancedActorsData's, optionally further partitioned by AdditionalInstanceTags */
	UE_API UInstancedActorsData& GetOrCreateActorInstanceData(TSubclassOf<AActor> ActorClass, const FInstancedActorsTagSet& AdditionalInstanceTags, bool bCreateEditorPreviewISMCs = true);

protected:
	UE_API virtual UInstancedActorsData* CreateNextInstanceActorData(TSubclassOf<AActor> ActorClass, const FInstancedActorsTagSet& AdditionalInstanceTags);

	/** Used to set the right properties on the editor ISMCs so we can do per-instance selection. */
	UE_API virtual void PreRegisterAllComponents() override;
#endif

	/** Configures given ISMComponent for editor-preview purposes */
	static UE_API void SetUpEditorPreviewISMComponent(TNotNull<UInstancedStaticMeshComponent*> ISMComponent);

	UPROPERTY(Transient)
	TObjectPtr<UInstancedActorsSubsystem> InstancedActorSubsystem;

	UPROPERTY(Transient)
	FInstancedActorsManagerHandle ManagerHandle;

	TSharedPtr<FMassEntityManager> MassEntityManager;

	/** Saved Actor Guid. Initialized from the actor name in constructor */ 
	UPROPERTY(VisibleAnywhere, Category=InstancedActors)
	FGuid SavedActorGuid = FGuid();

	/** True if SpawnEntities has been called to spawn entities. Reset in EndPlay */
	UPROPERTY(Transient)
	bool bHasSpawnedEntities = false;

	/** True if SetupLoadedInstances has ever been called */
	bool bHasSetupLoadedInstances : 1 = false;

	/** 
	 * Incremented in GetOrCreateActorInstanceData to provide IAD's with a stable, unique identifier
	 * within this IAM.
	 * @see UInstancedActorsData::ID
	 */
	UPROPERTY()
	uint16 NextInstanceDataID = 0;

	/** Per-actor-class instance data populated by AddActorInstance */
	UPROPERTY(Instanced, VisibleAnywhere, BlueprintReadOnly, Category=InstancedActors)
	TArray<TObjectPtr<UInstancedActorsData>> PerActorClassInstanceData;

	/** World space cumulative instance bounds, refreshed immediately before initial spatial registration */
	UPROPERTY(Transient)
	FBox InstanceBounds = FBox(ForceInit);

	/** Modifier volumes added via AddModifierVolume */
	TArray<TWeakObjectPtr<UInstancedActorsModifierVolumeComponent>> ModifierVolumes;

	/** 
	 * A bit flag per volume in ModifierVolumes for whether the volume has pending Modifiers to run on this manager
	 * i.e if PendingModifierVolumeModifiers[VolumeIndex] has any true flags.
	 * Some modifiers can run prior to entity spawning for efficiency purposes, others must be held 'pending'
	 * later execution after entities have spawned.
	 */
	TBitArray<> PendingModifierVolumes;

	/** 
	 * A set of bit flags per volume in ModifierVolumes, matching each modifiers Modifiers list, marking
	 * whether the Modifier has yet to run on this manager or not (true = needs running).
	 * 
	 * Some modifiers can run prior to entity spawning for efficiency purposes, others must be held 'pending'
	 * later execution after entities have spawned.
	 */
	TArray<TBitArray<>> PendingModifierVolumeModifiers;

	// Component routing uses manager array slots, not persistent IAD IDs
	UPROPERTY(Transient)
	TMap<TObjectPtr<UInstancedStaticMeshComponent>, int32> ISMComponentToInstanceDataMap;

	/** Class to be spawned to represent individual actor class instances. */
	UPROPERTY(EditAnywhere, Category=InstancedActor)
	TSubclassOf<UInstancedActorsData> InstancedActorsDataClass;

	mutable FMassEntityQuery InstancedActorLocationQuery;

private:
	/** Fixed ownership bounds captured on save and PIE duplication, separate from growing instance bounds */
	UPROPERTY()
	FBox ManagerCellBounds = FBox(ForceInit);

	/** Maps manager local positions to the saved source world frame so level instance transforms preserve cell ownership */
	UPROPERTY()
	FTransform ManagerToCellTransform = FTransform::Identity;

	/** Saved World Partition runtime grid name so cooked routing compares FNames case insensitively */
	UPROPERTY()
	FName ManagerRuntimeGrid = NAME_None;

	/** Distinguishes saved NAME_None from an older manager asset that has not captured ManagerRuntimeGrid */
	UPROPERTY()
	bool bHasSavedManagerRuntimeGrid = false;

#if WITH_EDITOR
	void UpdateManagerCellBounds();
#endif

	// Game thread reentrancy guard, nested scopes preserve the outer restriction
	mutable bool bIsIteratingInstanceData = false;

	// Limit repeated rejection warnings per manager
	double NextInjectionRejectionLogTime = 0.0;

	// Requested record counts, each IAD's NumInstances tracks how many slots have been consumed
	TMap<TWeakObjectPtr<UInstancedActorsData>, int32> PendingInjectedInstanceSpawns;

	// Retain received IADs while array insertion, record import or instance spawning is pending
	// Key is the slot supplied by the server
	UPROPERTY(Transient)
	TMap<int32, TObjectPtr<UInstancedActorsData>> PendingReplicatedInjectedInstanceDataBySlot;

	void MaterializePendingReplicatedInjectedInstanceData();
	bool InitializeInjectedInstanceData(UInstancedActorsData& InstanceData);
	bool SpawnPendingInjectedInstances(UInstancedActorsData& InstanceData, int32 NumInstanceSlots);

	FInstancedActorsInstanceHandle InjectActorInstanceRange(TSubclassOf<AActor> SourceActorClass, TConstArrayView<FTransform> InstanceTransforms, bool bWorldSpace, const FInstancedActorsTagSet& AdditionalInstanceTags);
	bool OwnsInjectedInstanceData(const UInstancedActorsData& InstanceData) const;
	bool HasReadyInjectedInstanceTemplate(const UInstancedActorsData& InstanceData, const UMassSpawnerSubsystem& Spawner) const;
	bool CanCreateInjectedInstanceData() const;
	bool CanExecuteInjectedInstanceWork(const UInstancedActorsData& InstanceData) const;

	enum class EInstanceActivationState : uint8 
	{ 
		// Activation has not been requested, startup may still be pending
		NotRequested, 
		// Request retained, registration may be pending, initialization has not started
		Requested, 
		// Initialization and its callbacks are running
		Initializing,
		// Initialization has returned
		Started, 
		// EndPlay has begun, reject requests until the next BeginPlay
		Stopped 
	};
	EInstanceActivationState ActivationState = EInstanceActivationState::NotRequested;

	UPROPERTY()
	FGuid ManagerGridGuid;

#if WITH_EDITORONLY_DATA
	/** Set this to false to be able to move the instances contained by this IAM.The property is not saved and will reset. */
	UPROPERTY(EditAnywhere, Transient, meta = (DisplayPriority = 1), Category = InstancedActors)
	bool bLockInstanceLocation = true;
#endif

	//~ Begin ISMInstanceManager Overrides
	UE_API virtual FText GetSMInstanceDisplayName(const FSMInstanceId& InstanceId) const override;
	UE_API virtual FText GetSMInstanceTooltip(const FSMInstanceId& InstanceId) const override;
	UE_API virtual bool CanEditSMInstance(const FSMInstanceId& InstanceId) const override;
	UE_API virtual bool CanMoveSMInstance(const FSMInstanceId& InstanceId, const ETypedElementWorldType WorldType) const override;
	UE_API virtual bool GetSMInstanceTransform(const FSMInstanceId& InstanceId, FTransform& OutInstanceTransform, bool bWorldSpace = false) const override;
	UE_API virtual bool SetSMInstanceTransform(const FSMInstanceId& InstanceId, const FTransform& InstanceTransform, bool bWorldSpace = false, bool bMarkRenderStateDirty = false, bool bTeleport = false) override;
	UE_API virtual void NotifySMInstanceMovementStarted(const FSMInstanceId& InstanceId) override;
	UE_API virtual void NotifySMInstanceMovementOngoing(const FSMInstanceId& InstanceId) override;
	UE_API virtual void NotifySMInstanceMovementEnded(const FSMInstanceId& InstanceId) override;
	UE_API virtual void NotifySMInstanceSelectionChanged(const FSMInstanceId& InstanceId, const bool bIsSelected) override;
	UE_API virtual bool DeleteSMInstances(TArrayView<const FSMInstanceId> InstanceIds) override;
	UE_API virtual bool DuplicateSMInstances(TArrayView<const FSMInstanceId> InstanceIds, TArray<FSMInstanceId>& OutNewInstanceIds) override;
	//~ End ISMInstanceManager Overrides

	/**
	 * Try to extract the actor from the provided handle or from associated Mass Entity.
	 * When unable to retrieve it returns nullptr but also the associated EntityView so caller could reuse it to create the actor.
	 */
	UE_API AActor* FindActorInternal(const FActorInstanceHandle& Handle, FMassEntityView& OutEntityView, bool bEnsureOnMissingInstanceDataOrMassEntity) const;

	UE_API AActor* GetActorForInstance(const UInstancedActorsData& InstanceData, const int32 InstancedActorIndex) const;

	UE_API FInstancedActorsInstanceHandle ActorInstanceHandleFromFSMInstanceId(const FSMInstanceId& InstanceId) const;
};


//-----------------------------------------------------------------------------
// inlines
//-----------------------------------------------------------------------------
inline FInstancedActorsManagerHandle AInstancedActorsManager::GetManagerHandle() const
{ 
	return ManagerHandle; 
}

inline FBox AInstancedActorsManager::GetInstanceBounds() const
{ 
	return InstanceBounds; 
}

inline bool AInstancedActorsManager::HasSpawnedEntities() const
{ 
	return bHasSpawnedEntities; 
}

inline TConstArrayView<TObjectPtr<UInstancedActorsData>> AInstancedActorsManager::GetAllInstanceData() const
{ 
	return PerActorClassInstanceData; 
}

inline TSharedPtr<FMassEntityManager> AInstancedActorsManager::GetMassEntityManager() const 
{ 
	return MassEntityManager; 
}

inline FMassEntityManager& AInstancedActorsManager::GetMassEntityManagerChecked() const
{
	check(MassEntityManager.IsValid());
	return *MassEntityManager;
}

inline UInstancedActorsSubsystem* AInstancedActorsManager::GetInstancedActorSubsystem() const 
{ 
	return InstancedActorSubsystem; 
}

inline UInstancedActorsSubsystem& AInstancedActorsManager::GetInstancedActorSubsystemChecked() const
{
	check(InstancedActorSubsystem);
	return *InstancedActorSubsystem;
}

#undef UE_API
