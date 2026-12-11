// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityWorldMetaData.h"
#include "EntityMetaDataCommandUtils.h"
#include "Compose/EntityMetaDataComposePrivate.h"

#include "Async/Async.h"
#include "Containers/Ticker.h"
#include "Editor.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "Entity.h"
#include "EntityClassMetaData.h"
#include "EntityMetaDataLog.h"
#include "EntityMetaDataPackageScan.h"
#include "EntityMetaDataTestHooksPrivate.h"
#include "Read/EntityMetaDataResolve.h"
#include "Read/EntityMetaDataResolvedEntityTree.h" // The complete tree type, for the destructor compiled with this class's generated code
#include "MetaData/Record/EntityMetaDataRecord.h"
#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructs.h"
#include "Compose/EntityMetaDataCompose.h"
#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructsInvalidation.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/PackageName.h"
#include "Misc/PackagePath.h"
#include "Misc/StringBuilder.h"
#include "Modules/ModuleManager.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Subsystems/SubsystemCollection.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(EntityWorldMetaData)

namespace UE::EntityMetaData::Private
{
	static bool bDontLoadExternalEntities = false;
	static FAutoConsoleVariableRef CVarDontLoadExternalEntities(
		TEXT("SceneGraph.EntityMetaData.DontLoadExternalEntities"),
		bDontLoadExternalEntities,
		TEXT("With SceneGraph.EntityMetaData.Enabled, world packages load without their external entities. Off: the metadata is on and the external entities still load. Read when a world package loads.")
	);

	static void RefreshWorldMetaData(UWorld* World)
	{
		UEntityWorldMetaData* MetaData = UEntityWorldMetaData::Get(World);
		if (!MetaData)
		{
			LogNoWorldMetaData(World);
			return;
		}

		MetaData->Refresh();
	}

	static FAutoConsoleCommandWithWorld CmdRefreshWorldMetaData(
		TEXT("SceneGraph.EntityMetaData.Refresh"),
		TEXT("Rescans the world's entity metadata from the package files on disk."),
		FConsoleCommandWithWorldDelegate::CreateStatic(&RefreshWorldMetaData)
	);

	static void BenchmarkScan(const TArray<FString>& Args, UWorld* World)
	{
		const UPackage* WorldPackage = World ? World->GetPackage() : nullptr;
		FPackagePath PackagePath = WorldPackage ? WorldPackage->GetLoadedPath() : FPackagePath();
		if (!WorldPackage || PackagePath.IsEmpty() || !FPackageName::DoesPackageExist(PackagePath, &PackagePath))
		{
			UE_LOGF(LogEntityMetaData, Display, "World '%ls' has no package file to scan", *GetNameSafe(World));
			return;
		}

		const int32 Count = Args.IsEmpty() ? 10 : FMath::Max(1, FCString::Atoi(*Args[0]));
		const FString Filename = PackagePath.GetLocalFullPath();
		const FName PackageName = WorldPackage->GetLoadedPath().GetPackageFName();

		// Same options as Refresh; the scans go to a local store, so the world's store is left as it is
		FScanOptions Options;
		Options.ClassProvider = UEntityClassMetaData::Get();
		TArray<double> Milliseconds;
		FScanResult Result;
		int32 NumEntities = 0;
		int32 NumMetadataStructs = 0;
		for (int32 Iteration = 0; Iteration < Count; ++Iteration)
		{
			FEntityMetaDataStore Store;
			const double Start = FPlatformTime::Seconds();
			if (!ScanPackageMetaData(Filename, PackageName, Options, Store, &Result))
			{
				UE_LOGF(LogEntityMetaData, Warning, "Benchmark: could not scan '%ls'", *PackageName.ToString());
				return;
			}
			Milliseconds.Add((FPlatformTime::Seconds() - Start) * 1000.0);
			NumEntities = Store.Num();
			NumMetadataStructs = Store.NumMetadataStructs();
		}

		// The first scan may read class metadata the later ones find cached
		const double First = Milliseconds[0];
		Milliseconds.Sort();
		double Total = 0.0;
		for (const double Value : Milliseconds)
		{
			Total += Value;
		}
		UE_LOGF(LogEntityMetaData, Display,
			"Benchmark of '%ls', %d scans: min %.3f ms, median %.3f ms, mean %.3f ms, max %.3f ms, first %.3f ms;"
			" %d packages, %d exports, %d entities, %d metadata structs, %d unresolved object references per scan",
			*PackageName.ToString(), Count, Milliseconds[0], Milliseconds[Count / 2], Total / Count, Milliseconds.Last(), First,
			Result.NumPackagesRead, Result.NumExports, NumEntities, NumMetadataStructs, Result.NumUnresolvedObjectPaths);
	}

	static FAutoConsoleCommandWithWorldAndArgs CmdBenchmarkScan(
		TEXT("SceneGraph.EntityMetaData.BenchmarkScan"),
		TEXT("Scans the world's package files N times (default 10) into a scratch store and logs the timings and counts."),
		FConsoleCommandWithWorldAndArgsDelegate::CreateStatic(&BenchmarkScan)
	);
}

UEntityWorldMetaData* UEntityWorldMetaData::Get(const UWorld* InWorld)
{
	if (InWorld)
	{
		return InWorld->GetSubsystem<UEntityWorldMetaData>();
	}

	return nullptr;
}

void UEntityWorldMetaData::OnPreLoadWorldPackage(FName PackageName, TSet<FName>& LoadTags)
{
	if (UE::EntityMetaData::IsEnabled() && UE::EntityMetaData::Private::bDontLoadExternalEntities)
	{
		LoadTags.Add(UE::EntityPackage::GetDontLoadExternalEntitiesTag());
	}
}

bool UEntityWorldMetaData::ShouldCreateSubsystem(UObject* Outer) const
{
	return UE::EntityMetaData::IsEnabled() && Super::ShouldCreateSubsystem(Outer);
}

bool UEntityWorldMetaData::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	// Only the main editor world. Not PIE, game, or preview worlds (Blueprint editor, Static Mesh editor, etc.).
	return WorldType == EWorldType::Editor;
}

void UEntityWorldMetaData::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	// The store mirrors the files: every save of a package of this world is applied when the save ends, from the package file the save
	// wrote; every deletion on the next core tick, the package removed when its file is gone and read again from its file when the
	// deletion failed (the watcher reports it as a file to read). What the store cannot take when it is told is applied from disk on the next tick
	PackageWatcher.Start(
		[this](FName PackageName)
		{
			return IsWorldEntityPackage(PackageName);
		},
		[this](const UE::EntityMetaData::FPackageChange& Change)
		{
			OnPackageChanged(Change);
		});

	// Replaced objects (Blueprint reinstancing, asset reload) must not be left referenced by the metadata
	ObjectsReplacedHandle = FCoreUObjectDelegates::OnObjectsReplaced.AddUObject(this, &UEntityWorldMetaData::OnObjectsReplaced);

	// The metadata does not keep the objects it references alive: the ones about to be destroyed become unresolved paths
	PostReachabilityAnalysisHandle = FCoreUObjectDelegates::PostReachabilityAnalysis.AddUObject(this, &UEntityWorldMetaData::OnPostReachabilityAnalysis);

	// A renamed world names its packages differently: the watcher's filter follows the new name, and the store is read again under it
	WorldRenamedHandle = FWorldDelegates::OnPostWorldRename.AddUObject(this, &UEntityWorldMetaData::OnWorldRenamed);

	// Instances of a saved or deleted prefab, or of a prefab deriving from it, no longer build on the same class metadata
	if (UEntityClassMetaData* ClassMetaData = UEntityClassMetaData::Get())
	{
		ClassesInvalidatedHandle = ClassMetaData->OnClassesInvalidated().AddUObject(this, &UEntityWorldMetaData::OnClassesInvalidated);
	}
	else
	{
		UE_CALL_ONCE([this]() { UE_LOGF(LogEntityMetaData, Warning, "UEntityWorldMetaData of '%ls' initialized without UEntityClassMetaData: its store is not composed against any prefab and does not follow prefab saves.", *GetNameSafe(GetWorld())); });
	}

	// A plugin mounted or a module loaded while editing may register redirects (a module's StartupModule may add some): what composing reads
	// is checked on the next tick, once the mount or the load is over
	PluginMountedHandle = IPluginManager::Get().OnNewPluginMounted().AddWeakLambda(this, [this](IPlugin& InPlugin)
	{
		CheckComposeInputsOnNextTick();
	});
	ModulesChangedHandle = FModuleManager::Get().OnModulesChanged().AddWeakLambda(this, [this](FName InModuleName, EModuleChangeReason InReason)
	{
		if (InReason == EModuleChangeReason::ModuleLoaded)
		{
			CheckComposeInputsOnNextTick();
		}
	});

	// Last: the tree's store handlers are bound before the first Refresh (PostInitialize); OnResolvedTreeCreated handlers may build it at once.
	// A world being loaded is not initialized yet here: UWorld::InitWorld creates its subsystems before it flags the world initialized. An
	// initialized world means the metadata was turned on at run time (only a test switches SceneGraph.EntityMetaData.Enabled): the tree then
	// starts after the first Refresh (PostInitialize), so that the store is read before the tree exists and no build of the tree runs inside
	// that Refresh.
	// @todo_sg_metadata Remove the late start once a turn-off of the metadata asked during the tree's build takes the cleanup path of a removal
	// asked from the tree's own stack instead of being refused: started early, the tree builds inside the first Refresh (every automation test
	// checks it after each flush), where a turn-off from its listener is refused with an ensure
	const UWorld* World = GetWorld();
	bStartTreeAfterFirstRefresh = World != nullptr && World->IsInitialized();
	UE_LOGF(LogEntityMetaData, Verbose, "UEntityWorldMetaData of '%ls': world initialized already: %ls, the resolved entity tree starts %ls", *GetNameSafe(World), bStartTreeAfterFirstRefresh ? TEXT("yes") : TEXT("no"), bStartTreeAfterFirstRefresh ? TEXT("after the first Refresh") : TEXT("now"));
	if (!bStartTreeAfterFirstRefresh)
	{
		StartResolvedTree();
	}
}

void UEntityWorldMetaData::PostInitialize()
{
	Super::PostInitialize();

	UE_LOGF(LogEntityMetaData, Verbose, "UEntityWorldMetaData initialized for world '%ls'", *GetNameSafe(GetWorld()));

	// The world package is fully loaded at this point; read the entity metadata its file (and external entity packages) hold
	Refresh();

	// The metadata turned on at run time: the tree starts once the store is read (Initialize)
	if (bStartTreeAfterFirstRefresh)
	{
		bStartTreeAfterFirstRefresh = false;
		StartResolvedTree();
	}
}

void UEntityWorldMetaData::PreDeinitialize()
{
	// The tree goes before the store is reset: its final flush reads the store, and OnResolvedTreeRemoving comes before the reset
	FlushResolvedTreeBeforeStop();
	StopResolvedTree();
	StopAndResetStore();

	Super::PreDeinitialize();
}

void UEntityWorldMetaData::Deinitialize()
{
	// A subsystem removed from a world that is not initialized or is being cleaned up gets no PreDeinitialize first
	// (FWorldSubsystemCollection::OnPreRemoveSubsystem), nor one removed from inside its own Initialize (at a world's load, a listener of the
	// tree's build from an OnResolvedTreeCreated handler turned the metadata off): the tree, the watcher and the bindings are dropped here, the
	// tree with no flush. Does nothing when PreDeinitialize ran
	StopResolvedTree();
	StopAndResetStore();
	UE_LOGF(LogEntityMetaData, Verbose, "UEntityWorldMetaData deinitialized for world '%ls'", *GetNameSafe(GetWorld()));

	Super::Deinitialize();
}

void UEntityWorldMetaData::StopAndResetStore()
{
	PackageWatcher.Stop();
	FTSTicker::RemoveTicker(QueuedUpdatesTickHandle);
	QueuedUpdatesTickHandle.Reset();
	QueuedUpdates.Reset();
	bCheckComposeInputsOnNextTick = false;
	IPluginManager::Get().OnNewPluginMounted().Remove(PluginMountedHandle);
	PluginMountedHandle.Reset();
	FModuleManager::Get().OnModulesChanged().Remove(ModulesChangedHandle);
	ModulesChangedHandle.Reset();
	FWorldDelegates::OnPostWorldRename.Remove(WorldRenamedHandle);
	WorldRenamedHandle.Reset();
	FCoreUObjectDelegates::OnObjectsReplaced.Remove(ObjectsReplacedHandle);
	ObjectsReplacedHandle.Reset();
	FCoreUObjectDelegates::PostReachabilityAnalysis.Remove(PostReachabilityAnalysisHandle);
	PostReachabilityAnalysisHandle.Reset();
	if (UEntityClassMetaData* ClassMetaData = UEntityClassMetaData::Get())
	{
		ClassMetaData->OnClassesInvalidated().Remove(ClassesInvalidatedHandle);
	}
	ClassesInvalidatedHandle.Reset();
	Store.Reset();
}

void UEntityWorldMetaData::AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector)
{
	Super::AddReferencedObjects(InThis, Collector);
	UEntityWorldMetaData* This = static_cast<UEntityWorldMetaData*>(InThis);
	This->Store.AddReferencedObjects(Collector, InThis);
}

void UEntityWorldMetaData::Refresh()
{
	// Called by the world's initialization, the console, the viewer and tests, and when the world is renamed.
	// From an OnChanging listener of the store, the change being announced has not been made yet. From an OnStoreChanged or OnStoreRebuilt
	// listener, the listeners after it would read their change set, or the store they were told was rebuilt, against a store rebuilt again,
	// whose ids name nothing or other records. From inside a read (a listener of a resolved entity tree, a provider's Compute), the reader
	// would see what it holds freed. Read again on the next tick then, once the broadcast is over and nothing reads the metadata
	// (ProcessQueuedUpdates waits for CanChangeStoreNow)
	QueuedUpdates.bRebuild = true;
	ProcessQueuedUpdates();
}

void UEntityWorldMetaData::RebuildStore()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UEntityWorldMetaData::RebuildStore);

#if WITH_DEV_AUTOMATION_TESTS
	++UE::EntityMetaData::Tests::Hooks::GetWorkCounts().NumWorldRefreshes;
#endif
	// Held for the whole rebuild (CanChangeStoreNow): work a reader of the scan or the compose deferred to the end of its use scope (a class
	// drop, the compose after an object replacement), and a change a listener of OnStoreRebuilt asks for, wait for the next tick. So every
	// listener gets OnStoreRebuilt before a change set of the rebuilt store, and no change set names the store's ids from before the rebuild
	TGuardValue<bool> RefreshingGuard(bRefreshing, true);
	// What is read again follows what composing reads outside the store as it is now (the redirects registered now): the prefabs cached under
	// other inputs are read again. Synced once for the scan and the compose
	const UE::EntityMetaData::Compose::Private::FComposeInputsSyncScope InputsSynced(UEntityClassMetaData::Get());

	// The rescan reads every package as it is now, including the pending ones and the queued ones (ProcessQueuedUpdates took those out of
	// the queue), and composes against the class metadata as it is now
	PackageWatcher.DiscardPending();

	const UWorld* World = GetWorld();
	const UPackage* WorldPackage = World ? World->GetPackage() : nullptr;
	if (!WorldPackage)
	{
		Store.Reset();
		StoreRebuiltEvent.Broadcast(Store);
		return;
	}

	// The class metadata resolves each entity's class chain ahead of the entity itself: prefab instances only save themselves
	// and their overrides, so their template trees come from the class metadata the scan makes present first.
	UE::EntityMetaData::ScanWorldPackageMetaData(*WorldPackage, UEntityClassMetaData::Get(), Store);

	// A prefab instance saves only the fields the instance changed, so the instance's override record has to be folded onto the value the
	// instance inherits before anything reads the store; until then the record reports class defaults for every field the instance did not
	// touch. The whole store is composed: a full compose is every entity marked dirty for composing (a store just scanned has every entity
	// dirty already).
	Store.MarkAllComposeDirty();
	// The rebuild tells listeners that everything may have changed: no Updated of every entity on top of it
	ComposeStore(nullptr);
	StoreRebuiltEvent.Broadcast(Store);
}

bool UEntityWorldMetaData::IsWorldEntityPackage(FName PackageName) const
{
	const UWorld* World = GetWorld();
	const UPackage* WorldPackage = World ? World->GetPackage() : nullptr;
	if (!WorldPackage || PackageName.IsNone())
	{
		return false;
	}

	const FName WorldPackageName = UE::EntityMetaData::GetPackageIdentityName(*WorldPackage);
	if (PackageName == WorldPackageName)
	{
		return true;
	}

	// External entity packages nest under the folder named after the world package: <World>/<Entity>/<Child>
	TStringBuilder<256> Prefix;
	Prefix << WorldPackageName << TEXT('/');
	TStringBuilder<256> Name;
	Name << PackageName;
	return Name.ToView().StartsWith(Prefix.ToView(), ESearchCase::IgnoreCase);
}

void UEntityWorldMetaData::UpdateStoreFromSavedPackage(FName InPackageName, const FString& InFilename)
{
	// Called by the watcher at the end of a save, which may come from inside a read (a reader would see the store changed), from an
	// OnChanging listener of the store (the change being announced is not made yet) or from an OnStoreChanged or OnStoreRebuilt listener (the
	// listeners after it would read their change set, or the rebuilt store, against a store that moved on): the package is then read from its
	// file on the next tick, which holds what the save wrote (ProcessQueuedUpdates)
	QueuePackageChange(InPackageName, InFilename, false);
	ProcessQueuedUpdates();
}

bool UEntityWorldMetaData::ApplySavedPackageInto(FName InPackageName, const FString& InFilename, UE::EntityMetaData::FEntityMetaDataChanges& InOutChanges)
{
	// Same reading options as Refresh: class chains first
	UE::EntityMetaData::FScanOptions Options;
	Options.ClassProvider = UEntityClassMetaData::Get();

	// The store takes what the file the save wrote holds, never what the package's objects would give if gathered from memory: one code
	// path for every package, the file is the truth, and outside a save the record writer cannot know what SavePackage would write. Measured
	// on the Scale_10k test map: reading the file costs 0.316 ms per package against 0.447 ms for gathering from memory, and gathering got
	// the classes of the saved objects wrong in 6,981 of 10,996 records.
	// ReadPackageContents waits for every pending asynchronous file write first, this save's included (UPackage::WaitForAsyncFileWrites), so
	// the file of a save that writes it asynchronously (SAVE_Async) is complete when it is read.
	check(IsInGameThread());
	TRACE_CPUPROFILER_EVENT_SCOPE(UEntityWorldMetaData::ApplySavedPackageInto);
	TRACE_CPUPROFILER_EVENT_SCOPE_TEXT(InPackageName);
	UE::EntityMetaData::FPackageContents Contents;
	if (!UE::EntityMetaData::ReadPackageContents(InFilename, InPackageName, Options, Contents))
	{
		// The store still holds what the package saved before this save: its entities are flagged MetaDataUnreadable, so every reader returns
		// Unavailable for them (and BaseUnavailable for what inherits from them) instead of the old values. Their contents are marked stale, so
		// that composing decides nothing from them (whether loading creates them): they keep their place in the tree. The next save of the
		// package that reads applies it again and clears both.
		TArray<UE::EntityMetaData::FEntityMetaDataId> Ids;
		Store.ForEachEntityInPackage(InPackageName, [&Ids](UE::EntityMetaData::FEntityMetaDataId Id)
		{
			Ids.Add(Id);
		});
		// The owners the package's removal placeholders name are flagged too: the store keeps the placeholders as last read, so their removal
		// state may predate the save. Example: Truck_1 saves its children in their own packages and deletes its inherited child Trailer; the
		// engine records that in a placeholder package naming Truck_1. If that package cannot be read after a save, Truck_1 reads Unavailable
		// (its own records are fresh, so its contents are not marked stale)
		TArray<UE::EntityMetaData::FEntityMetaDataId> Owners;
		Store.CollectRemovalPlaceholderOwners(InPackageName, Owners);
		UE_LOGF(LogEntityMetaData, Warning, "Saved package '%ls' could not be read from '%ls': its %d entities read Unavailable until it is saved again, and the %d owners its removal placeholders name in the store of '%ls' until their own package is saved again or the world metadata is refreshed.", *InPackageName.ToString(), *InFilename, Ids.Num(), Owners.Num(), *GetNameSafe(GetWorld()));
		if (Ids.IsEmpty() && Owners.IsEmpty())
		{
			return false;
		}
		TArray<UE::EntityMetaData::FEntityMetaDataId> Flagged = Ids;
		Flagged.Append(Owners);
		Store.MarkUpdated(Flagged, &InOutChanges);
		for (const UE::EntityMetaData::FEntityMetaDataId Id : Ids)
		{
			Store.AddEntityIssue(Id, UE::EntityMetaData::EIssue::MetaDataUnreadable);
			Store.MarkContentsStale(Id);
		}
		for (const UE::EntityMetaData::FEntityMetaDataId Owner : Owners)
		{
			Store.AddEntityIssue(Owner, UE::EntityMetaData::EIssue::MetaDataUnreadable);
		}
		return true;
	}
	UE_LOGF(LogEntityMetaData, Verbose, "Saved package '%ls' read from its file", *InPackageName.ToString());

	// Besides the world package, only the external entity packages of the store's entities are part of the world, by the scan's rule: a
	// package merely saved in the folder of the world package (a prefab, a level) is not read by the scan, so it is not applied either.
	// A package the store held that is no longer an external entity package of the world is taken out, as a full read would leave the package out.
	const UPackage* WorldPackage = GetWorld() ? GetWorld()->GetPackage() : nullptr;
	const bool bWorldPackage = WorldPackage != nullptr && InPackageName == UE::EntityMetaData::GetPackageIdentityName(*WorldPackage);
	if (!bWorldPackage && !Store.IsExternalEntityPackage(Contents))
	{
		UE_LOGF(LogEntityMetaData, Verbose, "Saved package '%ls' is not an external entity package of the world: not applied", *InPackageName.ToString());
		// A save of several packages can save an owned entity's package before the owner's package: the owner, once applied, reads its folder,
		// where this package is (UpdateStoreFromOwnedEntityPackages, for every owner the store did not hold)
		if (Store.HasPackage(InPackageName) || Store.HasRemovedEntities(InPackageName))
		{
			ApplyDeletedPackageInto(InPackageName, InOutChanges);
			return true;
		}
		return false;
	}

	// An owner entity that starts saving its owned entities in their own packages makes the packages already on disk next to those packages
	// count again, removal placeholders included, on load as here
	// (KEB_RemovalPlaceholderCountsOnlyWhenExternal in EntityMetaDataKnownEngineBehaviors.h):
	// those packages are not saved with the owner, so they are read from the owner's folder. So are the packages of an owner the store does
	// not hold yet: packages of its owned entities may be on disk already (saved before the owner, or kept on disk by an undo that brings the
	// owner back). Decided before the package is applied, which records the flag: every such owner in the package, nested ones included
	TArray<FSoftObjectPath> Owners;
	// The other way round, an entity that stops saving its owned entities in their own packages leaves those packages on disk, and
	// neither the save nor a deletion reports them; the scan no longer reads them (nor the removal placeholders among them,
	// KEB_RemovalPlaceholderCountsOnlyWhenExternal), so those packages are taken out of the store (RemoveOwnedPackagesNoLongerExternal)
	TArray<FSoftObjectPath> StoppedOwners;
	for (const UE::EntityMetaData::FPackageEntity& Entity : Contents.Entities)
	{
		const UE::EntityMetaData::FEntityMetaDataId Id = Store.FindEntity(Entity.Path);
		if (!Entity.bHasExternalChildren)
		{
			if (Store.IsValid(Id) && Store.GetRecord(Id).bHasExternalChildren)
			{
				StoppedOwners.Add(Entity.Path);
			}
			continue;
		}
		if (!Store.IsValid(Id) || !Store.GetRecord(Id).bHasExternalChildren)
		{
			Owners.Add(Entity.Path);
		}
	}

	// An owner the package held and no longer saves (deleted, or moved to another package) leaves the store with the package, and the scan
	// reads no package of an owner it does not read: the packages of its owned entities stop counting, as when the owner's package is deleted
	// (UpdateStoreForDeletedPackage). Their deletions may never be told (a package not saved, a deletion that failed). Collected before the
	// package is applied, while the store still holds the owners and what is nested under them
	TSet<FName> LeavingOwnedPackages;
	{
		TSet<FSoftObjectPath> SavedEntities;
		SavedEntities.Reserve(Contents.Entities.Num());
		for (const UE::EntityMetaData::FPackageEntity& Entity : Contents.Entities)
		{
			SavedEntities.Add(Entity.Path);
		}
		Store.ForEachEntityInPackage(InPackageName, [this, &SavedEntities, &LeavingOwnedPackages](UE::EntityMetaData::FEntityMetaDataId Id)
		{
			const UE::EntityMetaData::FEntityRecord& Record = Store.GetRecord(Id);
			if (Record.bHasExternalChildren && !SavedEntities.Contains(Record.Path))
			{
				Store.CollectEntityPackagesInSubtree(Id, LeavingOwnedPackages);
			}
		});
	}

	const FName WorldPackageName = WorldPackage != nullptr ? UE::EntityMetaData::GetPackageIdentityName(*WorldPackage) : NAME_None;
	Store.ApplyPackage(Contents, &InOutChanges);
	if (!Owners.IsEmpty())
	{
		UE::EntityMetaData::UpdateStoreFromOwnedEntityPackages(WorldPackageName, Owners, Options, Store, &InOutChanges);
	}
	if (!StoppedOwners.IsEmpty())
	{
		// Only the packages of the entities nested under the owners that stopped can stop counting: the scan's rule is checked on those alone
		TSet<FName> OwnedPackages;
		for (const FSoftObjectPath& Owner : StoppedOwners)
		{
			Store.CollectEntityPackagesInSubtree(Store.FindEntity(Owner), OwnedPackages);
		}
		RemoveOwnedPackagesNoLongerExternal(InPackageName, OwnedPackages, InOutChanges);
	}
	// An owner saved again in another package reads its folder again when applied, as an owner the store does not hold
	if (!LeavingOwnedPackages.IsEmpty())
	{
		RemoveOwnedPackagesNoLongerExternal(InPackageName, LeavingOwnedPackages, InOutChanges);
	}
	return true;
}

void UEntityWorldMetaData::UpdateStoreForDeletedPackage(FName PackageName)
{
	// Told while the store cannot change (as UpdateStoreFromSavedPackage): applied from disk on the next tick
	QueuePackageChange(PackageName, FString(), true);
	ProcessQueuedUpdates();
}

void UEntityWorldMetaData::ApplyDeletedPackageInto(FName PackageName, UE::EntityMetaData::FEntityMetaDataChanges& InOutChanges)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(UEntityWorldMetaData::ApplyDeletedPackageInto);
	// The owners the package held that save their owned entities in their own packages leave the store with the package, and the scan reads no
	// package of an owner it does not read: their packages stop counting, as for an owner that stops saving them externally
	// (UpdateStoreFromSavedPackage)
	TSet<FName> OwnedPackages;
	Store.ForEachEntityInPackage(PackageName, [this, &OwnedPackages](UE::EntityMetaData::FEntityMetaDataId Id)
	{
		if (Store.GetRecord(Id).bHasExternalChildren)
		{
			Store.CollectEntityPackagesInSubtree(Id, OwnedPackages);
		}
	});
	Store.RemovePackage(PackageName, &InOutChanges);
	// An owner saved again in another package (moved back into its owner's package) reads its folder again when applied, as an owner the
	// store does not hold
	RemoveOwnedPackagesNoLongerExternal(PackageName, OwnedPackages, InOutChanges);
}

bool UEntityWorldMetaData::RemoveOwnedPackagesNoLongerExternal(FName InChangedPackage, TSet<FName>& InOutOwnedPackages, UE::EntityMetaData::FEntityMetaDataChanges& InOutChanges)
{
	const UPackage* WorldPackage = GetWorld() ? GetWorld()->GetPackage() : nullptr;
	InOutOwnedPackages.Remove(InChangedPackage);
	if (WorldPackage != nullptr)
	{
		InOutOwnedPackages.Remove(UE::EntityMetaData::GetPackageIdentityName(*WorldPackage));
	}
	return !InOutOwnedPackages.IsEmpty() && Store.RemoveNoLongerExternalPackages(InOutOwnedPackages, &InOutChanges) > 0;
}

void UEntityWorldMetaData::FlushPendingPackageChanges()
{
	PackageWatcher.Flush();
}

void UEntityWorldMetaData::OnPackageChanged(const UE::EntityMetaData::FPackageChange& InChange)
{
	if (InChange.IsDeleted())
	{
		// Told on the next core tick after the editor reported the deletion, with the file gone (a deletion whose file stays is reported as a file to read)
		UpdateStoreForDeletedPackage(InChange.PackageName);
	}
	else
	{
		UpdateStoreFromSavedPackage(InChange.PackageName, InChange.Filename);
	}
}

bool UEntityWorldMetaData::CanChangeStoreNow() const
{
	return !Store.IsBroadcastingChanging() && !bBroadcastingStoreChanged && !bRefreshing && !bProcessingQueuedUpdates && !UE::EntityMetaData::Generated::IsMetaDataInUse();
}

void UEntityWorldMetaData::QueuePackageChange(FName InPackageName, const FString& InFilename, bool bInDeleted)
{
	// A package already waiting for a tick is applied from disk when its turn comes, which covers this change too
	if (!QueuedUpdates.Packages.ContainsByPredicate([InPackageName](const FQueuedPackageChange& Queued) { return Queued.bFromDisk && Queued.PackageName == InPackageName; }))
	{
		QueuedUpdates.Packages.Add(FQueuedPackageChange{ InPackageName, InFilename, bInDeleted });
	}
}

bool UEntityWorldMetaData::ApplyPackageFromDiskInto(FName InPackageName, UE::EntityMetaData::FEntityMetaDataChanges& InOutChanges)
{
	FString Filename;
	UPackage::WaitForAsyncFileWrites();
	if (FPackageName::DoesPackageExist(InPackageName.ToString(), &Filename))
	{
		return ApplySavedPackageInto(InPackageName, Filename, InOutChanges);
	}
	ApplyDeletedPackageInto(InPackageName, InOutChanges);
	return true;
}

bool UEntityWorldMetaData::ApplyQueuedPackageChangeInto(const FQueuedPackageChange& InPackage, UE::EntityMetaData::FEntityMetaDataChanges& InOutChanges)
{
	if (InPackage.bFromDisk)
	{
		return ApplyPackageFromDiskInto(InPackage.PackageName, InOutChanges);
	}
	if (InPackage.bDeleted)
	{
		ApplyDeletedPackageInto(InPackage.PackageName, InOutChanges);
		return true;
	}
	return ApplySavedPackageInto(InPackage.PackageName, InPackage.Filename, InOutChanges);
}

void UEntityWorldMetaData::ScheduleQueuedUpdates()
{
	if (!QueuedUpdatesTickHandle.IsValid())
	{
		QueuedUpdatesTickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &UEntityWorldMetaData::TickQueuedUpdates));
	}
}

bool UEntityWorldMetaData::TickQueuedUpdates(float InDeltaTime)
{
	if (QueuedUpdates.IsEmpty() && !bCheckComposeInputsOnNextTick)
	{
		QueuedUpdatesTickHandle.Reset();
		return false;
	}
	// Stays added while the store cannot change, by returning true: the core ticker runs it again at its next run, never in the same one. A
	// ticker added again from here would run in the same FTSTicker::Tick, which runs the tickers added during the tick, and would retry at
	// once, forever, while the store cannot change for the whole tick (a test pumping the core ticker from inside a use scope or a store
	// broadcast)
	if (!CanChangeStoreNow())
	{
		return true;
	}
	// The handle is dropped first: returning false removes the ticker, and what is queued while the updates are applied adds a new one
	QueuedUpdatesTickHandle.Reset();
	QueuedUpdates.bCheckComposeInputs |= bCheckComposeInputsOnNextTick;
	bCheckComposeInputsOnNextTick = false;
	ProcessQueuedUpdates();
	return false;
}

void UEntityWorldMetaData::ProcessQueuedUpdates()
{
	if (QueuedUpdates.IsEmpty())
	{
		return;
	}
	// Checked once for all the updates: while the store cannot take them, all of them wait for the core ticker (TickQueuedUpdates)
	if (!CanChangeStoreNow())
	{
		// What a save reported is valid only while its end is reported, and the file holds the same; a deletion is told once its file is
		// final, which it still is on the tick: a package that waits is applied from what is on disk when its turn comes
		for (FQueuedPackageChange& Package : QueuedUpdates.Packages)
		{
			Package.bFromDisk = true;
		}
		UE_LOGF(LogEntityMetaData, Verbose, "The store of '%ls' cannot change now (a broadcast of its changes, a rebuild, or entity metadata in use): its queued updates wait for the next tick", *GetNameSafe(GetWorld()));
		ScheduleQueuedUpdates();
		return;
	}
	// Taken out first, and the store closed to other changes while they are applied (bProcessingQueuedUpdates): what is queued meanwhile (a save
	// from an OnStoreChanging listener, a class drop at the end of a use scope the reads or the compose open) waits for the next tick
	TGuardValue<bool> ProcessingGuard(bProcessingQueuedUpdates, true);
	FQueuedStoreUpdates Updates = MoveTemp(QueuedUpdates);
	QueuedUpdates.Reset();
	if (Updates.bRebuild)
	{
		// Reads every package and composes against the class metadata as it is now, under new ids: the other updates are dropped, as the
		// rebuild covers them (the packages, the classes, the compose inputs) or they name the store from before it (the ids, the change sets)
		RebuildStore();
		return;
	}
	// The reads follow the redirects as they are now (a prefab a read caches resolves its parent class through them): synced once for the
	// reads and the compose
	const UE::EntityMetaData::Compose::Private::FComposeInputsSyncScope InputsSynced(UEntityClassMetaData::Get());
	// The sync above may throw away cached prefabs, and every world is told to compose their instances again (OnClassesInvalidated), this one
	// included. This world is in the middle of this update, so its handler could only queue those prefabs for the next tick. They are taken
	// back from the queue into this update: their instances compose now, in this update's change set, and not a second time on the next tick
	for (const FTopLevelAssetPath& ClassPath : QueuedUpdates.InvalidatedClasses)
	{
		Updates.InvalidatedClasses.AddUnique(ClassPath);
	}
	Updates.bCheckComposeInputs |= QueuedUpdates.bCheckComposeInputs;
	QueuedUpdates.InvalidatedClasses.Reset();
	QueuedUpdates.bCheckComposeInputs = false;

	// One change set for all of it, composed once and told once: the change sets already announced, the packages in the order they were
	// queued, the instances of the dropped classes and the entities queued since. The store marks the entities each update changes dirty for
	// composing, with every entity nested under them, and only those are composed again
	UE::EntityMetaData::FEntityMetaDataChanges Changes = MoveTemp(Updates.AnnouncedChanges);
	// The compose-inputs check needs nothing more than the compose: it composes nothing when nothing composing reads changed, and every entity,
	// reported Updated, when something did (ComposeStore)
	bool bCompose = !Changes.IsEmpty() || !Updates.StaleEntities.IsEmpty() || !Updates.InvalidatedClasses.IsEmpty() || Updates.bCheckComposeInputs;
	for (const FQueuedPackageChange& Package : Updates.Packages)
	{
		bCompose |= ApplyQueuedPackageChangeInto(Package, Changes);
	}
	// A drop naming no class (the generated structs dropped while the class metadata held none) marks no instance: the compose-inputs check it
	// queued composes the whole store, as the drop changed what composing reads (Generated::GetRecordReadRevision)
	if (!Updates.InvalidatedClasses.IsEmpty())
	{
		MarkInstancesOfClassesUpdated(Updates.InvalidatedClasses, Changes);
	}
	Store.MarkUpdated(Updates.StaleEntities, &Changes);
	// A change applied since the change sets and the ids were queued (a package removed) may have removed some of their ids: a change set lists
	// valid ids only (OnStoreChanged), each once per list, and an added entity in Added only
	Store.NormalizeChanges(Changes);
	if (bCompose && ComposeStore(&Changes))
	{
		NotifyStoreChanged(Changes);
	}
}

void UEntityWorldMetaData::CheckComposeInputsOnNextTick()
{
	// Told from the plugin manager or the module manager, possibly off the game thread for a module: recorded on the game thread
	if (!IsInGameThread())
	{
		AsyncTask(ENamedThreads::GameThread, [WeakThis = TWeakObjectPtr<UEntityWorldMetaData>(this)]()
		{
			if (UEntityWorldMetaData* This = WeakThis.Get())
			{
				This->CheckComposeInputsOnNextTick();
			}
		});
		return;
	}
	// Kept out of the queue until the tick (TickQueuedUpdates): an update processed before it (a save's end) must not use the check up, as the
	// mount or the load may register its redirects later in the same frame
	bCheckComposeInputsOnNextTick = true;
	ScheduleQueuedUpdates();
}

void UEntityWorldMetaData::OnWorldRenamed(UWorld* InWorld)
{
	if (InWorld == nullptr || InWorld != GetWorld())
	{
		return;
	}
	// The store still names the packages under the world's old name, and their deletions are no longer the world's: it is read again under
	// the new name, now, so that the saves the rename makes next apply to it. Example: map M renamed M2 in the content browser: M's entities
	// leave the store, and M2's saved package is applied when its save ends
	UE_LOGF(LogEntityMetaData, Verbose, "World '%ls' renamed: its entity metadata is read again", *GetNameSafe(InWorld));
	Refresh();
}

void UEntityWorldMetaData::NotifyStoreChanged(const UE::EntityMetaData::FEntityMetaDataChanges& Changes)
{
	if (Changes.IsEmpty())
	{
		return;
	}

	UE_LOGF(LogEntityMetaData, Verbose, "Entity metadata of '%ls': %d added, %d updated, %d reparented, %d removed",
		*GetNameSafe(GetWorld()), Changes.Added.Num(), Changes.Updated.Num(), Changes.Reparented.Num(), Changes.Removed.Num());

	// A change a listener asks for meanwhile is deferred to the next tick (CanChangeStoreNow), so that every listener reads Changes against
	// the store Changes describes
	TGuardValue<bool> BroadcastingGuard(bBroadcastingStoreChanged, true);
	StoreChangedEvent.Broadcast(Store, Changes);
}

void UEntityWorldMetaData::OnObjectsReplaced(const TMap<UObject*, UObject*>& ReplacementMap)
{
	UE::EntityMetaData::FEntityMetaDataChanges Changes;
	// Patched in place right away, as the replaced objects may go at the next collection
	Store.ReplaceObjectReferences(ReplacementMap, &Changes);
	if (Changes.IsEmpty())
	{
		return;
	}
	// The replacement reaches the records as stored; the folded values are copies of the records, so the records the replacement changed
	// are folded again (the store marked those records dirty for composing) and the change set announced now when the store can change, and
	// on the next tick otherwise: while something reads the store's folded values (UE::EntityMetaData::Generated::IsMetaDataInUse), inside
	// a broadcast of the store, whose listeners after the current one would get this change set before the one being broadcast, or inside a
	// rebuild, which drops it
	QueuedUpdates.AnnouncedChanges.Append(Changes);
	ProcessQueuedUpdates();
}

void UEntityWorldMetaData::OnPostReachabilityAnalysis()
{
	// Cleared now, as the objects are about to be destroyed; the entities whose composed values lost an object are composed again on the next
	// tick (TickQueuedUpdates), or with an update processed before it, never inside the collection, and announced then. Example: Truck_1, in
	// a cell not loaded, has a component Siren of a class no loaded object uses; the class is collected, Truck_1's composed Siren loses its
	// class, and Truck_1 composes again on the next tick with Siren of a class not in memory
	TArray<UE::EntityMetaData::FEntityMetaDataId> ComposeStale;
	Store.ReleaseUnreachableReferences(&ComposeStale);
	if (!ComposeStale.IsEmpty())
	{
		QueuedUpdates.StaleEntities.Append(ComposeStale);
		// Only adds a core ticker, which the garbage collector allows: no object is made, no file read, nothing broadcast
		ScheduleQueuedUpdates();
	}
}

void UEntityWorldMetaData::OnClassesInvalidated(TConstArrayView<FTopLevelAssetPath> ClassPaths)
{
	// Told while the store cannot change (a prefab saved or deleted from an OnChanging, OnStoreChanged or OnStoreRebuilt listener of the store,
	// or a drop deferred to the end of a use scope inside a Refresh): the instances are composed again on the next tick, against the class
	// metadata as it is then
	for (const FTopLevelAssetPath& ClassPath : ClassPaths)
	{
		QueuedUpdates.InvalidatedClasses.AddUnique(ClassPath);
	}
	// Also for a drop naming no class: a drop of the generated structs changes what composing reads, which only the check finds
	QueuedUpdates.bCheckComposeInputs = true;
	ProcessQueuedUpdates();
}

void UEntityWorldMetaData::MarkInstancesOfClassesUpdated(TConstArrayView<FTopLevelAssetPath> ClassPaths, UE::EntityMetaData::FEntityMetaDataChanges& InOutChanges)
{
	// The instances of the dropped classes are composed again, with every entity nested under them (MarkUpdated marks the instances dirty for
	// composing): every level an entity folds from comes from the entity's own class or an ancestor's class, and the dropped classes include
	// the ones deriving from or holding an instance of a dropped class. Composing starts from the inherited value every time and folds each
	// level's own record, kept as the scan prepared the record, onto that value, so composing simply folds against whatever the class metadata
	// now says. The map is never reread;
	// the class packages are reread, lazily, by FindOrLoad when the chain is walked again.
	TArray<UE::EntityMetaData::FEntityMetaDataId> Instances;
	UE::EntityMetaData::Read::FindInstancesOfClasses(Store, ClassPaths, Instances);
	Store.MarkUpdated(Instances, &InOutChanges);
}

bool UEntityWorldMetaData::ComposeStore(UE::EntityMetaData::FEntityMetaDataChanges* InOutChanges)
{
	// Both callers run with no metadata in use (ProcessQueuedUpdates and RebuildStore, which ProcessQueuedUpdates runs: every update waits for
	// the next tick while metadata is in use): composing frees what a reader may hold
	ensureMsgf(!UE::EntityMetaData::Generated::IsMetaDataInUse(), TEXT("UEntityWorldMetaData::ComposeStore while entity metadata is in use"));
	if (!ensureMsgf(!Store.IsBroadcastingChanging(), TEXT("UEntityWorldMetaData::ComposeStore of '%s' from an OnChanging listener of its store: refused (the change being announced has not been made yet)"), *GetNameSafe(GetWorld())))
	{
		return false;
	}
	UEntityClassMetaData* ClassMetaData = UEntityClassMetaData::Get();
	if (ClassMetaData == nullptr)
	{
		UE_CALL_ONCE([this]() { UE_LOGF(LogEntityMetaData, Warning, "Store of '%ls' composed without UEntityClassMetaData: nothing is composed (no prefab can be read).", *GetNameSafe(GetWorld())); });
	}
	// What composing reads outside the store is brought up to date before the comparison below, once for this compose and the template
	// composes it runs (inside a Refresh or a save, which synced first, nothing is done again): the cached prefabs composed under other inputs
	// are dropped there, and this compose reads them again
	const UE::EntityMetaData::Compose::Private::FComposeInputsSyncScope InputsSynced(ClassMetaData);
	// What composing reads outside the store changed since the last compose (0: never composed, a store just read, which is no change): every
	// entity composes again and may compose to another value. Announced as updating (OnStoreChanging) while every composed value is the old
	// one, and reported Updated, except the entities the change adds
	if (InOutChanges != nullptr && Store.GetComposeInputsHash() != 0 && !UE::EntityMetaData::Compose::Private::AreComposeInputsCurrent(Store))
	{
		const TSet<UE::EntityMetaData::FEntityMetaDataId> Added(InOutChanges->Added);
		TArray<UE::EntityMetaData::FEntityMetaDataId> EntitiesToUpdate;
		EntitiesToUpdate.Reserve(Store.Num());
		Store.ForEachEntity([&Added, &EntitiesToUpdate](UE::EntityMetaData::FEntityMetaDataId Id)
		{
			if (!Added.Contains(Id))
			{
				EntitiesToUpdate.Add(Id);
			}
		});
		Store.MarkUpdated(EntitiesToUpdate, InOutChanges);
	}
	UE::EntityMetaData::Compose::ComposeDirtyEntities(ClassMetaData, Store);
	return true;
}
