// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PCGCommon.h"
#include "Elements/PCGActorSelector.h"
#include "Grid/PCGGridDescriptor.h"
#include "Grid/PCGExecutionSourceOctree.h"
#include "RuntimeGen/PCGRuntimeGenScheduler.h"

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Templates/Function.h"
#include "UObject/ObjectKey.h"
#include "UObject/ObjectPtr.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/SoftObjectPtr.h"
#include "UObject/WeakObjectPtr.h"

class AActor;
class ALandscapeProxy;
class APCGPartitionActor;
class FLandscapeProxyComponentDataChangedParams;
class ILevelInstanceInterface;
class UObject;
class UPCGComponent;
class UPCGGraph;
class UPCGSubsystem;
class UWorld;
class UWorldPartition;
class FWorldPartitionActorDescInstance;
class FPackageReloadedEvent;

enum class EPackageReloadPhase : uint8;

/**
* This class currently serves two purposes:
* - Keep a mapping between original and local execution sources.
* - Do change tracking to refresh execution sources.
*
* Its meant to be part of the PCG Subsystem and owned by it. We offload some logic to this class to avoid to clutter the subsystem.
*/
class FPCGTrackingManager
{
public:
	friend UPCGSubsystem;
	friend FPCGRuntimeGenScheduler;

	~FPCGTrackingManager() = default;

	/** Initializes callbacks, etc, tied to the PCG subsystem */
	void Initialize();

	/** Deinitializes callbacks, etc, tied to the PCG subsystem */
	void Deinitialize();
	
	/** Should be called by the subsystem to handle delayed operations. */
	void Tick();

	/** Returns the PCGSubystem's World */
	UWorld* GetWorld() const;

#if WITH_EDITOR
	/** Notify that we exited the Landscape edit mode. */
	void NotifyLandscapeEditModeExited();

	static void BuildPartitionActorRecords(APCGWorldActor* PCGWorldActor, UWorldPartition* WorldPartition, TMap<FPCGGridCellDescriptor, FGuid>& OutPartitionActorRecords, TSet<FGuid>& OutInvalidPartitionActors);
#endif // WITH_EDITOR

	/** Register a new execution source or update it. Returns true if it was added/updated. Thread safe */
	bool RegisterOrUpdateExecutionSource(IPCGGraphExecutionSource* InExecutionSource, bool bDoPartitionMapping = true);

	/** In case of blueprints, we need to remap the old execution source destroyed by the construction script to the new one. Returns true if a re-mapping was done. Thread safe */
	bool RemapExecutionSource(const IPCGGraphExecutionSource* OldExecutionSource, IPCGGraphExecutionSource* NewExecutionSource, bool bDoPartitionMapping);

	/** Unregister a execution source. Can force it, if we have a delayed unregister. Thread safe */
	void UnregisterExecutionSource(IPCGGraphExecutionSource* InExecutionSource, bool bForce = false);

	/** Register a new Partition actor, will be added to a map and will query all intersecting volume to bind to them if asked. Thread safe */
	void RegisterPartitionActor(APCGPartitionActor* InActor);

	/** Unregister a Partition actor, will be removed from the map and remove itself to all intersecting volumes. Thread safe */
	void UnregisterPartitionActor(APCGPartitionActor* InActor);

	/** Return a copy of all the registered partitioned execution sources. Thread safe */
	TSet<IPCGGraphExecutionSource*> GetAllRegisteredPartitionedExecutionSources() const;

	/** Return a copy of all the registered non-partitioned execution sources. Thread safe */
	TSet<IPCGGraphExecutionSource*> GetAllRegisteredNonPartitionedExecutionSources() const;

	/** Return a copy of all the registered execution sources. Thread safe */
	TSet<IPCGGraphExecutionSource*> GetAllRegisteredExecutionSources() const;

	/** Retrieves a local component using grid descriptor and grid coordinates, returns nullptr if no such component is found. */
	UPCGComponent* GetLocalComponent(const FPCGGridDescriptor& GridDescriptor, const FIntVector& CellCoords, const UPCGComponent* InOriginalComponent) const;

	APCGPartitionActor* GetPartitionActor(const FPCGGridDescriptor& GridDescriptor, const FIntVector& CellCoords) const;

#if WITH_EDITOR
	/** Returns true if there is record of a partition actor living in a certain grid cell, regardless of whether or not it is loaded. */
	bool DoesPartitionActorRecordExist(const FPCGGridDescriptor& GridDescriptor, const FIntVector& GridCoords) const;
#endif
private:

	/** Used to track where a change comes from. */
	enum class EChangedObjectReason
	{
		ActorAdded,
		ActorChanged,
		ActorDeleted,
		ObjectChanged,
		ObjectSaved,
		PCGComponentGenerated,
		Undefined
	};

#if WITH_EDITOR
	void RegisterDelegates();
	void UnregisterDelegates();

	/** If the partition grid size change, call this to empty the Partition actors map */
	void ResetPartitionActorsMap();

	void RegisterTracking(IPCGGraphExecutionSource* InExecutionSource);
	void UpdateTracking(IPCGGraphExecutionSource* InExecutionSource, bool bInShouldDirtyActors, const TArray<FPCGSelectionKey>* OptionalChangedKeys = nullptr);

	void ProcessDelayedEvents();
	bool ShouldDelayActor(AActor* InActor) const;
#endif
	bool RegisterOrUpdateExecutionSource(IPCGGraphExecutionSource* InExecutionSource, bool bDoPartitionMapping, bool bForce);

	// This class is only meant to be used as part of the PCG Subsytem and owned by it.
	// So we put constructors private.
	// We also need this class to be default constructible, since the PCGSubsytem needs to be default constructible.
	FPCGTrackingManager() = default;
	explicit FPCGTrackingManager(UPCGSubsystem* PCGSubsystem);

	bool RegisterOrUpdatePartitionedExecutionSource(IPCGGraphExecutionSource* InExecutionSource, bool bDoPartitionMapping = true);
	bool RegisterOrUpdateNonPartitionedExecutionSource(IPCGGraphExecutionSource* InExecutionSource);

	void UnregisterPartitionedExecutionSource(IPCGGraphExecutionSource* InExecutionSource);
	void UnregisterNonPartitionedExecutionSource(IPCGGraphExecutionSource* InExecutionSource);

	/* Call the InFunc function to all local component registered to the original component. Return the list of all the tasks scheduled. Thread safe*/
	TArray<FPCGTaskId> DispatchToRegisteredLocalComponents(UPCGComponent* OriginalComponent, const TFunctionRef<FPCGTaskId(UPCGComponent*, const TArray<FPCGTaskId>&)>& InFunc) const;

	/* Call the InFunc function to all local component from the set of partition actors. Return the list of all the tasks scheduled. */
	TArray<FPCGTaskId> DispatchToLocalComponents(UPCGComponent* OriginalComponent, const TSet<TObjectPtr<APCGPartitionActor>>& PartitionActors, const TFunctionRef<FPCGTaskId(UPCGComponent*, const TArray<FPCGTaskId>&)>& InFunc) const;

	/** Call the InFunc function to all partitioned execution sources which bounds intersect 'InBounds'. */
	void ForAllIntersectingPartitionedExecutionSources(const FBoxCenterAndExtent& InBounds, TFunctionRef<void(IPCGGraphExecutionSource*)> InFunc) const;

	/** Call the InFunc function for all original execution sources (regardless of partitioned or not). */
	void ForAllOriginalExecutionSources(TFunctionRef<void(IPCGGraphExecutionSource*)> InFunc);

	/** Gather all the execution sources within some bounds. */
	TArray<IPCGGraphExecutionSource*> GetAllIntersectingExecutionSources(const FBoxCenterAndExtent& InBounds) const;

	/** Iterate other all the int coordinates given a box and call a callback. Thread safe */
	void ForAllIntersectingPartitionActors(const FBox& InBounds, TFunctionRef<void(APCGPartitionActor*)> InFunc) const;

	/** Update the current mapping between a PCG component and its PCG Partition actors */
	void UpdateMappingPCGComponentPartitionActor(UPCGComponent* InComponent, bool bInChangeGraphInstances = true);

	/** Returns the current mapping between a PCG component and its PCG Partition actors */
	TSet<TObjectPtr<APCGPartitionActor>> GetPCGComponentPartitionActorMappings(UPCGComponent* InComponent) const;
	
	/** Delete the current mapping between a PCG component and its PCG Partition actors */
	void DeleteMappingPCGComponentPartitionActor(UPCGComponent* InComponent);

	/** Returns true if an executon source is registered */
	bool IsExecutionSourceRegistered(const IPCGGraphExecutionSource* InExecutionSource) const;

	/** Return true if there are any Original or Non-Partitioned execution sources set to GenerateAtRuntime. */
	bool AnyRuntimeGenExecutionSourcesExist() const;

	// Typedef to store the previous position and previous tags of changed actors.
	using FActorPreviousData = TTuple<FBox, TSet<FName>, double>;

#if WITH_EDITOR
	/** Return true if the key is tracked.*/
	bool IsKeyTracked(const FPCGSelectionKey& InKey) const;

	/** Return true if the actor is tracked.*/
	bool IsActorTracked(const AActor* InActor) const;

	void OnPackageReloaded(const EPackageReloadPhase InPackageReloadPhase, FPackageReloadedEvent* InPackageReloadedEvent);
	void OnActorDescInstanceAdded(FWorldPartitionActorDescInstance* InActorDescInstance);
	void OnActorDescInstanceRemoved(FWorldPartitionActorDescInstance* InActorDescInstance);
	void OnActorAdded(AActor* InActor);
	void OnActorLoaded(AActor& InActor);
	void OnActorAdded_Internal(AActor* InActor, bool bShouldDirty);
	void OnActorChanged_Internal(AActor* InActor, UObject* InOriginatingChangeObject, const EChangedObjectReason InChangeReason);
	void OnActorChanged_Recursive(AActor* InActor, UObject* InOriginatingChangeObject, const EChangedObjectReason InChangeReason);
	void OnActorDeleted(AActor* InActor);
	void OnActorUnloaded(AActor& InActor);
	void OnActorDeleted_Internal(AActor* InActor, bool bShouldDirty);
	void OnLandscapeChanged(ALandscapeProxy* InLandscape, const FLandscapeProxyComponentDataChangedParams& InChangeParams);
	void OnLevelInstancesUpdated(const TArray<ILevelInstanceInterface*>& InLevelInstances);
	void OnLevelInstanceEditCancelled(ILevelInstanceInterface* InLevelInstance, bool bInHasDiscardedChanges);
	void ApplyLandscapeChanges(ALandscapeProxy* InLandscape);
	void OnObjectModified(UObject* InObject);
	void OnObjectPropertyChanged(UObject* InObject, FPropertyChangedEvent& InEvent);
	void OnObjectSaved(UObject* InObject, FObjectPreSaveContext InObjectSaveContext);
	void OnPCGGraphStartsGenerating(IPCGGraphExecutionSource* InExecutionSource);
	void OnPCGGraphGeneratedOrCleaned(IPCGGraphExecutionSource* InExecutionSource);
	void OnPCGGraphCancelled(IPCGGraphExecutionSource* InExecutionSource);

	/** Remap the tracking in case of blueprints. */
	void RemapTracking(const IPCGGraphExecutionSource* InOldExecutionSource, IPCGGraphExecutionSource* InNewExecutionSource);

	/** Unregister tracking when a execution source is removed */
	void UnregisterTracking(IPCGGraphExecutionSource* InExecutionSource);

	/** Unregister tracking when a execution source is removed or keys are unregistered */
	void UnregisterTracking(IPCGGraphExecutionSource* InExecutionSource, const TSet<FPCGSelectionKey>* OptionalKeysToUntrack);

	/** Trigger an update when an object/actor changed.
	* Can specify previous actor data if it has moved or tags changed to also update components that were at its previous position or tracked previous tags.
	* Can also specify an optional object, originating the change, to avoid re-dirtying a component if it was the origin.
	* Another option when an actor is deleted/unload, don't refresh their components.
	*/
	void OnObjectChanged(UObject* InObject, const EChangedObjectReason InChangeReason, const FActorPreviousData* InPreviousData = nullptr, const UObject* InOriginatingChangeObject = nullptr);

	void OnSelectionKeyChanged(const FPCGSelectionKey& InSelectionKey, const UObject* InOriginatingChangeObject, TArrayView<const FBox> InBounds);
	void OnSelectionKeyChanged(const FPCGSelectionKey& InSelectionKey, const UObject* InOriginatingChangeObject, const TSet<FName>& InRemovedTags, bool bInNoRefreshOwner, TArrayView<const FBox> InBounds);

	/** Gather all settings from a given execution source that track the key, and clear the cache for them. Returns true if we should dirty afterwards (aka at least one settings was cleared and/or landscape changed). */
	bool ClearCacheForKeys(const TArray<FPCGSelectionKey>& InKeys, const IPCGGraphExecutionSource* InExecutionSource, const bool bIntersect, const UObject* InOriginatingChange) const;

	/** Build initial records for existing partition actors */
	void BuildPartitionActorRecords();

	/** Used by the PCG Builder to force dispatched local components to be dependency chained together so that they do not run at the same time for determinism */
	void SetChainedDispatchToLocalComponents(bool bInChainedDispatch) { bChainedDispatchToLocalComponents = bInChainedDispatch; }
#endif // WITH_EDITOR

private:
	// Cached subsystem
	UPCGSubsystem* PCGSubsystem = nullptr;

	// Mapping Component <-> PartitionActor
	/** Octree tracking all partitioned pcg components */
	FPCGExecutionSourceOctreeAndMap PartitionedOctree;

	/** Mapping from grid size and grid coords to partition actor. We can only have 1 partition actor per grid cell. */
	TMap<FPCGGridDescriptor, TMap<FIntVector, TObjectPtr<APCGPartitionActor>>> PartitionActorsMap;
	mutable PCG::FSharedLock PartitionActorsMapLock;

	/** Mapping between original components and its overlapping partition actors. */
	TMap<const UPCGComponent*, TSet<TObjectPtr<APCGPartitionActor>>> ComponentToPartitionActorsMap;
	mutable PCG::FSharedLock ComponentToPartitionActorsMapLock;

	/** Will hold all the components that are not partitioned (and not local) and are tracking something. Will be use to dispatch actor tracking updates. */
	FPCGExecutionSourceOctreeAndMap NonPartitionedOctree;

#if WITH_EDITOR
	/** Components to be registered/unregistered on the next frame. see RegisterOrUpdatePCGComponent/UnregisterPCGComponent for a better understanding on why it is needed. */
	mutable PCG::FLock DelayedComponentsRegistrationLock;
	TSet<UPCGComponent*> DelayedComponentsToUnregister;
	TSet<UPCGComponent*> DelayedComponentsToRegister;
	
	// Tracking actors
	/** Keep a mapping between tracked keys and the execution sources that track them, and the tracking needs to be culled.*/
	TMap<FPCGSelectionKey, TSet<IPCGGraphExecutionSource*>> CulledTrackedKeysToExecutionSourcesMap;

	/** Same mapping but for always tracked keys */
	TMap<FPCGSelectionKey, TSet<IPCGGraphExecutionSource*>> AlwaysTrackedKeysToExecutionSourcesMap;

	mutable PCG::FSharedLock TrackedComponentsLock;

	// Keep track of actors that aren't yet ready (or if the subsystem is not yet ready), whether we should dirty them in next tick.
	TMap<TObjectKey<AActor>, TTuple<TObjectKey<UObject>, EChangedObjectReason>> DelayedChangedActors;
	
	/** Transient map of actors and their previous data, it's set in the pre object change to be able to track changes (such as tags or positions) */
	TMap<TObjectKey<AActor>, FActorPreviousData> ActorToPreviousDataMap;

	/** Transient map that keep track of all execution source that depend on other execution sources component currently generating, to trigger the refresh only once, when all are done. */
	TMap<FObjectKey, TArray<FObjectKey>> ExecutionSourcesToDependencyMap;

	// Part for the delayed landscape change update
	double LastLandscapeDirtyTime = -1.0;
	TArray<TObjectKey<ALandscapeProxy>> DelayedModifiedLandscapes;

	// Keep track of all dirtied landscapes and force a refresh on them when exiting edit mode.
	TArray<TObjectKey<ALandscapeProxy>> DirtiedLandscapes;

	// Temp boolean to indicate we are currently exiting the landscape edit mode
	bool bIsCurrentlyExitingLandscapeEditMode = false;

	// Time keeper for cleaning up cached previous actor data
	double LastPreviousActorDataCleanup = -1.0;

	// Set of existing PCG Partition Actors (for World Partition worlds)
	TMap<FPCGGridCellDescriptor, FGuid> PartitionActorRecords;
	// Previously generated PCG Partition Actors to ignore (will prevent them from getting registered and mark them for deletion)
	TSet<FGuid> InvalidPartitionActors;

	// If dispatch needs to run the local comopnents one after the other through dependency chain for determinism
	bool bChainedDispatchToLocalComponents = false;
#endif // WITH_EDITOR
};