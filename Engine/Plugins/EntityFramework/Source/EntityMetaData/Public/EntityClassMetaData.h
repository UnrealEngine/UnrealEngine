// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/Ticker.h"
#include "Delegates/IDelegateInstance.h"
#include "EditorSubsystem.h"
#include "EntityMetaDataPackageWatcher.h"
#include "EntityMetaDataProvider.h"
#include "EntityMetaDataStore.h"
#include "Templates/UniquePtr.h"
#include "UObject/TopLevelAssetPath.h"

#include "EntityClassMetaData.generated.h"

#define UE_API ENTITYMETADATA_API

namespace UE::EntityMetaData
{
	/**
	 * What UEntityClassMetaData found in a class's package.
	 *
	 * FindOrLoad returns null for every state but WithMetaData and WithoutMetaData, so the state tells the caller why a class has no metadata.
	 */
	enum class EEntityClassPackageState : uint8
	{
		/** A prefab read with its metadata. */
		WithMetaData,

		/**
		 * A prefab whose package holds no entity record: saved before entity metadata existed, or with it off.
		 *
		 * The prefab's template tree still lists the entities the package's exports declare, but no instance can be composed against the
		 * prefab (see FEntityClassMetaData::PackageState).
		 */
		WithoutMetaData,

		/**
		 * No package file to read.
		 *
		 * 3 examples:
		 *
		 * Example 1 - a native class: NoPackageFile (the class's /Script package is built from code).
		 *
		 * Example 2 - a Verse class: NoPackageFile (the Verse compiler creates the class's package in memory).
		 *
		 * Example 3 - a prefab whose package file is not on disk: NoPackageFile (there is no file to read).
		 */
		NoPackageFile,

		/** A package file on disk that could not be read. */
		Unreadable,

		/**
		 * A readable package that holds no class default object: not a prefab package.
		 *
		 * It is also the answer for a chain of redirectors that comes back on itself (GetPackageState).
		 */
		NoClassDefaultObject,

		/**
		 * A prefab package cooked for editor.
		 *
		 * The package's metadata is not used, because loading loads the prefab class as cooked, without the compile on load that the prefab-level
		 * rules mirror (HierarchyLoadingRules::IsLoadedWithoutCompileOnLoad). The readers return Unavailable for the prefab's instances.
		 */
		CookedForEditor,

		/**
		 * A prefab package whose parent class leads back to the class itself: no class chain can be built from it.
		 *
		 * 2 examples, with two prefabs P_A and P_B:
		 *
		 * Example 1 - the package of P_A names P_A as P_A's parent: ParentChainCycle (P_A's parent is P_A itself).
		 *
		 * Example 2 - P_B derives from P_A, then P_A is consolidated into P_B without saving P_B: ParentChainCycle (P_A's package now holds
		 *   a redirector to P_B, so P_B's parent P_A leads back to P_B).
		 *
		 * Loading crashes on such a package (the super import is created again while the class itself is being created). The readers return
		 * Unavailable for the prefab's instances, as for an unreadable package, rather than walking a chain that never ends.
		 */
		ParentChainCycle,
	};

	/** Metadata of one prefab (entity class), read from the prefab package without loading it. */
	struct FEntityClassMetaData
	{
		/** The generated class, e.g. /Game/Prefabs/MyPrefab.MyPrefab_C */
		FTopLevelAssetPath ClassPath;

		/** The parent prefab class, or the native or Verse class the prefab derives from (e.g. /EntityFramework/_Verse/VNI/Entity.entity). */
		FTopLevelAssetPath ParentClassPath;

		FName PackageName;

		/**
		 * WithMetaData or WithoutMetaData only: an FEntityClassMetaData exists only for a prefab package that could be read. The other states
		 * have none (FindOrLoad returns null; GetPackageState answers them).
		 *
		 * This matters because a record holds only what its level overrides, so every value of an instance depends on its parent levels. A prefab
		 * without metadata gives an instance's overrides nothing to apply onto.
		 *
		 * Example: a prefab P_Truck saved with entity metadata off (WithoutMetaData), and Truck_1, an instance of P_Truck placed in a map M:
		 * Truck_1 is flagged EIssue::BaseUnavailable (P_Truck's values are unknown). Truck_1 is not composed onto empty
		 * templates: that result would look valid while being wrong, as loading map M builds Truck_1 with P_Truck's values.
		 */
		EEntityClassPackageState PackageState = EEntityClassPackageState::WithMetaData;

		/**
		 * The prefab's template entities: the class default object (the template root) and its descendants, read from the package
		 * structured metadata. Composed when the class is read (see UEntityClassMetaData::FindOrLoad).
		 */
		FEntityMetaDataStore Templates;
	};

}

/**
 * Editor subsystem holding editor-side metadata about entity classes (prefabs), read from their packages on disk without
 * loading them. Lives for the lifetime of the editor and is shared by all editor worlds. Only created with
 * SceneGraph.EntityMetaData.Enabled (see UE::EntityMetaData::IsEnabled).
 *
 * Entries are read on first request. Dropped:
 *   - when their package is saved or deleted, together with the cached classes deriving from them and the cached classes whose templates
 *     instance them;
 *   - all of them, when the generated structs are dropped (a Verse rebuild).
 *
 * Example: a prefab P_Truck, a prefab P_TruckLite derived from P_Truck, and a prefab P_Garage whose template holds an instance of P_Truck,
 * all three cached. Saving P_Truck drops all three (P_TruckLite and P_Garage both build on P_Truck's values).
 *
 * Reading order is part of the contract: a class's parent chain is read before the class's own template tree, and the
 * scan of a world or a prefab asks for each entity's class before reading that entity's metadata. Entity metadata can
 * therefore always be interpreted as overrides on top of fully present class metadata.
 *
 * The cache follows prefab saves and deletions, the generated structs being dropped, replaced objects and collected objects. A class or
 * property redirect registered, or the instance data object placeholder settings changed, drops every class at the next world compose or
 * world read (SyncComposeInputs). It does not follow a package file changed outside this editor's saves: classes read before such a change
 * stay as read until their package is saved or deleted in this editor.
 *
 * Game thread only, as every reader of entity metadata.
 */
UCLASS(MinimalAPI)
class UEntityClassMetaData : public UEditorSubsystem, public UE::EntityMetaData::IEntityClassMetaDataProvider
{
	GENERATED_BODY()

public:
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnClassesInvalidated, TConstArrayView<FTopLevelAssetPath>);

	/** Returns the subsystem from GEditor, or nullptr when no editor is running or the metadata is disabled. */
	static UE_API UEntityClassMetaData* Get();

	//~ Begin USubsystem interface
	UE_API virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	UE_API virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	UE_API virtual void Deinitialize() override;
	//~ End USubsystem interface

	static UE_API void AddReferencedObjects(UObject* InThis, FReferenceCollector& Collector);

	/**
	 * Metadata of a prefab class, read from its package on first request. Reads the package file; loads nothing.
	 *
	 * The parent chain and the classes of nested prefab instances are read first, in that order. The parent class the package names follows
	 * the class redirects, as the linker follows them for the super import.
	 *
	 * Class metadata returned here always has a composed template store (FEntityClassMetaData::Templates): the class's parent prefabs and the
	 * prefabs nested in its template are read, and so composed, first. Compose relies on it: FPrefabLevels::FindInheritedRecord reads a
	 * template store's composed record without composing anything.
	 *
	 * Null (GetPackageState says why) for:
	 *   - native and Verse classes;
	 *   - classes whose package is not on disk or cannot be read;
	 *   - packages that turn out not to hold a class default object;
	 *   - prefab packages cooked for editor;
	 *   - a class whose parent leads back to the class itself (EEntityClassPackageState::ParentChainCycle), warned about once.
	 *
	 * Negatives are cached too, and two cases are answered this way:
	 *   - a class requested while its own package is being read gets a provisional answer, not cached;
	 *   - in a chain of redirectors that comes back on itself, the class at which the cycle is found is cached as a negative; the other
	 *     classes of the chain reach that negative through their cached redirects.
	 *
	 * The pointer is valid while a use scope the caller holds is open (UE::EntityMetaData::FMetaDataUseScope): a drop of the class waits
	 * for the outermost scope to end. Without one, the next drop (a save of the prefab, a sync of the compose inputs) may free it.
	 */
	UE_API const UE::EntityMetaData::FEntityClassMetaData* FindOrLoad(const FTopLevelAssetPath& ClassPath);

	/**
	 * Visits the class chain of InClassPath, nearest first: InClassPath itself, then each parent class as the packages name it (FindOrLoad reads
	 * each, following redirectors). InVisitor returns false to stop.
	 *
	 * InVisitor gets each class's path and the class's metadata. The metadata is null for a class that is not a readable prefab (native, Verse,
	 * gone, unreadable, not holding a class default object, cooked for editor, part of a parent cycle); the walk ends after that class, as
	 * nothing more of the chain is known from metadata.
	 *
	 * Example: a prefab P_TruckLite derived from a prefab P_Truck, which derives from the Verse class entity: the visitor gets P_TruckLite,
	 * then P_Truck, then entity with null metadata (a Verse class has no package file), and the walk ends there.
	 *
	 * A chain that comes back to a class already visited ends with a warning. FindOrLoad caches a class whose parent leads back to the class
	 * itself as a negative, so this check only guards chains built some other way.
	 */
	UE_API void WalkClassChain(const FTopLevelAssetPath& InClassPath, TFunctionRef<bool(const FTopLevelAssetPath& Path, const UE::EntityMetaData::FEntityClassMetaData* Class)> InVisitor);

	/**
	 * What the class's package holds for entity metadata, read on first request like FindOrLoad.
	 *
	 * Follows the redirectors FindOrLoad read to the class they end at. A chain of redirectors that comes back on itself answers
	 * NoClassDefaultObject.
	 */
	UE_API UE::EntityMetaData::EEntityClassPackageState GetPackageState(const FTopLevelAssetPath& InClassPath);

	/**
	 * The parent class the package of a class cooked for editor names (EEntityClassPackageState::CookedForEditor), after the class redirects,
	 * once the class was read (FindOrLoad, GetPackageState); null for any other class. Such a class has no metadata, so WalkClassChain stops
	 * at it, but loading still needs its parent class.
	 *
	 * Example: P_Lamp saved cooked for editor, deriving from P_Base: P_Base's class path.
	 */
	UE_API FTopLevelAssetPath GetCookedForEditorParentClass(const FTopLevelAssetPath& InClassPath) const;

	//~ Begin IEntityClassMetaDataProvider interface
	UE_API virtual void EnsureClassMetaData(const FTopLevelAssetPath& ClassPath) override;
	//~ End IEntityClassMetaDataProvider interface

	/** Already read metadata, or null. */
	UE_API const UE::EntityMetaData::FEntityClassMetaData* Find(const FTopLevelAssetPath& ClassPath) const;

	/** Visits every class read so far; classes known not to be prefab classes are skipped. */
	UE_API void ForEachCachedClass(TFunctionRef<void(const UE::EntityMetaData::FEntityClassMetaData& ClassMetaData)> Visitor) const;

	/**
	 * Drops every class read from the package, and every cached class deriving from one of them, so the next request rereads
	 * them. Broadcasts OnClassesInvalidated with the dropped classes.
	 *
	 * The cached classes whose templates hold an instance of a dropped class are dropped too (ContainingClasses).
	 *
	 * While entity metadata is in use (UE::EntityMetaData::Generated::IsMetaDataInUse), the drop waits until the outermost use scope ends,
	 * and is then done for every package invalidated until then.
	 */
	UE_API void InvalidatePackage(FName PackageName);

	/** InvalidatePackage for several packages at once, broadcasting OnClassesInvalidated once with every class dropped. */
	UE_API void InvalidatePackages(TConstArrayView<FName> InPackageNames);

	/**
	 * Brings what composing reads outside the stores up to date (the redirects mirrored onto the generated structs,
	 * UE::EntityMetaData::Generated::RefreshMirroredPropertyRedirects) and returns its hash (Compose::Private::GetComposeInputsHash).
	 *
	 * Each cached class's template store keeps the hash it was composed under, compared on every sync: when a cached class was composed under
	 * another hash, every class is dropped (DropAllClasses) and read again on its next request. Compared on every sync, not only when the hash
	 * changed since the last one, because a class read outside a sync (a reader asking for a class not cached yet) is composed under the
	 * inputs of that moment, which can change back before the next sync. Example: a plugin mounted after P_Truck was read registers a
	 * property redirect Speed -> Velocity on vehicle_component; the next sync drops P_Truck, and the compose that follows reads P_Truck again
	 * with Velocity.
	 *
	 * The drop is broadcast (OnClassesInvalidated), as every drop is: a world that composed against the dropped classes composes their
	 * instances again, and a later save of one of those prefabs, which the drop forgot, reaches no world any more. The world that syncs is
	 * told inside its own update, which takes the dropped classes into the update it is running (UEntityWorldMetaData::ProcessQueuedUpdates)
	 * or reads every package again anyway (UEntityWorldMetaData::RebuildStore).
	 *
	 * The refresh is called by hand because the engine sends no notification when a redirect is added or removed in the editor. Called with no
	 * metadata in use, through Compose::Private::FComposeInputsSyncScope, by the world entry points (UEntityWorldMetaData::RebuildStore,
	 * UEntityWorldMetaData::ProcessQueuedUpdates, UEntityWorldMetaData::ComposeStore).
	 */
	UE_API uint32 SyncComposeInputs();

	/**
	 * Changes whenever cached classes are dropped (InvalidatePackages dropping anything, Reset, hence the generated structs dropped).
	 *
	 * This is because a class metadata pointer or a template store reference taken under another generation may point at freed memory. A
	 * class read checks that no class was dropped while it ran (IsGenerationUnchanged). A reader that keeps what it read from the class
	 * metadata across calls tells from a changed generation that classes were dropped since it read them. No reader keeps a class pointer
	 * across calls: each call makes the entity's inheritance chain again.
	 */
	uint32 GetGeneration() const
	{
		return Generation;
	}

	/**
	 * Broadcast when cached classes are dropped: the metadata of the dropped classes' instances may no longer hold. A save of a cached
	 * prefab is the common case (the save drops the prefab's class).
	 *
	 * Internal: the worlds compose again on the broadcast (UEntityWorldMetaData). Consumers follow UEntityWorldMetaData::OnStoreChanged instead.
	 */
	FOnClassesInvalidated& OnClassesInvalidated()
	{
		return ClassesInvalidatedEvent;
	}

	/** Whether the package watcher notifies a change now: the subsystem must not be removed then (its watcher would be stopped while it notifies). */
	bool IsNotifyingPackageChanges() const
	{
		return PackageWatcher.IsNotifying();
	}

	/**
	 * Drops every cached class.
	 *
	 * Called by DropAllClasses (the generated-structs handler, which runs deferred, and SyncComposeInputs) and on Deinitialize. Never while
	 * entity metadata is in use (ensured).
	 */
	UE_API void Reset();

private:
	/**
	 * Patches the template records that reference a replaced object, then drops the classes whose records changed (InvalidatePackages): a
	 * cached template store is composed once, when its class is read, so the composed values would keep the replaced objects.
	 */
	void OnObjectsReplaced(const TMap<UObject*, UObject*>& ReplacementMap);

	/**
	 * Clears the template metadata's references to the objects about to be destroyed, then drops on the next tick the classes whose composed
	 * values lost one (InvalidatePackagesOnNextTick): never inside the collection.
	 */
	void OnPostReachabilityAnalysis();

	/**
	 * InvalidatePackages on the next core tick, for a caller that may not drop classes now (the garbage collector: the drop broadcasts, and the
	 * worlds would compose and read files during the collection). The packages asked for until then are invalidated together.
	 */
	void InvalidatePackagesOnNextTick(TConstArrayView<FName> InPackageNames);

	/**
	 * The cached packages a package changed on disk affects, into OutCachedPackages: the changed package itself when cached, and every cached
	 * package whose folder holds the changed package. Empty when no cached package is concerned. Nothing is invalidated here: the caller
	 * drops the classes of those packages later (InvalidatePackages).
	 *
	 * Example: a cached prefab P_Truck in package /Game/Prefabs/P_Truck, whose template entity Cab is saved in its own package
	 * /Game/Prefabs/P_Truck/Cab, and Cab's package is saved: /Game/Prefabs/P_Truck (Cab's package is in P_Truck's folder). Every cached
	 * folder on the way up counts, not only the nearest: another prefab can be saved at the path of one of P_Truck's folders (a prefab
	 * /Game/Prefabs/P_Truck/Body next to P_Truck's template entity Body), and a package saved under that folder may then be P_Truck's.
	 */
	void FindCachedPackagesAffectedBy(FName InChangedPackageName, TArray<FName, TInlineAllocator<2>>& OutCachedPackages) const;

	/**
	 * Whether no class was dropped (GetGeneration) since InGenerationAtRead, taken when InClassPath's read started; ensures otherwise, naming
	 * the InStep (read, composed) the drop came in.
	 */
	bool IsGenerationUnchanged(uint32 InGenerationAtRead, const FTopLevelAssetPath& InClassPath, const TCHAR* InStep) const;

	/**
	 * InClassPath followed through the redirectors read so far (RedirectedClasses) to the class path they end at; InClassPath with bOutCycle
	 * set when they come back on themselves.
	 */
	FTopLevelAssetPath FollowReadRedirects(const FTopLevelAssetPath& InClassPath, bool& bOutCycle) const;

	/** Whether InParentClassPath, followed through the redirects read so far, leads back to InClassPath or to a class being read. */
	bool LeadsBackToClassBeingRead(const FTopLevelAssetPath& InClassPath, const FTopLevelAssetPath& InParentClassPath) const;

	/**
	 * Drops every cached class (Reset), to be read and composed again on its next request; OnClassesInvalidated tells whoever composed against
	 * them, with the old paths of the renamed or moved prefabs read so far (RedirectedClasses), by which instances saved before the rename
	 * name them.
	 *
	 * Called when what composing reads changed for every class:
	 *   - the generated structs were reset: composed templates hold values of the generated record types (UE::EntityMetaData::Generated),
	 *     which a Verse rebuild drops when it reinstances their classes;
	 *   - a cached class was composed under other compose inputs (SyncComposeInputs).
	 */
	void DropAllClasses();

	/**
	 * Every class FindOrLoad was asked for and answered, by class path.
	 *
	 * A non-null value is a prefab read from its package. A null value is a cached negative: the class has no usable prefab metadata
	 * (PackageStates says why), and is kept so that the next request does not read the package again.
	 */
	TMap<FTopLevelAssetPath, TUniquePtr<UE::EntityMetaData::FEntityClassMetaData>> Classes;
	/**
	 * Kept with Classes for the cached negatives only: why a requested class is not a readable prefab.
	 *
	 * A prefab's state is its FEntityClassMetaData::PackageState.
	 */
	TMap<FTopLevelAssetPath, UE::EntityMetaData::EEntityClassPackageState> PackageStates;
	/** Every package a cached class was read from, its external entity packages included, to the class. */
	TMultiMap<FName, FTopLevelAssetPath> ClassesByPackage;

	/** Classes renamed or moved, by the path the redirector left in the old package names, to the class's current path. */
	TMap<FTopLevelAssetPath, FTopLevelAssetPath> RedirectedClasses;
	/** Redirected classes whose chain of redirectors leads back to them: a cached negative, kept and forgotten with RedirectedClasses. */
	TSet<FTopLevelAssetPath> RedirectCycleClasses;
	/** Parent class to the cached classes deriving directly from it. */
	TMultiMap<FTopLevelAssetPath, FTopLevelAssetPath> DerivedClasses;
	/**
	 * Class to the cached classes whose templates hold an instance of it.
	 *
	 * This is because a containing prefab's template store holds the nested prefab's values folded in, so the containing prefab goes stale
	 * with the nested prefab, like a derived class with its parent.
	 *
	 * Example: a prefab P_Truck, and a prefab P_Garage whose template holds GarageTruck, an instance of P_Truck: the entry P_Truck -> P_Garage
	 * (saving P_Truck drops P_Garage too).
	 */
	TMultiMap<FTopLevelAssetPath, FTopLevelAssetPath> ContainingClasses;
	/**
	 * Packages of every cached class, negatives included: the ones whose save or delete invalidates something. It can also hold the packages
	 * of classes dropped because they depend on another package's class (InvalidatePackages removes only the packages it is given), until the
	 * class is read again or Reset: a save or delete of one of those invalidates nothing.
	 */
	TSet<FName> CachedPackages;
	/** The parent class of each class cooked for editor read so far (GetCookedForEditorParentClass), which Classes holds as a negative. */
	TMap<FTopLevelAssetPath, FTopLevelAssetPath> CookedForEditorParentClasses;
	/** Classes whose package is being read; a request for one of them is a cycle and is ignored. */
	TSet<FTopLevelAssetPath> ClassesBeingRead;
	/**
	 * Classes being read that were requested again while their package was read: warned about once their read ends, as a parent cycle when
	 * their parent leads back to them, otherwise as a template tree that instances the class itself.
	 */
	TSet<FTopLevelAssetPath> ClassesRequestedWhileRead;
	/**
	 * Packages the watcher reported in the changes being notified (its handler fills it), invalidated together at the end of changes, by the
	 * watcher's end-of-changes callback (InvalidatePackages).
	 */
	TSet<FName> PackagesToInvalidateAtEndOfChanges;
	/**
	 * Packages InvalidatePackages was asked for while entity metadata was in use (UE::EntityMetaData::Generated::IsMetaDataInUse: a read may
	 * still hold pointers to the cached classes). Invalidated when the outermost UE::EntityMetaData::FMetaDataUseScope ends.
	 */
	TSet<FName> PackagesToInvalidateAtEndOfUseScope;
	/** Packages InvalidatePackagesOnNextTick was asked for, invalidated together on the tick of InvalidateTickHandle. */
	TSet<FName> PackagesToInvalidateOnNextTick;
	FTSTicker::FDelegateHandle InvalidateTickHandle;
	/** See GetGeneration. */
	uint32 Generation = 0;
	UE::EntityMetaData::FPackageWatcher PackageWatcher;
	FDelegateHandle ObjectsReplacedHandle;
	FDelegateHandle PostReachabilityAnalysisHandle;
	FOnClassesInvalidated ClassesInvalidatedEvent;
};

#undef UE_API
