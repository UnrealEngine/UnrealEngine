// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Set.h"
#include "Containers/Ticker.h"
#include "Delegates/Delegate.h"
#include "Delegates/IDelegateInstance.h"
#include "EntityMetaDataPackageWatcher.h"
#include "EntityMetaDataStore.h"
#include "Subsystems/WorldSubsystem.h"
#include "Templates/UniquePtr.h"

#include "EntityWorldMetaData.generated.h"

#define UE_API ENTITYMETADATA_API

namespace UE::EntityMetaData::Read
{
class FResolvedEntityTree;
}

/**
 * World subsystem holding editor-side metadata about the entities of an editor world, read from package headers on disk without loading
 * the entities (see UE::EntityMetaData::FEntityMetaDataStore).
 *
 * The store holds the entities of this world only; the prefabs' template entities are in UEntityClassMetaData, one store per prefab
 * shared by every editor world. The world's store mirrors what is saved:
 *   - read when the world initializes;
 *   - each saved package of the world applied at the end of the package's save, read from the file the save wrote (a save that fails
 *     changes nothing: the engine does not report its end);
 *   - each deleted package applied on the next core tick after the editor reported the deletion (the package watcher's notification rules); a
 *     package whose file is still on disk then (the deletion of the file failed) is read again from its file;
 *   - read again when the world is renamed (the open map renamed in the content browser, or saved for the first time).
 * Unsaved edits are not tracked.
 *
 * The packages of the world: the world package, and the external entity packages of the store's entities. The external entity packages
 * are the packages under the world package's folder whose entities or removals name an owner the store holds as saving its owned entities
 * in their own packages (FEntityMetaDataStore::IsExternalEntityPackage). The folder alone is only a quick filter.
 *
 * Example: a map M in the package /Game/M, with an entity Truck_1 that saves its children in their own packages, and Truck_1's child Cab
 * saved in /Game/M/Truck_1/Cab: /Game/M and /Game/M/Truck_1/Cab are packages of the world (the world package, and an external entity
 * package of Truck_1). A prefab saved in /Game/M/ is not (none of the prefab's entities is owned by an entity of map M).
 *
 * Only created for EWorldType::Editor worlds, and only with SceneGraph.EntityMetaData.Enabled (see UE::EntityMetaData::IsEnabled); never
 * for PIE, game, or preview worlds.
 */
UCLASS(MinimalAPI)
class UEntityWorldMetaData : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	DECLARE_MULTICAST_DELEGATE_TwoParams(FOnStoreChanged, const UE::EntityMetaData::FEntityMetaDataStore&, const UE::EntityMetaData::FEntityMetaDataChanges&);
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnStoreRebuilt, const UE::EntityMetaData::FEntityMetaDataStore&);

	/** Returns the subsystem for InWorld, or nullptr when InWorld is null, is not an editor world, or the metadata is disabled. */
	static UE_API UEntityWorldMetaData* Get(const UWorld* InWorld);

	//~ Begin UWorldSubsystem interface
	UE_API virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	UE_API virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;
	UE_API virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	UE_API virtual void PostInitialize() override;
	UE_API virtual void PreDeinitialize() override;
	UE_API virtual void Deinitialize() override;
	//~ End UWorldSubsystem interface

	static UE_API void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);

	/**
	 * Rescans the world package (and its external entity packages) from disk, and rebuilds the store, then broadcasts OnStoreRebuilt once
	 * the rescan and the compose are done.
	 *
	 * Every id of the store is new: an id taken before reads as invalid. No OnStoreChanged. OnStoreChanging may still be broadcast during the
	 * rescan, with ids of the new store, when a package applied there changes a record already applied (removal placeholders naming an owner
	 * read before, a record adopted by an ancestor read after it): those announcements are not followed by a change set.
	 *
	 * Called when the world opens (PostInitialize), when the world is renamed (OnWorldRenamed: the store is read again under the new name),
	 * by the SceneGraph.EntityMetaData.Refresh console command, the viewer and tests. A rename or a Refresh that comes while the store cannot
	 * change is done on the next tick (FQueuedStoreUpdates::bRebuild). A save applies what the save changed instead
	 * (UpdateStoreFromSavedPackage).
	 *
	 * When called from an OnStoreChanging, OnStoreChanged or OnStoreRebuilt listener, the store is read again on the next tick, after the
	 * broadcast (the change being announced is made first, and the listeners after the caller still read their change set against the store
	 * it describes). So it is when called while entity metadata is
	 * in use (UE::EntityMetaData::Generated::IsMetaDataInUse: a listener of a resolved entity tree, a provider's Compute): the reader keeps
	 * what it holds until it is done.
	 */
	UE_API void Refresh();

	/**
	 * Whether a package may save entities of this world, by the package's name: the world package, or a package under the folder named
	 * after the world package.
	 *
	 * Only the cheap first filter of the package watcher. Whether a saved package other than the world package is applied is decided from
	 * what the package holds (UpdateStoreFromSavedPackage, FEntityMetaDataStore::IsExternalEntityPackage).
	 */
	UE_API bool IsWorldEntityPackage(FName PackageName) const;

	/**
	 * Applies a saved package of the world to the store.
	 *
	 * Source: read from the package's file InFilename (UE::EntityMetaData::ReadPackageContents, which waits for the pending asynchronous file
	 * writes first).
	 *
	 * A package other than the world package is applied only when the package is one of the external entity packages of the store's
	 * entities (FEntityMetaDataStore::IsExternalEntityPackage, the scan's rule). Otherwise what the store held for the package is removed.
	 *
	 * So that the store holds what a full read would:
	 *   - An entity of the package starts saving its owned entities in their own packages, or is one the store did not hold when a package
	 *     of its owned entities was saved: the packages already in the entity's folder are read and applied after the entity
	 *     (UE::EntityMetaData::UpdateStoreFromOwnedEntityPackages).
	 *   - An entity of the package stops saving its owned entities in their own packages: the packages of the entity's descendants that no
	 *     longer count by the scan's rule are removed (FEntityMetaDataStore::RemoveNoLongerExternalPackages). The engine leaves those packages
	 *     on disk, and a full read no longer reads them.
	 *
	 * Everything that changed is reported in one change set.
	 *
	 * An entity moving from its owner's package to a package of its own is Removed under its old id and Added under a new one.
	 *
	 * When told while the store cannot change (from inside an OnStoreChanging, OnStoreChanged or OnStoreRebuilt broadcast of the store, or
	 * while entity metadata is in use, UE::EntityMetaData::Generated::IsMetaDataInUse), nothing changes now, and the package is read from its
	 * file on the next tick.
	 */
	UE_API void UpdateStoreFromSavedPackage(FName InPackageName, const FString& InFilename);

	/**
	 * Removes what a deleted package of the world saved from the store.
	 *
	 * Also removes the packages of the descendants of the owners the deleted package held (entities saving their owned entities in their own
	 * packages) that no longer count by the scan's rule once those owners are gone.
	 *
	 * When told while the store cannot change (as for UpdateStoreFromSavedPackage), nothing changes now, and the package is applied from disk
	 * on the next tick (removed when its file is gone, read again otherwise).
	 */
	UE_API void UpdateStoreForDeletedPackage(FName PackageName);

	/**
	 * Applies now the deletions the package watcher holds until the next core tick, each from what is on disk now (FPackageWatcher::Flush). A
	 * saved package is not pending: it is applied at the end of its save. For tests, outside a deletion: called from inside one, it would
	 * find the file the deletion has not deleted yet and read the package again.
	 *
	 * Not here: what the store could not take when it was told (UpdateStoreFromSavedPackage, UpdateStoreForDeletedPackage,
	 * OnClassesInvalidated), applied on the next tick.
	 */
	UE_API void FlushPendingPackageChanges();

	/**
	 * What composing reads outside the store may have changed with no package saved: checked on the next tick. Called when a plugin is
	 * mounted or a module loaded (either may register redirects), once the mount or the load is over; tests call it for such an event.
	 *
	 * A check that finds nothing changed composes nothing and announces nothing. One that finds a change composes every entity and reports
	 * them Updated (OnStoreChanged).
	 *
	 * Not covered: redirects code registers at another time (FCoreRedirects::AddRedirectList), and the placeholder console variable set from
	 * the console; both are followed at the next save or read of the world.
	 */
	UE_API void CheckComposeInputsOnNextTick();

	const UE::EntityMetaData::FEntityMetaDataStore& GetStore() const
	{
		return Store;
	}

	/**
	 * Whether the store is in the middle of a change: announcing it (OnStoreChanging), broadcasting it (OnStoreChanged), being rebuilt
	 * (Refresh, its OnStoreRebuilt broadcast included), applying a package change the watcher notifies, or applying queued updates. The
	 * subsystem must not be removed then (its watcher would be stopped and its store reset mid-change).
	 */
	bool IsStoreChanging() const
	{
		return Store.IsBroadcastingChanging() || bBroadcastingStoreChanged || bRefreshing || bProcessingQueuedUpdates || PackageWatcher.IsNotifying();
	}

	/**
	 * Broadcast after saved or deleted packages or replaced objects were applied to the store, and after the instances of dropped prefab
	 * classes were composed again (UEntityClassMetaData::OnClassesInvalidated). Not on Refresh (OnStoreRebuilt).
	 *
	 * When the compose that came with the change composed every entity again (what composing reads outside the store changed: the record rules,
	 * the generated structs, the property redirects, the engine's placeholder support), every entity is announced as updating (OnStoreChanging)
	 * before that compose, and listed in Updated.
	 *
	 * Replaced objects are patched into the store at once. The store is composed again and this event broadcast at once too when the store
	 * can change, and otherwise (while entity metadata is in use, UE::EntityMetaData::FMetaDataUseScope, or inside a broadcast of the store)
	 * on the next tick, or with the next update processed before it, which takes every queued update: a prefab class drop the class metadata
	 * deferred to the end of a use scope, for example, so this event can then be broadcast from the end of a reader's use scope.
	 *
	 * No record is added, removed or composed again during this broadcast. A change a listener causes (a package of the world
	 * saved or deleted, a prefab class dropped, a Refresh) is applied on the next tick, and broadcast then; replaced objects are patched into
	 * the records at once (ids unchanged) and composed and broadcast on the next tick. So every listener reads the change set against the
	 * store it describes: every id it lists is valid in the store (Removed: no longer).
	 * Example: a listener saves an external entity package of the world in reaction to a change; the listeners after it still read the
	 * change set they were given against the store as that change left it, and the save's change set is broadcast on the next tick.
	 *
	 * Low level: a change set lists store entities only (an entity only a prefab's template has is never in it); a consumer of the world's
	 * entities usually reads a view of them built from these events instead.
	 */
	FOnStoreChanged& OnStoreChanged()
	{
		return StoreChangedEvent;
	}

	/**
	 * Broadcast once at the end of Refresh, after the rescan and the compose: the store was rebuilt, and every id a listener holds may name
	 * nothing or another record now. A listener drops what it keeps by id and reads the store again (by path).
	 *
	 * As during OnStoreChanged, the store does not change during this broadcast: a change a listener causes is applied on the next tick, so that
	 * every listener is told of the rebuild before a change set of the rebuilt store.
	 *
	 * Example: a tree view keyed by store entity id rebuilds its items; a log of changes drops the record copies it took for an announcement.
	 *
	 * Low level: a consumer of the world's entities usually reads a view of them built from these events instead.
	 */
	FOnStoreRebuilt& OnStoreRebuilt()
	{
		return StoreRebuiltEvent;
	}

	/**
	 * Broadcast by the store before it applies a change, while the records still hold their old values. Refresh resets the store without
	 * announcing it, but its rescan may broadcast this for records of the new store (see Refresh), with no OnStoreChanged after it.
	 *
	 * Low level: a consumer of the world's entities usually reads a view of them built from these events instead.
	 */
	UE::EntityMetaData::FEntityMetaDataStore::FOnChanging& OnStoreChanging()
	{
		return Store.OnChanging();
	}

private:
	friend class FEntityMetaDataModule;

	/** Bound to FEditorDelegates::OnPreLoadWorldPackage: with entity metadata enabled, tags the load to leave the world's external entities unloaded. */
	static void OnPreLoadWorldPackage(FName PackageName, TSet<FName>& LoadTags);

	void OnPackageChanged(const UE::EntityMetaData::FPackageChange& InChange);
	void NotifyStoreChanged(const UE::EntityMetaData::FEntityMetaDataChanges& Changes);

	/**
	 * Whether the store can change now: not while it announces a change (OnStoreChanging, FEntityMetaDataStore::IsBroadcastingChanging),
	 * nor while it broadcasts a change made (OnStoreChanged, bBroadcastingStoreChanged), nor while it is rebuilt (Refresh and its
	 * OnStoreRebuilt broadcast, bRefreshing), nor while entity metadata is in use (UE::EntityMetaData::Generated::IsMetaDataInUse), which a
	 * change would free under the reader, nor while the queued updates are processed (bProcessingQueuedUpdates).
	 */
	bool CanChangeStoreNow() const;

	/** A saved or deleted package of the world the store was told (UpdateStoreFromSavedPackage, UpdateStoreForDeletedPackage). */
	struct FQueuedPackageChange
	{
		FName PackageName;

		/** The file the save wrote. Not read for a deletion, nor once bFromDisk is set. */
		FString Filename;

		/** A deletion (UpdateStoreForDeletedPackage), not a save. */
		bool bDeleted = false;

		/**
		 * Set once the change waited for a tick (ProcessQueuedUpdates): the package is then applied from what is on disk, read from its file
		 * when the file exists and removed otherwise (ApplyPackageFromDiskInto). From disk because what a save wrote is valid only while its
		 * end is reported, and the file holds the same; a deletion is told once its file is final, which it still is on the tick.
		 */
		bool bFromDisk = false;
	};

	/**
	 * The updates the store was asked for and has not taken yet. Every entry point that changes the store adds its update here, then asks for
	 * the queue to be processed (ProcessQueuedUpdates): at once when the store can change (CanChangeStoreNow), which is the usual case and
	 * leaves the queue empty, on the next tick otherwise. An update processed before that tick takes the waiting ones with it: "on the next
	 * tick" in the comments of this class means on the next tick at the latest.
	 */
	struct FQueuedStoreUpdates
	{
		/** The saved and deleted packages, in the order they were told. A package waiting for a tick is listed once. */
		TArray<FQueuedPackageChange> Packages;

		/** The dropped classes whose instances are composed again (OnClassesInvalidated). */
		TArray<FTopLevelAssetPath> InvalidatedClasses;

		/**
		 * Change sets already announced (OnStoreChanging) whose compose and OnStoreChanged are still to come: the records an object replacement
		 * patched (OnObjectsReplaced). The ids no longer valid when the queue is processed are left out.
		 */
		UE::EntityMetaData::FEntityMetaDataChanges AnnouncedChanges;

		/**
		 * Entities to announce as updated, compose and report: the entities whose composed values lost an object to the garbage collector
		 * (OnPostReachabilityAnalysis). The ids no longer valid when the queue is processed are left out.
		 */
		TArray<UE::EntityMetaData::FEntityMetaDataId> StaleEntities;

		/**
		 * What composing reads outside the store is checked: set by the tick (TickQueuedUpdates, from bCheckComposeInputsOnNextTick), and by a
		 * class drop (OnClassesInvalidated), which comes with a change of what composing reads when it follows a drop of the generated structs.
		 */
		bool bCheckComposeInputs = false;

		/**
		 * The store is read again (RebuildStore), and the rest of the updates is dropped: a Refresh, or the world renamed (OnWorldRenamed).
		 */
		bool bRebuild = false;

		bool IsEmpty() const
		{
			return Packages.IsEmpty() && InvalidatedClasses.IsEmpty() && AnnouncedChanges.IsEmpty() && StaleEntities.IsEmpty() && !bCheckComposeInputs && !bRebuild;
		}

		void Reset()
		{
			Packages.Reset();
			InvalidatedClasses.Reset();
			AnnouncedChanges.Reset();
			StaleEntities.Reset();
			bCheckComposeInputs = false;
			bRebuild = false;
		}
	};

	/** Adds a saved package (InFilename the file the save wrote) or a deleted one (bInDeleted, InFilename empty) to the queue. */
	void QueuePackageChange(FName InPackageName, const FString& InFilename, bool bInDeleted);

	/**
	 * Does every queued update (QueuedUpdates) now when the store can change; when it cannot, all of them wait for the next tick
	 * (ScheduleQueuedUpdates), the packages to be applied from disk then. The one place where the store is changed, composed and announced.
	 *   - A rebuild asked for reads the store again (RebuildStore), and the rest of the updates is dropped with it.
	 *   - Otherwise one change set holds the change sets already announced, the packages in the order they were queued, the instances of the
	 *     dropped classes and the stale entities; it is composed once (which also checks what composing reads outside the store) and
	 *     announced once (OnStoreChanged).
	 */
	void ProcessQueuedUpdates();

	/** The work of Refresh, run by ProcessQueuedUpdates once the store can change: the rescan, the compose and the OnStoreRebuilt broadcast. */
	void RebuildStore();

	/** Adds the ticker of TickQueuedUpdates to the core ticker, unless it is already added. */
	void ScheduleQueuedUpdates();

	/**
	 * The core ticker's call ScheduleQueuedUpdates asked for: processes the queue (ProcessQueuedUpdates), with the compose-inputs check when
	 * one was asked for (bCheckComposeInputsOnNextTick). While the store cannot change it stays added and is run again at the next run of
	 * the core ticker.
	 */
	bool TickQueuedUpdates(float InDeltaTime);

	/** Stops the watcher, removes the ticker and the bindings, and empties the queue and the store. Does nothing more when called again. */
	void StopAndResetStore();

	/**
	 * The work of UpdateStoreFromSavedPackage, into InOutChanges: nothing is composed or announced, the caller does that once for all it
	 * applies (ProcessQueuedUpdates applies several packages). The caller holds a Compose::Private::FComposeInputsSyncScope, and the store
	 * can change (CanChangeStoreNow). Returns whether the store was changed: false when the package is not one of the world's packages and
	 * the store held nothing of it, or when its file could not be read and the store held nothing it names.
	 */
	bool ApplySavedPackageInto(FName InPackageName, const FString& InFilename, UE::EntityMetaData::FEntityMetaDataChanges& InOutChanges);

	/** The work of UpdateStoreForDeletedPackage, into InOutChanges, as ApplySavedPackageInto. */
	void ApplyDeletedPackageInto(FName PackageName, UE::EntityMetaData::FEntityMetaDataChanges& InOutChanges);

	/**
	 * Reads InPackageName from its file when the file exists (ApplySavedPackageInto), or removes it from the store otherwise
	 * (ApplyDeletedPackageInto), into InOutChanges. Returns whether the store was changed.
	 */
	bool ApplyPackageFromDiskInto(FName InPackageName, UE::EntityMetaData::FEntityMetaDataChanges& InOutChanges);

	/**
	 * Applies a queued package change into InOutChanges: as it was told when it is processed in the call that told it (ApplySavedPackageInto
	 * for a save, ApplyDeletedPackageInto for a deletion), from disk once it waited for a tick (ApplyPackageFromDiskInto). Returns whether
	 * the store was changed.
	 */
	bool ApplyQueuedPackageChangeInto(const FQueuedPackageChange& InPackage, UE::EntityMetaData::FEntityMetaDataChanges& InOutChanges);


	/** The world was renamed (FWorldDelegates::OnPostWorldRename): the store is read again under the world's new name (Refresh). */
	void OnWorldRenamed(UWorld* InWorld);

	/**
	 * Removes from the store, into InOutChanges, the packages of InOutOwnedPackages (FEntityMetaDataStore::CollectEntityPackagesInSubtree) that are no
	 * longer external entity packages of the world. Leaves out InChangedPackage (the package saved or deleted) and the world package.
	 *
	 * Returns whether any was removed.
	 */
	bool RemoveOwnedPackagesNoLongerExternal(FName InChangedPackage, TSet<FName>& InOutOwnedPackages, UE::EntityMetaData::FEntityMetaDataChanges& InOutChanges);

	void OnObjectsReplaced(const TMap<UObject*, UObject*>& ReplacementMap);

	/**
	 * Clears the store's references to the objects about to be destroyed. The entities whose composed values lost one are composed again and
	 * announced on the next tick (FQueuedStoreUpdates::StaleEntities), never inside the collection: OnStoreChanging then comes after the values
	 * were cleared.
	 */
	void OnPostReachabilityAnalysis();
	void OnClassesInvalidated(TConstArrayView<FTopLevelAssetPath> ClassPaths);

	/** The work of OnClassesInvalidated, into InOutChanges, as ApplySavedPackageInto: the instances of the dropped classes marked updated. */
	void MarkInstancesOfClassesUpdated(TConstArrayView<FTopLevelAssetPath> ClassPaths, UE::EntityMetaData::FEntityMetaDataChanges& InOutChanges);
	/**
	 * Folds the own override record of every entity dirty for composing onto the values the entity inherits, and decides the entity's issues
	 * again (UE::EntityMetaData::Compose::ComposeDirtyEntities), without rereading anything from disk.
	 *
	 * Run after anything changes the records or the class metadata the records fold against; that change marks the entities it changes
	 * dirty, with their descendants.
	 *
	 * 3 examples, with a map M open in the editor and a prefab P_Truck placed in map M:
	 *
	 * Example 1 - a package of map M is saved: the entities the save changed are composed, with their descendants.
	 *
	 * Example 2 - P_Truck is saved: the instances of P_Truck (and of the classes dropped with P_Truck) are composed, with their descendants.
	 *
	 * Example 3 - a Refresh: every entity is composed (Refresh marks the whole store dirty).
	 *
	 * It is cheap because the own records are kept as the scan prepared them.
	 *
	 * When what composing reads outside the store changed since the store's last compose (the record rules, the generated structs, the
	 * property redirects mirrored onto them, the engine's placeholder support), every entity is composed again: with InOutChanges given,
	 * every entity but the added ones is announced as updating (OnStoreChanging) first and added to InOutChanges' Updated, so that a listener
	 * keeping composed values reads them again. Updated is used rather than OnStoreRebuilt because the records and their ids are unchanged, only the
	 * composed values may differ. Refresh passes null: it reports OnStoreRebuilt.
	 *
	 * Returns false when refused, with an ensure, from inside an OnChanging broadcast of the store: nothing is composed, and the caller must
	 * not announce its change set. ProcessQueuedUpdates, its one caller besides the rebuild, asks CanChangeStoreNow first and leaves that
	 * case to the next tick, before changing anything, so the refusal is a guard that no caller is expected to meet.
	 */
	bool ComposeStore(UE::EntityMetaData::FEntityMetaDataChanges* InOutChanges);

	UE::EntityMetaData::FEntityMetaDataStore Store;
	UE::EntityMetaData::FPackageWatcher PackageWatcher;
	FOnStoreChanged StoreChangedEvent;
	FOnStoreRebuilt StoreRebuiltEvent;

	/**
	 * The updates the store has not taken yet (ProcessQueuedUpdates). Empty outside an entry point unless the store could not change when
	 * an update was told, or a garbage collection left entities to compose again: those wait for the next tick. Emptied by a rebuild, which
	 * reads everything again and reports OnStoreRebuilt instead, and by StopAndResetStore.
	 */
	FQueuedStoreUpdates QueuedUpdates;

	/**
	 * A compose-inputs check was asked for (CheckComposeInputsOnNextTick). Kept out of the queue until the tick: an update processed before
	 * the tick (a save's end) must not use the check up, as a plugin mount or a module load may register its redirects later in the frame.
	 */
	bool bCheckComposeInputsOnNextTick = false;

	/**
	 * True while OnStoreChanged is broadcast (NotifyStoreChanged). No record is added, removed or composed again then (CanChangeStoreNow): a
	 * listener's save, deletion, class drop or Refresh is applied on the next tick, and so is the compose after an object replacement
	 * (OnObjectsReplaced).
	 *
	 * This is because the listeners after the one causing the change still read the change set being broadcast, whose ids a nested change
	 * would remove or give to other records.
	 */
	bool bBroadcastingStoreChanged = false;

	/**
	 * True for the whole of RebuildStore: the rescan, the compose and the OnStoreRebuilt broadcast. Nothing else changes the store then
	 * (CanChangeStoreNow): a listener's change, and work deferred to the end of a use scope inside the rescan (a class drop), are applied on
	 * the next tick, after every listener got OnStoreRebuilt.
	 */
	bool bRefreshing = false;

	/**
	 * True while ProcessQueuedUpdates applies, composes and announces the updates it took. Nothing else changes the store then
	 * (CanChangeStoreNow): work deferred to the end of a use scope the processing opens (a class drop after a read or a compose) and a change
	 * a listener of OnStoreChanging asks for are queued for the next tick, so the change set being made is announced whole, with valid ids.
	 */
	bool bProcessingQueuedUpdates = false;

	FTSTicker::FDelegateHandle QueuedUpdatesTickHandle;
	FDelegateHandle WorldRenamedHandle;
	FDelegateHandle ObjectsReplacedHandle;
	FDelegateHandle PostReachabilityAnalysisHandle;
	FDelegateHandle ClassesInvalidatedHandle;
	FDelegateHandle PluginMountedHandle;
	FDelegateHandle ModulesChangedHandle;

	//~ Begin resolved entity tree: implemented in EntityWorldMetaDataResolvedTree.cpp
public:
	/**
	 * The resolved entity tree of the world (UE::EntityMetaData::Read::FResolvedEntityTree), on this store: every entity loading the world
	 * would create, with a handle per entity.
	 *
	 * Results:
	 *   - the tree is kept up to date from this store's change sets, usually once per frame (at most once per flush);
	 *   - a consumer of the world's entities (a tool listing them, a proxy drawing them) listens to the tree instead of the store's events.
	 *
	 * The tree is built:
	 *   - on the first GetResolvedTree or BuildResolvedTreeIfNeeded. The outliner of the editor asks for every editor world when the world's tree
	 *     is created (SceneGraph.EntityMetaData.Outliner.Enabled, on by default); with it off, a world nobody asks about costs nothing;
	 *   - at the store's first event when the tree is checked after each flush (Read::Private::IsVerifyResolvedTreeAfterFlushEnabled: every
	 *     automation test, or SceneGraph.EntityMetaData.ResolvedTree.VerifyAfterFlush).
	 *
	 * Store changes are applied:
	 *   - at the next core tick (a one-shot core ticker added by the first change); a core tick run inside the tree's own update leaves them for
	 *     the tick after;
	 *   - or at once, by FResolvedEntityTree::FlushPendingChanges.
	 *
	 * At a store rebuild (a Refresh), every node of a built tree is bound again by path, and the handles of the entities still there are kept:
	 *   - at once when nothing listens to the tree, so that a read right after the rebuild gets the rebuilt store;
	 *   - at the next flush when something listens, which broadcasts OnRebuilt.
	 *
	 * Lifetime:
	 *   - created with this world metadata (the same world types and the same SceneGraph.EntityMetaData.Enabled gate): started as the last thing
	 *     Initialize does, before the world metadata reads its world (PostInitialize);
	 *   - created and removed with it too when a test turns the metadata on or off at run time (UE::EntityMetaData::OnEnabledChanged; the console
	 *     cannot change it). Turned on, the tree starts after the world metadata read its world (the end of PostInitialize);
	 *   - removed with its world (the world's cleanup) or with the metadata turned off. Turned off, the world metadata flushes the tree first, so a
	 *     consumer gets the last changes; its world's collection has already removed the world metadata then (Get gives null), so a listener of
	 *     that flush uses the tree it is given. Turned off from a listener of the tree, the removal waits for the end of the outermost
	 *     FMetaDataUseScope, so that flush runs once the tree's own flush is over, with its caller still on the stack, and broadcasts (OnChanged,
	 *     or OnRebuilt after a store rebuild) only when changes arrived meanwhile. At the world's cleanup nothing is flushed, nor while the tree
	 *     is updating (a flush is refused then): the changes since the last flush are dropped with the tree. Then GetResolvedTree is refused;
	 *   - the tree is destroyed with the world metadata's removal, right after OnResolvedTreeRemoving and before the store is reset. A tree
	 *     pointer is not kept across anything that can remove the world metadata (a flush or a build whose listener turns the metadata off, a
	 *     world's cleanup): reach the tree through the world metadata (Get, then HasResolvedTree, GetResolvedTree), or hold an FMetaDataUseScope
	 *     across the use, which delays a turn-off of the metadata until it ends. A world metadata removed while its tree is updating (its build,
	 *     its flush or a provider's compute on the stack: a tree listener cleaned up the world) does not destroy the tree: it leaks it, with an
	 *     ensure;
	 *   - a consumer learns that a tree is created from OnResolvedTreeCreated and that it goes from OnResolvedTreeRemoving, both static, for
	 *     every editor world and every cause (a world loaded or cleaned up, the metadata turned on or off). In OnResolvedTreeRemoving it drops
	 *     its tree pointer and its handles and removes its delegates of the tree, and reads nothing: the world metadata's final flush, when the
	 *     metadata is turned off, comes before OnResolvedTreeRemoving, so its OnChanged or OnRebuilt still reaches the consumer. A consumer that
	 *     starts after a world was loaded gets that world's tree from Get(World)->GetResolvedTree().
	 *
	 * The tree follows the store through the store's own events (OnStoreChanging, OnStoreChanged, OnStoreRebuilt), bound when it starts.
	 *
	 * GetResolvedTree: the tree, built on first use. Null, with an ensure, when the tree is not started yet or once the world metadata is
	 * deinitialized (HasResolvedTree): no store event would update it. The pointer is not kept across anything that can remove the world
	 * metadata (the metadata turned off, the world cleaned up), as the tree is destroyed with it: ask the world metadata again, or hold an
	 * FMetaDataUseScope across the use, which delays a turn-off of the metadata until it ends.
	 */
	UE_API UE::EntityMetaData::Read::FResolvedEntityTree* GetResolvedTree();

	/** Whether GetResolvedTree gives a tree: false before the tree starts, and once the world metadata is deinitialized. */
	UE_API bool HasResolvedTree() const;

	/**
	 * Builds the tree when nobody did yet, which broadcasts OnRebuilt to its listeners. For a consumer that bound the tree it was given by
	 * OnResolvedTreeCreated and needs it built. Does nothing when there is no tree (HasResolvedTree).
	 */
	UE_API void BuildResolvedTreeIfNeeded();

	DECLARE_MULTICAST_DELEGATE_TwoParams(FOnResolvedTreeCreated, UWorld* /*World*/, UE::EntityMetaData::Read::FResolvedEntityTree& /*Tree*/);
	DECLARE_MULTICAST_DELEGATE_TwoParams(FOnResolvedTreeRemoving, UWorld* /*World*/, UE::EntityMetaData::Read::FResolvedEntityTree& /*Tree*/);

	/**
	 * Broadcast when an editor world's tree is created: with a world being loaded (the end of Initialize), and when a test turns the metadata on
	 * at run time (the end of PostInitialize, before UE::EntityMetaData::OnEnabledChanged(true)). The tree is not built yet and its store may
	 * not be read yet: the handler binds the tree's OnChanged and OnRebuilt, keeps the tree, and builds it with GetResolvedTree or
	 * BuildResolvedTreeIfNeeded: unless the tree is checked after every flush (an automation test, or
	 * SceneGraph.EntityMetaData.ResolvedTree.VerifyAfterFlush), only these two build it, and a tree that is not built broadcasts nothing. The
	 * world's entities then arrive through OnRebuilt once the store is read. Static: bound once, for every world.
	 */
	static UE_API FOnResolvedTreeCreated& OnResolvedTreeCreated();

	/**
	 * Broadcast before an editor world's tree is released: at the world's cleanup, or when the metadata is turned off. The handler drops its
	 * handles and its pointer to the tree, and removes its delegates of the tree; it does not flush the tree or read its store. The tree is
	 * destroyed when the handlers return (leaked, with an ensure, while it is updating), and the store is reset after that. Broadcast once for
	 * every tree that was created; the world is null when the world metadata has lost it by then, so a handler finds what it holds from the tree.
	 */
	static UE_API FOnResolvedTreeRemoving& OnResolvedTreeRemoving();

private:
	/**
	 * Makes the tree on Store, binds the store's events, and broadcasts OnResolvedTreeCreated. Called as the last thing Initialize does, or at
	 * the end of PostInitialize when the metadata was turned on at run time (bStartTreeAfterFirstRefresh). The tree is not built here, but a
	 * handler of OnResolvedTreeCreated may build it (the outliner of the editor does), and a listener of that build may turn the metadata off,
	 * which removes this world metadata and its tree before the call returns: nothing may follow the call.
	 */
	void StartResolvedTree();

	/**
	 * Called by PreDeinitialize, before StopResolvedTree. Removed from a live world (the metadata turned off at run time, OnEnabledChanged), the
	 * changes received since the last flush are applied, and checked, before the tree goes. Not at a world's cleanup, and not while the tree is
	 * updating, when a flush is refused (StopResolvedTree reports that case).
	 */
	void FlushResolvedTreeBeforeStop();

	/**
	 * Broadcasts OnResolvedTreeRemoving, removes the flush ticker and the store bindings, and destroys the tree (leaked, with an ensure, while it is
	 * updating). Called before the store is reset; does nothing more when called again.
	 */
	void StopResolvedTree();

	/**
	 * Builds the tree now when it is checked after each flush (Read::Private::IsVerifyResolvedTreeAfterFlushEnabled) and nobody built it yet.
	 * True when it built it.
	 */
	bool BuildResolvedTreeIfVerifyAfterFlushEnabled();

	void OnStoreChangingForResolvedTree(const UE::EntityMetaData::FEntityMetaDataStore& InStore, const UE::EntityMetaData::FEntityMetaDataPendingChanges& InPending);
	void OnStoreChangedForResolvedTree(const UE::EntityMetaData::FEntityMetaDataStore& InStore, const UE::EntityMetaData::FEntityMetaDataChanges& InChanges);
	void OnStoreRebuiltForResolvedTree(const UE::EntityMetaData::FEntityMetaDataStore& InStore);

	/** Adds the one-shot ticker that flushes the tree at the next core tick, unless it is already added. */
	void ScheduleResolvedTreeFlush();
	bool OnResolvedTreeFlushTick(float InDeltaTime);

	/**
	 * The tree, on Store. Declared after Store and the store's events, so that it is destroyed before them. The handlers above are bound to those
	 * events by StartResolvedTree and removed by StopResolvedTree, the only place the tree is reset. StopResolvedTree can run from inside a
	 * handler (a listener of a build that handler makes turns the metadata off), so a handler reads the tree after such a build only once it
	 * has checked that the tree is still there.
	 */
	TUniquePtr<UE::EntityMetaData::Read::FResolvedEntityTree> ResolvedTree;

	FDelegateHandle ResolvedTreeStoreChangingHandle;
	FDelegateHandle ResolvedTreeStoreChangedHandle;
	FDelegateHandle ResolvedTreeStoreRebuiltHandle;
	FTSTicker::FDelegateHandle ResolvedTreeFlushTickHandle;

	/** Set by Initialize when the world was initialized already (the metadata turned on at run time): PostInitialize starts the tree. */
	bool bStartTreeAfterFirstRefresh = false;
	//~ End resolved entity tree
};

#undef UE_API
