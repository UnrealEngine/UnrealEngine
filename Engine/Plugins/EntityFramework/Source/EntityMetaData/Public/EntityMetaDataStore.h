// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/ContainerAllocationPolicies.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "CoreTypes.h"
#include "Delegates/Delegate.h"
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
	/**
	 * Stable handle to an entity of an FEntityMetaDataStore. It stays valid across updates of other packages and is
	 * invalidated when the entity is removed: a later entity reusing the same slot gets a different serial.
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
	};

	/** Every entity one package saves, as read from its header; the unit of update of an FEntityMetaDataStore. */
	struct FPackageContents
	{
		FName PackageName;
		TArray<FPackageEntity> Entities;

		/** Gathered from the package's live objects rather than read from its file. */
		bool bGatheredLive = false;

		/** The file holds an object redirector, as a renamed or moved entity leaves under its old package name. */
		bool bHasRedirector = false;
	};

	/** What an update did to a store. Ids in Added, Updated and Reparented are valid in the store; ids in Removed are not. */
	struct FEntityMetaDataChanges
	{
		TArray<FEntityMetaDataId> Added;

		/** Class, flags or metadata changed. A changed local transform moves the whole subtree. */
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
	 * An entity whose ancestors are not in the store yet is a root until one of them arrives. Records live in slots
	 * addressed by FEntityMetaDataId; metadata lives in one dense pool per struct type.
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
		 * Replaces the records the package owns with the entities it now saves: matching paths are updated in place, new
		 * ones added, the others removed. An entity another package owned moves to this one. Children of a removed entity
		 * that other packages own are attached to its parent.
		 */
		UE_API void ApplyPackage(const FPackageContents& Contents, FEntityMetaDataChanges* OutChanges = nullptr);

		/** Removes every record the package owns. */
		UE_API void RemovePackage(FName PackageName, FEntityMetaDataChanges* OutChanges = nullptr);

		/**
		 * Applies an object replacement map (Blueprint reinstancing, asset reload) to the object references the metadata
		 * holds. Records whose metadata referenced a replaced object are reported as updated. References are those of the
		 * reflected properties of the metadata structs (see UStruct::Visit): hard, weak and soft pointers and interfaces.
		 */
		UE_API void ReplaceObjectReferences(const TMap<UObject*, UObject*>& ReplacementMap, FEntityMetaDataChanges* OutChanges = nullptr);

		/**
		 * Reports records as updated without changing them, e.g. when the class metadata they build on changed. Announced
		 * through OnChanging like any update.
		 */
		UE_API void MarkUpdated(TConstArrayView<FEntityMetaDataId> Ids, FEntityMetaDataChanges* OutChanges = nullptr);

		/** Broadcast by ApplyPackage, RemovePackage, ReplaceObjectReferences and MarkUpdated before they change anything. */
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

		UE_API const void* GetMetadata(const FMetadataRef& Ref) const;
		UE_API const UScriptStruct* GetMetadataStruct(const FMetadataRef& Ref) const;

		/** First value of the given struct on the entity, or null. */
		UE_API const void* FindMetadata(FEntityMetaDataId Id, const UScriptStruct* Struct) const;

		template <typename T>
		const T* FindMetadata(FEntityMetaDataId Id) const
		{
			return static_cast<const T*>(FindMetadata(Id, TBaseStructure<T>::Get()));
		}

		/** Object references the entity's value of the given struct stored but that were not in memory when read. */
		UE_API void GetUnresolvedObjectPaths(FEntityMetaDataId Id, const UScriptStruct* Struct, TArray<FSoftObjectPath>& OutPaths) const;

		/** Entity for a full object path, unset when unknown. */
		UE_API FEntityMetaDataId FindEntity(const FSoftObjectPath& EntityPath) const;

		/** Whether the package owns any record. */
		UE_API bool HasPackage(FName PackageName) const;

		/** Whether the package's records were last gathered from its live objects rather than read from its file. */
		UE_API bool WasPackageGatheredLive(FName PackageName) const;

		/** Visits the records the package owns. */
		UE_API void ForEachEntityInPackage(FName PackageName, TFunctionRef<void(FEntityMetaDataId Id)> Visitor) const;

		UE_API void ForEachRoot(TFunctionRef<void(FEntityMetaDataId Id)> Visitor) const;
		UE_API void ForEachChild(FEntityMetaDataId Id, TFunctionRef<void(FEntityMetaDataId Child)> Visitor) const;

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
		 */
		UE_API void ReleaseUnreachableReferences();

		/** Entities whose metadata references the object by hard or weak pointer, in slot order. */
		UE_API void GetReferencers(const UObject* Object, TArray<FEntityMetaDataId>& OutIds) const;

		/** Number of distinct objects the metadata references by hard or weak pointer. */
		int32 NumReferencedObjects() const
		{
			return ReferencersByObject.Num();
		}

		UE_API void Reset();
		UE_API SIZE_T GetAllocatedSize() const;

	private:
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
		void SetMetadata(int32 Slot, const TArray<FPackageMetadataStruct>& Metadata);
		void ClearMetadata(int32 Slot);
		uint16 FindOrAddPool(UScriptStruct* Struct);

		/** Objects the record's metadata references by hard or weak pointer, each once. Flags the pools holding soft pointers. */
		void GatherReferencedObjects(int32 Slot, TArray<const UObject*, TInlineAllocator<8>>& OutObjects);
		/** Adds the record to the referencers of the objects its metadata references. */
		void IndexReferences(int32 Slot);
		/** Removes the record from the referencers of the objects its metadata references: call before the metadata changes. */
		void UnindexReferences(int32 Slot);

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

		/** Packages owning records whose contents were last gathered from live objects. */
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

		/**
		 * Record slots per object their metadata references by hard or weak pointer, so ReplaceObjectReferences and
		 * ReleaseUnreachableReferences visit the referencing records only. The keys are not kept alive: ReleaseUnreachableReferences
		 * drops them before their objects are destroyed.
		 */
		TMap<const UObject*, TSet<int32>> ReferencersByObject;

		/**
		 * Pools that held a soft pointer. These are not indexed, as they can start resolving to an object at any time:
		 * ReplaceObjectReferences visits every element of these pools.
		 */
		TSet<uint16> UnindexedPools;

		FOnChanging ChangingEvent;
	};
}

#undef UE_API
