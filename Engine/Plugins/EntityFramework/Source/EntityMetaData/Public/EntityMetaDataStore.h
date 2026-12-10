// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/ContainerAllocationPolicies.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Delegates/Delegate.h"
#include "MetaData/EntityMetaDataIssue.h"
#include "MetaData/Record/EntityMetaDataRecord.h"
#include "Misc/EnumClassFlags.h"
#include "StructUtils/InstancedStruct.h"
#include "Templates/Function.h"
#include "UObject/Class.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectPtr.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/TopLevelAssetPath.h"

#define UE_API ENTITYMETADATA_API

class FReferenceCollector;
class UObject;

namespace UE::EntityMetaData
{
	/** The names of the flags set in a value, or "None"; for logs and tooling. */
	UE_API FString LexToString(EIssue InIssues);

	/**
	 * The issues a package read decides, as opposed to the ones composing decides: they are facts about the file, carried
	 * by FPackageEntity::Issues and replaced whenever the package is applied again.
	 */
	inline constexpr EIssue ScanTimeIssues = EIssue::DuplicateMetadata | EIssue::MetaDataUnreadable;

	/**
	 * Stable handle to an entity of an FEntityMetaDataStore. It stays valid across updates of other packages and is
	 * invalidated when the entity is removed: a later entity reusing the same slot gets a different serial.
	 *
	 * Valid only for the store object that gave it: another store object (a reopened world's, a rebuilt class template store) numbers its
	 * records from the start again, so the same id can pass FEntityMetaDataStore::IsValid there and name another entity. Keep the entity's
	 * path to find it again in another store.
	 */
	struct FEntityMetaDataId
	{
		int32 Index = INDEX_NONE;
		uint32 Serial = 0;

		bool IsSet() const
		{
			return Index != INDEX_NONE;
		}

		bool operator==(const FEntityMetaDataId& Other) const = default;

		friend uint32 GetTypeHash(const FEntityMetaDataId& Id)
		{
			return HashCombineFast(::GetTypeHash(Id.Index), ::GetTypeHash(Id.Serial));
		}
	};

	/** Locates one metadata struct: which pool (struct type) and which element in it. Elements move when others are removed. */
	struct FMetadataRef
	{
		uint16 Pool = 0;
		uint32 Index = 0;
	};

	/**
	 * One entity known from package headers. Tree links are record slots in the store (INDEX_NONE when absent); the parent
	 * is the nearest ancestor along the outer chain that is itself an entity of the store.
	 */
	struct FEntityRecord
	{
		/** Full object path, e.g. /Game/Maps/MyMap.MyMap:PersistentLevel.LevelEntity.LevelEntity. */
		FSoftObjectPath Path;

		/** Leaf object name. */
		FName Name;

		int32 Parent = INDEX_NONE;
		int32 FirstChild = INDEX_NONE;
		int32 LastChild = INDEX_NONE;
		int32 PrevSibling = INDEX_NONE;
		int32 NextSibling = INDEX_NONE;

		/** 0 for a free slot. */
		uint32 Serial = 0;

		static constexpr uint32 NoPackage = MAX_uint32;

		/** Into the store's package table: the package that saves this entity, which owns the record. */
		uint32 PackageIndex = NoPackage;

		/** Into the store's class table; 0 is "unknown". */
		uint32 ClassIndex = 0;

		TArray<FMetadataRef, TInlineAllocator<5>> Metadata;

		/** Saved in its own package, outered to an entity in another package. */
		uint8 bExternalPackage : 1 = false;

		/** Owns externally saved children (RF_HasDynamicImports on its export). */
		uint8 bHasExternalChildren : 1 = false;

		/**
		 * Loading creates this entity under another name: a class redirect with value changes renames the export (FPackageEntity::bRenamedOnLoad).
		 * Set on the renamed entity only: composing reads it, and every entity the store holds inside it, NotRepresentable.
		 */
		uint8 bRenamedOnLoad : 1 = false;

		/**
		 * The entity's package could not be read again after a save: the record, class and parent are the ones read before
		 * (FEntityMetaDataStore::MarkContentsStale). Cleared when the package is read again (ApplyPackage), or with the record.
		 */
		uint8 bStaleContents : 1 = false;

		/**
		 * What composing decided for this entity (its composed record and its compose-time issues) may no longer hold.
		 *
		 * The entity is composed again by the next ComposeDirtyEntities. Every descendant of a dirty record is dirty too; see
		 * FEntityMetaDataStore::MarkComposeDirtySlot.
		 */
		uint8 bComposeDirty : 1 = false;

		/** Everything found wrong with this entity's metadata; see EIssue. */
		EIssue Issues = EIssue::None;
	};

	/**
	 * Dense storage for every metadata struct of one struct type across all entities: one allocation, elements back to back.
	 * Elements are constructed and destroyed through the UScriptStruct and relocated bitwise on growth and removal, like
	 * TArray does. Removal swaps the last element into the hole; Owners tells which record's ref must follow it.
	 */
	struct FMetadataPool
	{
		TObjectPtr<UScriptStruct> Struct;
		TArray<uint8, TAlignedHeapAllocator<16>> Storage;
		/** Record slot owning each element, parallel to the elements. */
		TArray<int32> Owners;
		int32 Count = 0;

		/**
		 * The type of the composed values (FEntityMetaDataComposedRecord for the record pool, UE::EntityMetaData::Read::FindComposedStruct); null
		 * for a pool of a whole-value struct (the composed value of a whole-value struct is the nearest level that has it).
		 */
		TObjectPtr<UScriptStruct> ComposedStruct;

		/**
		 * The composed value of each element, parallel to them: the element composed over the value its entity inherits, written by
		 * ComposeDirtyEntities, a ComposedStruct value. Only in a pool with a ComposedStruct; empty in the pool of a whole-value struct, whose
		 * elements are their own composed values.
		 *
		 * The composed value is not written over the element, because the element stays what its own level wrote, decoded and prepared once by
		 * the scan. That makes composing again after a prefab is saved cheap: composing starts from the elements again, and nothing is read or
		 * decoded but the saved prefab. A composed value cannot be split back into the level's own part and the inherited part; writing over the
		 * element would leave only two ways back to the level's own part:
		 *   - keeping the element's payload bytes and decoding them again on every compose;
		 *   - reading the package again.
		 *
		 * Who reads what:
		 *   - questions about the level itself (what the level removed, whether the level created the entity): the element
		 *     (FEntityMetaDataStore::GetMetadata);
		 *   - the entity's value: ComposedStorage (FEntityMetaDataStore::GetComposedMetaData).
		 *
		 * Example: a prefab P_Truck whose template root has the components Body and Headlight, and Truck_1, an instance of P_Truck in a map
		 * M that turns Body's CastShadow off and deletes Headlight. Truck_1's record element holds only those two changes. Truck_1's composed
		 * value holds P_Truck's Body with CastShadow off, and no Headlight (the two changes folded over P_Truck's values).
		 *
		 * Either empty (NumComposed 0) or one value per element: the first compose sizes ComposedStorage to Count; from then on ComposedStorage
		 * follows the elements through AddDefaulted, RemoveAtSwap and Reset, so a composed value always sits at its element's index. Values
		 * are constructed, destroyed and relocated through ComposedStruct, as Storage's through Struct.
		 *
		 * A pool emptied by RemoveAtSwap or Reset is empty here too (NumComposed 0): the elements added to it afterwards have no composed value
		 * (GetComposed returns null) until the next compose sizes ComposedStorage again.
		 */
		TArray<uint8, TAlignedHeapAllocator<16>> ComposedStorage;
		int32 NumComposed = 0;

		/** Whether the pool was composed: NumComposed is either 0 or Count, so a composed pool holds a composed value for every element. */
		bool HasComposedValues() const
		{
			return NumComposed > 0;
		}

		FMetadataPool() = default;
		UE_API explicit FMetadataPool(UScriptStruct* InStruct);
		FMetadataPool(const FMetadataPool&) = delete;
		FMetadataPool& operator=(const FMetadataPool&) = delete;
		UE_API FMetadataPool(FMetadataPool&& Other);
		UE_API FMetadataPool& operator=(FMetadataPool&& Other);
		UE_API ~FMetadataPool();

		UE_API void* Get(int32 Index);
		UE_API const void* Get(int32 Index) const;

		/** Appends a default-constructed element owned by the given record slot and returns it. */
		UE_API void* AddDefaulted(int32 Owner);

		/**
		 * Destroys the element and moves the last element into its place. Returns the previous index of the moved element,
		 * or INDEX_NONE when the removed element was the last one.
		 */
		UE_API int32 RemoveAtSwap(int32 Index);

		/** Destroys every element. */
		UE_API void Reset();

		/**
		 * An element's composed value, a ComposedStruct value. See ComposedStorage.
		 *
		 * It returns something else in two cases:
		 *   - the element itself in the pool of a whole-value struct (no ComposedStruct: the composed value of a whole-value struct is the
		 *     nearest level that has it, the element's own level);
		 *   - null in a pool with a ComposedStruct before the pool's first compose (NumComposed 0): never the element, which is another type.
		 *
		 * Valid until the next change to this pool.
		 */
		UE_API const void* GetComposed(int32 InIndex) const;
		UE_API void* GetComposed(int32 InIndex);

		/**
		 * Where an element's composed value is written, sizing ComposedStorage to Count first when it is empty. See ComposedStorage. Only in a
		 * pool with a ComposedStruct.
		 */
		UE_API void* GetMutableComposed(int32 InIndex);

		/**
		 * The element at InIndex as a saved record. Null, with an ensure, when the pool does not hold saved records (Struct is not
		 * FEntityMetaDataSavedRecord). The only cast of an element to a saved record.
		 */
		UE_API const FEntityMetaDataSavedRecord* GetSavedRecord(int32 InIndex) const;

		/**
		 * The composed value at InIndex as a composed record: null before the pool's first compose (see GetComposed), and null, with an ensure,
		 * when the pool's composed values are not composed records (ComposedStruct is not FEntityMetaDataComposedRecord; the saved Struct is
		 * never checked instead). The only cast of a composed value to a composed record, with GetMutableComposedRecord.
		 */
		UE_API const FEntityMetaDataComposedRecord* GetComposedRecord(int32 InIndex) const;

		/** Where the composed record at InIndex is written (GetMutableComposed); checks that ComposedStruct is FEntityMetaDataComposedRecord. */
		UE_API FEntityMetaDataComposedRecord& GetMutableComposedRecord(int32 InIndex);
	};

	/** One metadata struct of an entity as read from a package, before it goes into the store's pools. */
	struct FPackageMetadataStruct
	{
		FInstancedStruct Value;

		/** Object references the payload stored but that were not in memory when read. */
		TArray<FSoftObjectPath> UnresolvedObjectPaths;
	};

	/** One entity saved by a package. */
	struct FPackageEntity
	{
		FSoftObjectPath Path;
		FTopLevelAssetPath ClassPath;
		TArray<FPackageMetadataStruct> Metadata;
		bool bExternalPackage = false;
		bool bHasExternalChildren = false;

		/**
		 * Loading creates this entity under another name than the one it was saved with: a class redirect with value changes renames the
		 * export (HierarchyLoadingRules::GetEntityClassOnLoad). Set by the scan on the renamed entity only, not on the entities inside it.
		 */
		bool bRenamedOnLoad = false;

		/**
		 * The class of each object the package saves below this entity, up to the next entity, by path relative to this entity (see
		 * FEntityMetaDataRecordDecoded::ExportClasses): the classes the export table of the package's file names.
		 *
		 * Given to the entity's record, which holds none of its own once read back.
		 *
		 * Example: an entity Truck_1 with a mesh component Body, and TanWrapper_0, a material wrapper object saved under Body: "Body" -> the
		 * mesh component class, "Body.TanWrapper_0" -> the wrapper's material class.
		 */
		FEntityMetaDataExportClasses ExportClasses;

		/** The scan-time issues reading the package found for this entity (ScanTimeIssues); applied to the entity's record. */
		EIssue Issues = EIssue::None;
	};

	/**
	 * A child entity an entity removed while the removing entity saves its owned entities in their own packages (one file per entity): a
	 * removal placeholder.
	 *
	 * It is a separate record because the engine records such a removal in a placeholder package of its own, next to the children's packages
	 * (UOverrideRemovePlaceholder, FExternalObjectsOverrideHelper::CreateExternalRemoveObjectPackage), without touching the owner's package.
	 * So the owner's record does not list the removal (FEntityMetaDataStore::FindOwnRemovedEntities reads none from such an owner's record).
	 *
	 * Example: Truck_1, an instance of a prefab P_Truck whose template has a child entity Trailer, saves its children in their own packages
	 * and deletes Trailer: a placeholder package with Owner Truck_1, RemovedPath Default__P_Truck_C.Trailer (Trailer's archetype under
	 * P_Truck's class default object).
	 *
	 * The removed child's name is not kept: the last object name of RemovedPath gives it (Trailer).
	 */
	struct FEntityRemovalPlaceholder
	{
		/** The entity that removed the child. */
		FSoftObjectPath Owner;

		/**
		 * The removed child's archetype as the placeholder names it (the placeholder's OverrideRemoved asset registry tag) when the owner was
		 * saved: in a world store, the child's counterpart template entity under the class default object of the outermost prefab instance root
		 * around the owner (Example: Default__P_Truck_C.Cab.Seat for a Seat removed by Truck_1.Cab, Truck_1 an instance of a prefab P_Truck); in
		 * a prefab's template store, see HierarchyLoadingRules::GetInheritedChildArchetypePath.
		 *
		 * The path is stored because loading removes the inherited child whose archetype is the object at this path
		 * (FExternalObjectsOverrideHelper::ApplyTo), not the child of that name.
		 */
		FSoftObjectPath RemovedPath;
	};

	/** Every entity one package saves, as read from its header; the unit of update of an FEntityMetaDataStore. */
	struct FPackageContents
	{
		FName PackageName;
		TArray<FPackageEntity> Entities;

		/** Child entities removed by entities of other packages, which this package records as a removal placeholder. */
		TArray<FEntityRemovalPlaceholder> RemovalPlaceholders;

		/**
		 * Whether the contents were gathered from the package's live objects rather than read from its file. Always false today: every
		 * package's contents are read from its file (ReadPackageContents). FEntityMetaDataStore::WasPackageGatheredLive and the metadata
		 * viewer still read it.
		 * @todo_sg_metadata remove bGatheredLive, FEntityMetaDataStore::LivePackages and WasPackageGatheredLive together with their readers
		 * (the metadata viewer's tree and event log, the store dump)
		 */
		bool bGatheredLive = false;

		/** The file holds an object redirector, as a renamed or moved entity leaves under its old package name. */
		bool bHasRedirector = false;
	};

	/** What an update did to a store. Ids in Added, Updated and Reparented are valid in the store; ids in Removed are not. */
	struct FEntityMetaDataChanges
	{
		TArray<FEntityMetaDataId> Added;

		/**
		 * Class, flags or metadata changed, or what the entity builds on (its class metadata).
		 *
		 * A changed local transform moves the whole subtree. A compose after an update recomposes the subtrees of the ids in Added, Updated
		 * and Reparented (FEntityMetaDataStore::MarkComposeDirtySlot).
		 */
		TArray<FEntityMetaDataId> Updated;

		/** Attached to another parent: the world transforms of the subtree changed. */
		TArray<FEntityMetaDataId> Reparented;

		TArray<FEntityMetaDataId> Removed;

		bool IsEmpty() const
		{
			return Added.IsEmpty() && Updated.IsEmpty() && Reparented.IsEmpty() && Removed.IsEmpty();
		}

		void Reset()
		{
			Added.Reset();
			Updated.Reset();
			Reparented.Reset();
			Removed.Reset();
		}

		/** Adds the ids of InOther to these lists, list by list, duplicates included: the caller lists each id once before reporting the set. */
		void Append(const FEntityMetaDataChanges& InOther)
		{
			Added.Append(InOther.Added);
			Updated.Append(InOther.Updated);
			Reparented.Append(InOther.Reparented);
			Removed.Append(InOther.Removed);
		}
	};

	/**
	 * What an update is about to do, announced before any record changes so listeners can still read the old values (bounds
	 * in a spatial hash, world transforms). Ids are valid in the store when announced.
	 */
	struct FEntityMetaDataPendingChanges
	{
		/** Class, flags or metadata are about to change. */
		TArray<FEntityMetaDataId> Updating;

		/** About to be attached to another parent: the world transforms of the subtree will change. */
		TArray<FEntityMetaDataId> Reparenting;

		TArray<FEntityMetaDataId> Removing;

		bool IsEmpty() const
		{
			return Updating.IsEmpty() && Reparenting.IsEmpty() && Removing.IsEmpty();
		}
	};

	/**
	 * Entity metadata read from package headers without loading the packages, kept up to date one package at a time: every
	 * record is owned by the package that saves it, and ApplyPackage replaces what a package owns with what it now saves.
	 * An entity whose parent is not in the store hangs under its nearest ancestor that is, or is a root when none is, until its parent
	 * arrives. In a world's store (UEntityWorldMetaData) a record whose parent entity is missing lasts only within one update: a package
	 * other than the world package is applied only while the parent of one of its entities saves its owned entities in their own packages
	 * (IsExternalEntityPackage, IsExternalOwner), and the packages whose owner left the store are removed in the same update
	 * (UEntityWorldMetaData::RemoveOwnedPackagesNoLongerExternal). A hand-made store keeps such a record until its parent arrives. Records
	 * live in slots addressed by FEntityMetaDataId; metadata lives in one dense pool per struct type.
	 *
	 * Built by the EntityMetaData package scan; owned by UEntityWorldMetaData (and per class by UEntityClassMetaData).
	 */
	class FEntityMetaDataStore
	{
	public:
		DECLARE_MULTICAST_DELEGATE_TwoParams(FOnChanging, const FEntityMetaDataStore&, const FEntityMetaDataPendingChanges&);

		UE_API FEntityMetaDataStore();
		FEntityMetaDataStore(const FEntityMetaDataStore&) = delete;
		FEntityMetaDataStore& operator=(const FEntityMetaDataStore&) = delete;

		/** Object path of the outer of Path, or an empty path for a top-level asset: how the store walks entity paths to their parents. */
		UE_API static FSoftObjectPath GetOuterPath(const FSoftObjectPath& Path);

		/**
		 * Object path of the object named ChildName directly inside the object at Path: the reverse of GetOuterPath. Path is not empty.
		 *
		 * Example: for the path of Truck_1 and the name Cab, the path of Truck_1.Cab; GetOuterPath of that path is Truck_1's again.
		 */
		UE_API static FSoftObjectPath MakeChildPath(const FSoftObjectPath& Path, FName ChildName);

		/**
		 * Last name of an object path, as the store names a record (FEntityRecord::Name): the object's own name for an object inside an
		 * asset, the asset name for a top-level asset.
		 *
		 * Example: Cab for the path of Truck_1.Cab.
		 */
		UE_API static FName GetLeafName(const FSoftObjectPath& Path);

		/**
		 * Replaces the records the package owns with the entities it now saves: matching paths are updated in place, new
		 * ones added, the others removed. An entity another package owned moves to this one. Children of a removed entity
		 * that other packages own are attached to its parent.
		 */
		UE_API void ApplyPackage(const FPackageContents& Contents, FEntityMetaDataChanges* OutChanges = nullptr);

		/**
		 * Removes every record the package owns, and the removal placeholders the package holds (the placeholders' owners are reported as
		 * updated).
		 *
		 * Everything RemovePackage changes is announced through OnChanging first, in one broadcast, as ApplyPackage does.
		 */
		UE_API void RemovePackage(FName PackageName, FEntityMetaDataChanges* OutChanges = nullptr);

		/**
		 * Applies an object replacement map (Blueprint reinstancing, asset reload) to the object references the metadata
		 * holds. Records whose metadata referenced a replaced object are reported as updated. References are those of the
		 * reflected properties of the metadata structs (see UStruct::Visit): hard, weak and soft pointers and interfaces.
		 *
		 * The composed values (FMetadataPool::ComposedStorage) are not replaced: the records reported as updated are dirty for composing
		 * (MarkComposeDirtySlot), and composing them again rebuilds their composed values. The records whose composed values reference a
		 * replaced object by hard or weak pointer (ComposedReferencersByObject) are reported as updated and dirty for composing as well, their
		 * saved values unchanged: a component class that no saved value names, for example.
		 */
		UE_API void ReplaceObjectReferences(const TMap<UObject*, UObject*>& ReplacementMap, FEntityMetaDataChanges* OutChanges = nullptr);

		/**
		 * Reports records as updated without changing them, e.g. when the class metadata they build on changed. Announced
		 * through OnChanging like any update.
		 */
		UE_API void MarkUpdated(TConstArrayView<FEntityMetaDataId> Ids, FEntityMetaDataChanges* OutChanges = nullptr);

		/**
		 * Cleans InOutChanges as the store cleans every change set it fills: an entity added and removed since is dropped, and each entity is
		 * listed once, in the list that describes it best (Private::NormalizeChanges). For a caller that merges change sets gathered at
		 * different times, whose ids a later change may have removed.
		 */
		void NormalizeChanges(FEntityMetaDataChanges& InOutChanges) const;

		/** Marks every entity dirty for composing: the next compose recomposes the whole store (a full compose). */
		UE_API void MarkAllComposeDirty();

		bool IsComposeDirty(FEntityMetaDataId InId) const
		{
			return IsValid(InId) && Records[InId.Index].bComposeDirty;
		}

		/** Called by composing once it has composed the entity again. The entity's dirty ancestors are composed first, so the subtree rule holds. */
		UE_API void ClearComposeDirty(FEntityMetaDataId InId);

		/** Number of entities dirty for composing. */
		int32 NumComposeDirty() const
		{
			return NumComposeDirtyEntities;
		}

		/**
		 * A key of what the store's last compose read besides the store and the class metadata (the record rules, the generated structs, the
		 * property redirects, where recorded class paths lead, whether instance data object placeholders are on), as ComposeDirtyEntities keys
		 * it. 0 before the first compose.
		 *
		 * Kept by the compose, which composes the whole store when the key changed, because such a change can reach any entity.
		 */
		uint32 GetComposeInputsHash() const
		{
			return ComposeInputsHash;
		}

		void SetComposeInputsHash(uint32 InComposeInputsHash)
		{
			ComposeInputsHash = InComposeInputsHash;
		}

		/**
		 * Moves the dirty entities out, in the order they were marked (one may be listed twice), and empties the list.
		 *
		 * The entities stay dirty until composed (ClearComposeDirty), so the caller must compose every entity it takes: one taken and not
		 * composed stays dirty and is in no list, and MarkComposeDirtySlot does not list an entity that is already dirty, so it is composed
		 * then only on the way to a listed entity under it (composing an entity composes its dirty ancestors first).
		 */
		UE_API void TakeEntitiesToCompose(TArray<FEntityMetaDataId>& OutIds);

		/**
		 * Broadcast by ApplyPackage, RemovePackage, ReplaceObjectReferences and MarkUpdated before they change anything.
		 *
		 * A listener only reads: a change of the store made from a listener (any of those four) is refused with an ensure, since the change
		 * being announced has not been made yet. Low level: the events name only the entities the store holds, so a world store's events never
		 * name an entity only a prefab's template has.
		 */
		FOnChanging& OnChanging()
		{
			return ChangingEvent;
		}

		/** Number of entities. */
		int32 Num() const
		{
			return NumRecords;
		}

		/** Upper bound of FEntityMetaDataId::Index, to size per-entity side arrays. */
		int32 GetMaxIndex() const
		{
			return Records.Num();
		}

		int32 NumRoots() const
		{
			return RootCount;
		}

		/**
		 * Whether the store holds a prefab class's template entities (UEntityClassMetaData), whose records are prefab levels, rather than the
		 * entities of a map.
		 */
		bool HoldsPrefabLevels() const
		{
			return bHoldsPrefabLevels;
		}

		/** Composing folds a prefab level differently from a map's entity, so every entity is dirty for composing after a change. */
		void SetHoldsPrefabLevels(bool bInHoldsPrefabLevels)
		{
			if (bHoldsPrefabLevels != bInHoldsPrefabLevels)
			{
				bHoldsPrefabLevels = bInHoldsPrefabLevels;
				MarkAllComposeDirty();
			}
		}

		UE_API int32 NumMetadataStructs() const;

		TConstArrayView<FMetadataPool> GetMetadataPools() const
		{
			return MetadataPools;
		}

		bool IsValid(FEntityMetaDataId Id) const
		{
			return Records.IsValidIndex(Id.Index) && Id.Serial != 0 && Records[Id.Index].Serial == Id.Serial;
		}

		/** The record of a valid id. */
		const FEntityRecord& GetRecord(FEntityMetaDataId Id) const
		{
			check(IsValid(Id));
			return Records[Id.Index];
		}

		/** Parent entity, unset for a root. */
		UE_API FEntityMetaDataId GetParent(FEntityMetaDataId Id) const;

		const FSoftObjectPath& GetEntityPath(FEntityMetaDataId Id) const
		{
			return GetRecord(Id).Path;
		}

		UE_API FName GetPackageName(FEntityMetaDataId Id) const;
		/** Local file of the entity's package, or empty when the package is not on disk. */
		UE_API FString GetPackageFilename(FEntityMetaDataId Id) const;
		UE_API const FTopLevelAssetPath& GetClassPath(FEntityMetaDataId Id) const;

		TConstArrayView<FMetadataRef> GetMetadataRefs(FEntityMetaDataId Id) const
		{
			return GetRecord(Id).Metadata;
		}

		/**
		 * The metadata struct as the entity's own package holds it: for a struct that composes by folding, what the entity's own
		 * inheritance level wrote, decoded and prepared by the scan and never composed. See GetComposedMetaData for the
		 * entity's value.
		 */
		UE_API const void* GetMetadata(const FMetadataRef& Ref) const;
		UE_API const UScriptStruct* GetMetadataStruct(const FMetadataRef& Ref) const;

		/**
		 * The entity's value of the metadata struct: for a struct that composes by folding, what ComposeDirtyEntities folded
		 * (FMetadataPool::ComposedStorage, a value of GetComposedMetaDataStruct; null before the pool's first compose), otherwise what the
		 * package holds, the same as GetMetadata.
		 */
		UE_API const void* GetComposedMetaData(const FMetadataRef& InRef) const;

		/** The type of GetComposedMetaData's value: the pool's ComposedStruct, or its Struct for the pool of a whole-value struct. */
		UE_API const UScriptStruct* GetComposedMetaDataStruct(const FMetadataRef& InRef) const;

		/** First value of the given struct on the entity, or null, as GetMetadata returns it: what the entity's level wrote. */
		UE_API const void* FindMetadata(FEntityMetaDataId Id, const UScriptStruct* Struct) const;

		template <typename T>
		const T* FindMetadata(FEntityMetaDataId Id) const
		{
			return static_cast<const T*>(FindMetadata(Id, TBaseStructure<T>::Get()));
		}

		/**
		 * First value of the given struct on the entity, or null, as GetComposedMetaData returns it: the entity's value. InStruct is the type of
		 * that value (GetComposedMetaDataStruct): FEntityMetaDataComposedRecord for a record.
		 *
		 * bOutOwned, when given, says whether the entity has a metadata struct with a value of that type, even when the value is null (the
		 * pool not composed yet).
		 *
		 * Asked with the saved type of a struct that composes (FEntityMetaDataSavedRecord), it returns null with an ensure: the struct's
		 * composed value is another type.
		 */
		UE_API const void* FindComposedMetaData(FEntityMetaDataId InId, const UScriptStruct* InStruct, bool* bOutOwned = nullptr) const;

		template <typename T>
		const T* FindComposedMetaData(FEntityMetaDataId InId) const
		{
			static_assert(!std::is_same_v<T, FEntityMetaDataSavedRecord>, "The composed value of a record is an FEntityMetaDataComposedRecord (FindComposedRecord)");
			return static_cast<const T*>(FindComposedMetaData(InId, TBaseStructure<T>::Get()));
		}

		/** Whether the entity has a saved record of its own (FEntityMetaDataSavedRecord). False for an invalid id. */
		bool HasSavedRecord(FEntityMetaDataId InId) const
		{
			return FindSavedRecordRef(InId) != nullptr;
		}

		/**
		 * The metadata ref of the entity's saved record (the record pool's element), or null for an invalid id or an entity without a record.
		 *
		 * An entity whose package holds two saved records keeps both refs, and the scan flags it DuplicateMetadata: this is the first one, the
		 * only one composed and read (every reader returns Unavailable for the entity anyway, DuplicateMetadata being an unavailable issue).
		 */
		UE_API const FMetadataRef* FindSavedRecordRef(FEntityMetaDataId InId) const;

		/** The saved record a metadata ref of the record pool holds (FMetadataPool::GetSavedRecord): what the entity's own level wrote. */
		UE_API const FEntityMetaDataSavedRecord* GetSavedRecord(const FMetadataRef& InRef) const;

		/**
		 * The entity's composed record (what ComposeDirtyEntities folded from the entity's own record and the levels the entity inherits), or null
		 * when the id is invalid or the entity has no record of its own.
		 *
		 * When the result can be null for an entity with a record: before the first compose of the store's record pool (a store read and not
		 * composed yet). Not in normal use: every store is composed right after it is read (UEntityWorldMetaData, UEntityClassMetaData), so an
		 * ensure fires, and the readers answer Unavailable. An entity added to a composed store reads a default composed record until the
		 * next compose, which the update that added the entity triggers. FindComposedRecordIfComposed asks without the ensure.
		 *
		 * The composed record is meaningful only together with the entity's issues (GetEntityIssues): a record can be folded while a level it
		 * inherits from is missing, and only an issue says so.
		 *   - Example: Garage_1, an instance of a prefab P_Garage whose metadata cannot be read, holds GarageTruck, an instance of a prefab
		 *     P_Truck, with a child Cab. Cab's record is still folded onto P_Truck's Cab, without what P_Garage changed; Cab is flagged
		 *     BaseUnavailable through its parent, and the readers return Unavailable for it.
		 *
		 * Valid until the next change to the store.
		 */
		UE_API const FEntityMetaDataComposedRecord* FindComposedRecord(FEntityMetaDataId InId) const;

		/**
		 * FindComposedRecord without the ensure: null for an invalid id, an entity without a record of its own, or before the first compose of
		 * the store's record pool.
		 *
		 * This is because some readers (FindOwnRemovedComponents, tools that show an entity's levels) may ask before the store is first
		 * composed, where null is the answer, not a mistake.
		 */
		UE_API const FEntityMetaDataComposedRecord* FindComposedRecordIfComposed(FEntityMetaDataId InId) const;

		/** The composed record a metadata ref of the record pool holds; null before the pool's first compose, with an ensure. */
		UE_API const FEntityMetaDataComposedRecord* FindComposedRecord(const FMetadataRef& InRef) const;

		/**
		 * Where ComposeDirtyEntities writes the composed record of a ref of the record pool; see FMetadataPool::GetMutableComposedRecord.
		 *
		 * The object references of the record's composed values leave the index here, and the values written through the reference are
		 * indexed again before the next ReleaseUnreachableReferences visits the index (IndexWrittenComposedValues).
		 */
		UE_API FEntityMetaDataComposedRecord& GetMutableComposedRecord(const FMetadataRef& InRef);

		/**
		 * The template components the record's own level deleted (the entity's composed record's
		 * FEntityMetaDataComposedRecord::RemovedComponents), or null when the level deleted none.
		 *
		 * Example: Truck_1, an instance of a prefab P_Truck whose template root has a component Headlight, deletes Headlight in its map:
		 * [Headlight] (Truck_1's own level deleted Headlight).
		 *
		 * It is read from the composed record because a record holds its component operations as a delta that only reads back over what the entity
		 * inherits (DecodeComponentsDelta). Composing decodes the removals into the composed record (GetComposedMetaData).
		 *
		 * Null until the store is composed.
		 */
		UE_API const TArray<FName>* FindOwnRemovedComponents(FEntityMetaDataId InId) const;

		/**
		 * The template child entities the record's own level deleted, from the entity's own record
		 * (FEntityMetaDataRecordDecoded::RemovedEntities), or null when the level deleted none.
		 *
		 * Null while the entity saves its owned entities in their own packages (bHasExternalChildren). Such an owner's removals
		 * are its removal placeholders alone (FEntityRemovalPlaceholder), which loading matches by archetype path: FindRemovalPlaceholderPaths.
		 *
		 * Example: Truck_1, an instance of a prefab P_Truck whose template has a child entity Trailer, saves its children in its own package
		 * and deletes Trailer in its map: [Trailer] (Truck_1's own record lists the removal).
		 *
		 * This is because enumeration needs each level's own removals (see GetResolvedChildren). The removals are read from the own record
		 * (GetMetadata), which composing never writes to (composing writes into the pool's composed slot). So the own record always holds what
		 * the package said, in world and class template stores alike.
		 *
		 * The pointer is valid until the store next changes.
		 */
		UE_API const TArray<FName>* FindOwnRemovedEntities(FEntityMetaDataId InId) const;

		/**
		 * The archetype paths of the children an entity's removal placeholders remove (FEntityRemovalPlaceholder::RemovedPath). Null for an entity
		 * that does not save its owned entities in their own packages, or that has no placeholders.
		 *
		 * Paths are used because loading matches a placeholder to the inherited child whose archetype is the object the placeholder's tag names
		 * (FExternalObjectsOverrideHelper). The metadata matches by that path too, not by name.
		 *
		 * Example: Truck_1, an instance of a prefab P_Truck whose template has a child entity Trailer, saves its children in their own
		 * packages and deleted Trailer by a placeholder: [Default__P_Truck_C.Trailer] (Trailer's archetype under P_Truck's class default
		 * object).
		 *
		 * The pointer is valid until the store next changes.
		 */
		UE_API const TArray<FSoftObjectPath>* FindRemovalPlaceholderPaths(FEntityMetaDataId InId) const;

		/**
		 * The packages holding an entity's removal placeholders, null when FindRemovalPlaceholderPaths is.
		 *
		 * The pointer is valid until the store next changes.
		 */
		UE_API const TArray<FName>* FindRemovalPlaceholderPackages(FEntityMetaDataId InId) const;

		/** The store entities that the removal placeholders read from InPackageName name as their owners, into OutOwners. */
		UE_API void CollectRemovalPlaceholderOwners(FName InPackageName, TArray<FEntityMetaDataId>& OutOwners) const;

		/**
		 * Whether the entity has no issue (GetEntityIssues is None).
		 *
		 * False is not "the entity is broken", it is "metadata cannot answer for it": the readers return Unavailable for the entity. False for
		 * an id that names no entity of this store (stale, or of another store).
		 *
		 * It does not look at IsComposeDirty: for an entity not composed since it changed, this can be true while the readers answer
		 * Unavailable.
		 */
		bool IsEntityUsable(FEntityMetaDataId InId) const
		{
			return IsValid(InId) && GetEntityIssues(InId) == EIssue::None;
		}

		EIssue GetEntityIssues(FEntityMetaDataId InId) const
		{
			return IsValid(InId) ? Records[InId.Index].Issues : EIssue::None;
		}

		/**
		 * Flags an issue on an entity, logging each issue the entity does not have yet so every case is diagnosable. A compose-time issue is
		 * cleared and flagged again on each compose of the entity, so it is logged again each time.
		 */
		UE_API void AddEntityIssue(FEntityMetaDataId InId, EIssue InIssue);

		/**
		 * Marks the entity's contents (its records, class and parent) as left from an earlier read: its package could not be read again after
		 * a save. Composing then decides nothing from them about whether loading creates the entity or finds its class
		 * (FEntityRecord::bStaleContents); the caller flags the entity MetaDataUnreadable, which the readers answer Unavailable for. Cleared
		 * when the package is applied again.
		 */
		UE_API void MarkContentsStale(FEntityMetaDataId InId);

		/** Whether the entity's contents are left from an earlier read (MarkContentsStale). */
		bool HasStaleContents(FEntityMetaDataId InId) const
		{
			return IsValid(InId) && GetRecord(InId).bStaleContents;
		}

		/**
		 * Clears the issues in InMask on an entity, leaving the rest set.
		 *
		 * The issues are cleared by mask because issues have different lifetimes.
		 *   - A scan-time issue is a fact about the file: it stays until the package is applied again.
		 *   - A compose-time issue is curable: folding again against class metadata that has changed since may succeed where it failed.
		 */
		UE_API void ClearEntityIssues(FEntityMetaDataId InId, EIssue InMask);

		/** Object references the entity's value of the given struct stored but that were not in memory when read. */
		UE_API void GetUnresolvedObjectPaths(FEntityMetaDataId Id, const UScriptStruct* Struct, TArray<FSoftObjectPath>& OutPaths) const;

		/** Entity for a full object path, unset when unknown. */
		UE_API FEntityMetaDataId FindEntity(const FSoftObjectPath& EntityPath) const;

		/**
		 * Whether a package is one of the external entity packages of the entities this store holds. A package is one when the package saves:
		 *   - an entity whose outer is a store entity that saves its owned entities in their own packages (bHasExternalChildren);
		 *   - or removal placeholders of such an entity (a placeholder counts only while its owner does,
		 *     KEB_RemovalPlaceholderCountsOnlyWhenExternal).
		 *
		 * This is the rule the package scan follows the external packages by, and the one a saved package other than the scanned one is
		 * applied by (UEntityWorldMetaData::UpdateStoreFromSavedPackage).
		 *
		 * A package merely named like one (a prefab or a level saved in the folder of the world package) is not.
		 */
		UE_API bool IsExternalEntityPackage(const FPackageContents& InContents) const;

		/**
		 * The packages that can stop being external entity packages of this store when InOwner stops saving its owned entities in their own
		 * packages, or leaves the store:
		 *   - the packages of InOwner's descendant records saved in their own packages (bExternalPackage);
		 *   - the removal placeholder packages of InOwner and of every owner among InOwner's descendants.
		 *
		 * Proportional to InOwner's subtree. See RemoveNoLongerExternalPackages.
		 */
		UE_API void CollectEntityPackagesInSubtree(FEntityMetaDataId InOwner, TSet<FName>& OutPackages) const;

		/**
		 * Removes, with what they hold (RemovePackage), the packages of InCandidates the store holds that are no longer external entity packages
		 * of its entities. Returns the number of packages removed.
		 *
		 * The rule is IsExternalEntityPackage's, applied to what the store holds for the candidate packages. A package counts only while:
		 *   - one of its entities saved in its own package has an owner that saves its owned entities in their own packages;
		 *   - or one of its removal placeholders names such an owner (KEB_RemovalPlaceholderCountsOnlyWhenExternal).
		 *
		 * Repeated until nothing more is removed: an owner removed with its package makes its own external packages stop counting too, as a
		 * full read never reaches them.
		 *
		 * Example: Truck_1, placed in a map M, stops saving its children in their own packages: the package of Truck_1's child Cab, and
		 * Truck_1's removal placeholder packages, are removed (they no longer count as external entity packages of map M's store).
		 */
		UE_API int32 RemoveNoLongerExternalPackages(const TSet<FName>& InCandidates, FEntityMetaDataChanges* InOutChanges = nullptr);

		/** Whether the package owns any record. */
		UE_API bool HasPackage(FName PackageName) const;

		/** Whether the package holds removal placeholders the store keeps (FPackageContents::RemovalPlaceholders). */
		UE_API bool HasRemovedEntities(FName InPackageName) const;

		/** Whether the package's last contents had FPackageContents::bGatheredLive set: always false today (see bGatheredLive). */
		UE_API bool WasPackageGatheredLive(FName PackageName) const;

		/** Visits the records the package owns. */
		UE_API void ForEachEntityInPackage(FName PackageName, TFunctionRef<void(FEntityMetaDataId Id)> Visitor) const;

		UE_API void ForEachRoot(TFunctionRef<void(FEntityMetaDataId Id)> Visitor) const;
		UE_API void ForEachChild(FEntityMetaDataId Id, TFunctionRef<void(FEntityMetaDataId Child)> Visitor) const;

		/** Visits the entity's children in sibling order while Visitor returns true. Returns false when Visitor stopped the walk. */
		UE_API bool ForEachChildBreakable(FEntityMetaDataId Id, TFunctionRef<bool(FEntityMetaDataId Child)> Visitor) const;

		/** Visits every entity in slot order. */
		UE_API void ForEachEntity(TFunctionRef<void(FEntityMetaDataId Id)> Visitor) const;

		/** Visits every entity, parents before children, with its depth (0 for roots). */
		UE_API void ForEachEntityDepthFirst(TFunctionRef<void(FEntityMetaDataId Id, int32 Depth)> Visitor) const;

		/** Visits the entity and its descendants, parents before children. */
		UE_API void ForEachInSubtree(FEntityMetaDataId Id, TFunctionRef<void(FEntityMetaDataId Descendant)> Visitor) const;

		/** Keeps the metadata types alive, not the objects the metadata references (see ReleaseUnreachableReferences). */
		UE_API void AddReferencedObjects(FReferenceCollector& Collector, const UObject* Owner);

		/**
		 * Turns the metadata references to objects the garbage collector is about to destroy into unresolved paths, as a read
		 * of the package gives for objects that are not loaded. Owners call it from FCoreUObjectDelegates::PostReachabilityAnalysis.
		 * Not reported as a change: the metadata holds the same references, only no longer loaded.
		 *
		 * The composed values (FMetadataPool::ComposedStorage) lose their hard references to those objects too, without unresolved paths:
		 * composing rebuilds them from the records and the class metadata, which keep the paths. The entities whose composed values referenced
		 * such an object are added to OutComposeStale (when given), for the store's owner to compose them again once the collection is over:
		 * an object no longer in memory then composes as such (a component of a class not in memory, uncomposed).
		 */
		UE_API void ReleaseUnreachableReferences(TArray<FEntityMetaDataId>* OutComposeStale = nullptr);

		/** Entities whose metadata references the object by hard or weak pointer, in slot order. */
		UE_API void GetReferencers(const UObject* Object, TArray<FEntityMetaDataId>& OutIds) const;

		/** Number of distinct objects the metadata references by hard or weak pointer. */
		int32 NumReferencedObjects() const
		{
			return ReferencersByObject.Num();
		}

		/**
		 * Number of distinct objects the composed values (FMetadataPool::ComposedStorage) reference by hard or weak pointer, once the composed
		 * values written since the last ReleaseUnreachableReferences are indexed (IndexWrittenComposedValues).
		 */
		UE_API int32 NumComposedReferencedObjects();

		/** Empties the store. Refused, with an ensure, while OnChanging is broadcast (IsBroadcastingChanging). */
		UE_API void Reset();

		/**
		 * Whether OnChanging is being broadcast: the change it announces is not made yet, so every change of the store is refused until the
		 * broadcast ends (ApplyPackage, RemovePackage, ReplaceObjectReferences, MarkUpdated, Reset), and so is whatever changes the store
		 * through its owner (Compose::ComposeDirtyEntities, UEntityWorldMetaData's entry points).
		 */
		bool IsBroadcastingChanging() const
		{
			return bBroadcastingChanging;
		}
		UE_API SIZE_T GetAllocatedSize() const;

	private:
		/** See HoldsPrefabLevels; kept by Reset, being what the store is for. */
		bool bHoldsPrefabLevels = false;

		/** Deduplicated values addressed by index; an index is freed and reused once nothing refers to it. */
		template <typename T>
		struct TRefCountedTable
		{
			TArray<T> Values;
			TArray<int32> RefCounts;
			TArray<uint32> FreeIndices;
			TMap<T, uint32> IndexByValue;

			uint32 AddRef(const T& Value)
			{
				if (const uint32* Found = IndexByValue.Find(Value))
				{
					++RefCounts[*Found];
					return *Found;
				}
				uint32 Index;
				if (!FreeIndices.IsEmpty())
				{
					Index = FreeIndices.Pop(EAllowShrinking::No);
					Values[Index] = Value;
					RefCounts[Index] = 1;
				}
				else
				{
					Index = static_cast<uint32>(Values.Add(Value));
					RefCounts.Add(1);
				}
				IndexByValue.Add(Value, Index);
				return Index;
			}

			void Release(uint32 Index)
			{
				check(RefCounts[Index] > 0);
				if (--RefCounts[Index] == 0)
				{
					IndexByValue.Remove(Values[Index]);
					Values[Index] = T();
					FreeIndices.Add(Index);
				}
			}

			void Reset()
			{
				Values.Reset();
				RefCounts.Reset();
				FreeIndices.Reset();
				IndexByValue.Reset();
			}

			SIZE_T GetAllocatedSize() const
			{
				return Values.GetAllocatedSize() + RefCounts.GetAllocatedSize() + FreeIndices.GetAllocatedSize() + IndexByValue.GetAllocatedSize();
			}
		};

		FEntityMetaDataId MakeId(int32 Slot) const
		{
			return FEntityMetaDataId{ Slot, Records[Slot].Serial };
		}

		int32 AddRecord(const FPackageEntity& Entity, uint32 PackageIndex, FEntityMetaDataChanges* OutChanges);
		void RemoveRecord(int32 Slot, FEntityMetaDataChanges* OutChanges);
		void SetOwner(int32 Slot, uint32 PackageIndex);
		void ClearOwner(int32 Slot);

		void Link(int32 Parent, int32 Slot);
		/** Link, with the record's absent ancestors already known (FindNearestAncestor collects them). */
		void Link(int32 Parent, int32 Slot, TConstArrayView<FSoftObjectPath> AbsentAncestors);
		void Unlink(int32 Slot);
		/** Visits the outer paths between the record and its parent (all of them for a root): ancestors not in the store. */
		void ForEachAbsentAncestor(int32 Slot, TFunctionRef<void(const FSoftObjectPath& AncestorPath)> Visitor) const;
		/** Records that would attach to an entity added at Path: those whose absent ancestors include it. */
		void FindAdoptions(const FSoftObjectPath& Path, TArray<int32>& OutSlots) const;
		/** Moves the records that sit under Slot's path below its current parent into its children. */
		void AdoptDescendants(int32 Slot, FEntityMetaDataChanges* OutChanges);
		/** The closest record above Path; OutAbsentAncestors gets the outer paths passed on the way, which are not in the store. */
		int32 FindNearestAncestor(const FSoftObjectPath& Path, TArray<FSoftObjectPath, TInlineAllocator<4>>& OutAbsentAncestors) const;

		bool HasSameMetadata(int32 Slot, const TArray<FPackageMetadataStruct>& Metadata) const;
		/** Sets the record's scan-time issues to InIssues, logging the ones the record did not have yet. */
		void SetScanTimeIssues(int32 InSlot, EIssue InIssues);
		/** Adds issues to the record, logging the ones the record did not have yet. */
		void AddIssues(int32 InSlot, EIssue InIssues);
		void SetMetadata(int32 Slot, const TArray<FPackageMetadataStruct>& Metadata);
		void ClearMetadata(int32 Slot);
		uint16 FindOrAddPool(UScriptStruct* Struct);
		/**
		 * Marks the entity in slot InSlot and every descendant of the entity dirty for composing (FEntityRecord::bComposeDirty): what composing
		 * decided for them may no longer hold.
		 *
		 * Who marks: ApplyPackage, RemovePackage, ReplaceObjectReferences and MarkUpdated mark every entity they report added, updated or
		 * reparented. So a compose after those updates recomposes exactly those subtrees. A new store's entities are all dirty.
		 *
		 * The whole subtree is marked because an entity's composed state depends on the entity's ancestors. The ancestors' classes locate the
		 * template levels the entity folds from, and the parent's hierarchy issues are handed down to the entity. Nothing depends on an entity's
		 * children, siblings or anything else in the store.
		 *
		 * Example: a map M that places Truck_1, which has a child entity Cab, and Car_1 next to Truck_1. Truck_1 is updated: Truck_1,
		 * Truck_1.Cab and every other descendant of Truck_1 are dirty (their composed state depends on Truck_1); Car_1 is not (nothing of Car_1
		 * depends on Truck_1).
		 *
		 * Idempotent; stops at an entity already dirty (every descendant of a dirty entity is dirty already).
		 */
		void MarkComposeDirtySlot(int32 InSlot);

		/** Slots marked dirty for composing since the last TakeEntitiesToCompose, in marking order; a slot freed or composed since is skipped there. */
		TArray<int32> ComposeDirtySlots;
		int32 NumComposeDirtyEntities = 0;

		/** See GetComposeInputsHash. */
		uint32 ComposeInputsHash = 0;

		/** Which value of a metadata struct: the element its level saved, or the element's composed value (FMetadataPool::ComposedStorage). */
		enum class EMetadataValue : uint8
		{
			Saved,
			Composed
		};

		/**
		 * Visits the record's values of one kind, each with its ref and its struct type. A composed value is visited only in a pool with
		 * composed values of their own (FMetadataPool::ComposedStruct), once the pool is composed: the composed value of a whole-value struct
		 * is its element. The visitor must not add or remove metadata of the record.
		 */
		void ForEachValue(int32 InSlot, EMetadataValue InWhich, TFunctionRef<void(const FMetadataRef& Ref, UScriptStruct* Struct, void* Memory)> InVisitor);

		/**
		 * Objects the record's values of one kind reference by hard or weak pointer, each once. Saved values: flags the pools holding soft
		 * pointers (UnindexedPools). Composed values: soft pointers are left out, as ReleaseUnreachableReferences leaves them to clear
		 * themselves, and ReplaceObjectReferences composes again the records it finds in ComposedReferencersByObject without visiting their
		 * composed values.
		 */
		void GatherReferencedObjects(int32 InSlot, EMetadataValue InWhich, TArray<const UObject*, TInlineAllocator<8>>& OutObjects);
		/** Adds the record to the referencers of the objects its values of one kind reference (ReferencersByObject or ComposedReferencersByObject). */
		void IndexReferences(int32 InSlot, EMetadataValue InWhich);
		/**
		 * Removes the record from the referencers of the objects its values of one kind reference: call before those values change. Not to
		 * be called for the composed values of a record handed out for writing (ComposedWriteSlots): it has none indexed.
		 */
		void UnindexReferences(int32 InSlot, EMetadataValue InWhich);
		/** Indexes the composed values of the records handed out for writing (ComposedWriteSlots), which then leave that list. */
		void IndexWrittenComposedValues();

		/** Sparse: a record with Serial 0 is a free slot. */
		TArray<FEntityRecord> Records;
		TArray<int32> FreeSlots;
		int32 NumRecords = 0;
		uint32 NextSerial = 1;

		int32 FirstRoot = INDEX_NONE;
		int32 LastRoot = INDEX_NONE;
		int32 RootCount = 0;

		TRefCountedTable<FName> Packages;
		/** Index 0 is the empty path, meaning unknown, and is never released. */
		TRefCountedTable<FTopLevelAssetPath> Classes;

		/** Record slots each package owns, keyed by package index. */
		TMap<uint32, TSet<int32>> RecordsByPackage;

		/** Packages owning records whose last contents had FPackageContents::bGatheredLive set: always empty today (see bGatheredLive). */
		TSet<FName> LivePackages;

		TArray<FMetadataPool> MetadataPools;
		TMap<const UScriptStruct*, uint16> PoolByStruct;

		TMap<FSoftObjectPath, int32> IndexByPath;

		/**
		 * Record slots keyed by each outer path between them and their parent. Only roots and records whose parent is not their
		 * direct outer have entries, so an added entity finds the records it adopts without scanning its siblings.
		 */
		TMultiMap<FSoftObjectPath, int32> RecordsByAbsentAncestor;

		/** Unresolved object references per record slot, with the pool of the metadata struct that stored them. */
		TMultiMap<int32, TPair<uint16, FSoftObjectPath>> UnresolvedObjectPaths;

		/** Removal placeholders by the package that holds them (FPackageContents::RemovalPlaceholders). */
		TMap<FName, TArray<FEntityRemovalPlaceholder>> RemovalPlaceholdersByPackage;

		/** The archetype paths those removals name, by owner path, rebuilt whenever RemovalPlaceholdersByPackage changes. */
		TMap<FSoftObjectPath, TArray<FSoftObjectPath>> RemovedPathsByOwner;

		/** The packages holding those removals, by owner path, rebuilt with RemovedPathsByOwner. */
		TMap<FSoftObjectPath, TArray<FName>> RemovalPackagesByOwner;

		/** Whether the entity at InOwnerPath is a store entity that saves its owned entities in their own packages (bHasExternalChildren). */
		bool IsExternalOwner(const FSoftObjectPath& InOwnerPath) const;

		/** IsExternalEntityPackage for a package the store already holds: the rule applied to the package's records and removal placeholders in the store, instead of to contents just read from its file. */
		bool IsStoredExternalEntityPackage(FName InPackageName) const;

		/** Records the removal placeholders a package holds, and the slots of the owners whose removals changed. */
		void SetPackageRemovalPlaceholders(FName InPackageName, const TArray<FEntityRemovalPlaceholder>& InRemovalPlaceholders, TArray<int32>& OutChangedOwners);
		void CollectRemovedEntityOwners(FName InPackageName, const TArray<FEntityRemovalPlaceholder>* InRemovalPlaceholders, TSet<int32>& OutOwners) const;

		/**
		 * The slots of the owners whose removals change when the package's removal placeholders become InRemovalPlaceholders. None when the
		 * removals stay the same.
		 */
		void CollectChangedRemovalOwners(FName InPackageName, const TArray<FEntityRemovalPlaceholder>& InRemovalPlaceholders, TSet<int32>& OutOwners) const;

		/** Announces InOwners as updating (FEntityMetaDataPendingChanges::Updating), except the ones the same change removes (InRemoving). */
		void AddRemovalOwnersToPending(const TSet<int32>& InOwners, const TSet<int32>& InRemoving, FEntityMetaDataPendingChanges& OutPending) const;

		/** Broadcasts ChangingEvent, with bBroadcastingChanging set during the broadcast. */
		void BroadcastChanging(const FEntityMetaDataPendingChanges& InPending);

		/**
		 * Record slots per object their metadata (the pool elements) references by hard or weak pointer, so ReplaceObjectReferences and
		 * ReleaseUnreachableReferences visit the referencing records only. The keys are not kept alive: ReleaseUnreachableReferences
		 * drops them before their objects are destroyed.
		 */
		TMap<const UObject*, TSet<int32>> ReferencersByObject;

		/**
		 * Pools that held a soft pointer. These are not indexed, as they can start resolving to an object at any time:
		 * ReplaceObjectReferences visits every element of these pools.
		 */
		TSet<uint16> UnindexedPools;

		/**
		 * Record slots per object their composed values (FMetadataPool::ComposedStorage) reference by hard or weak pointer, so
		 * ReleaseUnreachableReferences visits the referencing composed values only, and ReplaceObjectReferences composes again the records
		 * referencing a replaced object. Apart from ReferencersByObject: ReplaceObjectReferences does not visit composed values, and a replaced
		 * component class would make it visit every record whose composed components name it. The keys are not kept alive, as
		 * ReferencersByObject's.
		 *
		 * Example: Truck_1's composed record names the mesh component class of its component Body (FEntityMetaDataComposedComponent::Class):
		 * that class -> { Truck_1's slot }.
		 */
		TMap<const UObject*, TSet<int32>> ComposedReferencersByObject;

		/**
		 * Record slots whose composed values were handed out for writing (GetMutableComposedRecord) since the last indexing of the composed
		 * values (IndexWrittenComposedValues). Their references are not in ComposedReferencersByObject until then.
		 *
		 * They are not indexed right after the write, because composing writes through the reference it is given, and tells the store nothing
		 * once done.
		 */
		TSet<int32> ComposedWriteSlots;

		FOnChanging ChangingEvent;

		/** Set while ChangingEvent is broadcast: a change of the store then is refused (see OnChanging). */
		bool bBroadcastingChanging = false;
	};
}

namespace UE::EntityMetaData::Read
{

/**
 * The type a metadata struct type composes to, when it is composed from one level's overrides over the value the entity inherits rather
 * than being a whole-value struct (whose composed value is the nearest level that has it): FEntityMetaDataComposedRecord for the override
 * record (FEntityMetaDataSavedRecord), the only one. Null for every other type.
 *
 * Such a struct keeps both what its level wrote (the pool element) and what it composes to (FMetadataPool::ComposedStorage, built with
 * this type).
 *
 * Both are kept because composing again after a prefab is saved needs the level's own part, which a composed value no longer tells apart.
 */
UE_API UScriptStruct* FindComposedStruct(const UScriptStruct* InStruct);

} // namespace UE::EntityMetaData::Read

#undef UE_API
