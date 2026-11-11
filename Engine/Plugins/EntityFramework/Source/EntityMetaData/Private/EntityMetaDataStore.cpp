// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityMetaDataStore.h"

#include "Algo/StableSort.h"
#include "Containers/Set.h"
#include "Misc/PackageName.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Serialization/ArchiveUObject.h"
#include "Serialization/StructuredArchiveAdapters.h"
#include "UObject/PropertyPortFlags.h"
#include "UObject/UObjectGlobals.h"

namespace UE::EntityMetaData
{

namespace Private
{
	/** Last segment of an object path: the sub-object name, or the asset name for a top-level asset. */
	static FName GetLeafName(const FSoftObjectPath& Path)
	{
		// The stored UTF-8 subpath: the FString accessor converts on every call
		const FUtf8StringView SubPath = Path.GetSubPathUtf8String();
		if (SubPath.IsEmpty())
		{
			return Path.GetAssetFName();
		}
		int32 LastDot = INDEX_NONE;
		return FName(SubPath.FindLastChar('.', LastDot) ? SubPath.RightChop(LastDot + 1) : SubPath);
	}

	/**
	 * Finds, and optionally replaces, the object references a metadata struct holds that appear in a replacement map. Strong and
	 * weak references are both followed. Deliberately not an object reference collector: struct serialization would then
	 * only visit the properties holding strong references, and metadata references meshes through weak pointers.
	 */
	class FMetadataReferenceReplacer : public FArchiveUObject
	{
	public:
		FMetadataReferenceReplacer(const TMap<UObject*, UObject*>& InReplacementMap, bool bInReplace)
			: ReplacementMap(InReplacementMap)
			, bReplace(bInReplace)
		{
			ArIsModifyingWeakAndStrongReferences = bInReplace;
			ArIgnoreOuterRef = true;
			ArIgnoreClassRef = true;
			ArIgnoreArchetypeRef = true;
		}

		void SerializeMetadata(UScriptStruct* Struct, void* Memory)
		{
			FStructuredArchiveFromArchive Adapter(*this);
			Struct->SerializeItem(Adapter.GetSlot(), Memory, /*Defaults*/ nullptr);
		}

		bool HasFound() const
		{
			return bFound;
		}

		virtual FArchive& operator<<(UObject*& Object) override
		{
			if (UObject* const* Replacement = Object ? ReplacementMap.Find(Object) : nullptr)
			{
				bFound = true;
				if (bReplace)
				{
					Object = *Replacement;
				}
			}
			return *this;
		}

		virtual FString GetArchiveName() const override
		{
			return TEXT("FMetadataReferenceReplacer");
		}

	private:
		const TMap<UObject*, UObject*>& ReplacementMap;
		bool bReplace = false;
		bool bFound = false;
	};

	/**
	 * Clears the hard references of a metadata struct to objects the garbage collector found unreachable, keeping their paths: what a
	 * read of the package gives when those objects are not loaded. Weak references are left to clear themselves.
	 */
	class FUnreachableReferenceReleaser : public FArchiveUObject
	{
	public:
		FUnreachableReferenceReleaser(TArray<FSoftObjectPath>& InReleasedPaths)
			: ReleasedPaths(InReleasedPaths)
		{
			ArIsModifyingWeakAndStrongReferences = true;
			ArIgnoreOuterRef = true;
			ArIgnoreClassRef = true;
			ArIgnoreArchetypeRef = true;
		}

		void SerializeMetadata(UScriptStruct* Struct, void* Memory)
		{
			FStructuredArchiveFromArchive Adapter(*this);
			Struct->SerializeItem(Adapter.GetSlot(), Memory, /*Defaults*/ nullptr);
		}

		virtual FArchive& operator<<(UObject*& Object) override
		{
			if (Object && Object->IsUnreachable())
			{
				ReleasedPaths.Emplace(Object);
				Object = nullptr;
			}
			return *this;
		}

		virtual FArchive& operator<<(FWeakObjectPtr& Value) override
		{
			return *this;
		}

		virtual FString GetArchiveName() const override
		{
			return TEXT("FUnreachableReferenceReleaser");
		}

	private:
		TArray<FSoftObjectPath>& ReleasedPaths;
	};

	/** Drops ids that are no longer valid or already listed as added, and duplicates. */
	static void Normalize(TArray<FEntityMetaDataId>& Ids, const FEntityMetaDataStore& Store, const TSet<FEntityMetaDataId>& Exclude)
	{
		TSet<FEntityMetaDataId> Seen;
		Ids.RemoveAll([&Store, &Exclude, &Seen](const FEntityMetaDataId& Id)
		{
			bool bAlreadySeen = false;
			Seen.Add(Id, &bAlreadySeen);
			return bAlreadySeen || !Store.IsValid(Id) || Exclude.Contains(Id);
		});
	}

	static void NormalizeChanges(FEntityMetaDataChanges& Changes, const FEntityMetaDataStore& Store)
	{
		TSet<FEntityMetaDataId> Removed(Changes.Removed);
		TSet<FEntityMetaDataId> Added;
		Changes.Added.RemoveAll([&Store, &Removed, &Added](const FEntityMetaDataId& Id)
		{
			if (!Store.IsValid(Id))
			{
				// Added and removed within the same update: nothing to report either way
				Removed.Remove(Id);
				return true;
			}
			Added.Add(Id);
			return false;
		});
		Changes.Removed = Removed.Array();
		Normalize(Changes.Updated, Store, Added);
		Normalize(Changes.Reparented, Store, Added);
	}
}

FMetadataPool::FMetadataPool(UScriptStruct* InStruct)
	: Struct(InStruct)
{
	checkf(InStruct->GetMinAlignment() <= 16, TEXT("%s requires an alignment above 16 and cannot be pooled"), *InStruct->GetName());
}

FMetadataPool::FMetadataPool(FMetadataPool&& Other)
	: Struct(Other.Struct)
	, Storage(MoveTemp(Other.Storage))
	, Owners(MoveTemp(Other.Owners))
	, Count(Other.Count)
{
	Other.Count = 0;
}

FMetadataPool& FMetadataPool::operator=(FMetadataPool&& Other)
{
	if (this != &Other)
	{
		Reset();
		Struct = Other.Struct;
		Storage = MoveTemp(Other.Storage);
		Owners = MoveTemp(Other.Owners);
		Count = Other.Count;
		Other.Count = 0;
	}
	return *this;
}

FMetadataPool::~FMetadataPool()
{
	Reset();
}

void* FMetadataPool::Get(int32 Index)
{
	check(Index >= 0 && Index < Count);
	return Storage.GetData() + static_cast<SIZE_T>(Index) * Struct->GetStructureSize();
}

const void* FMetadataPool::Get(int32 Index) const
{
	check(Index >= 0 && Index < Count);
	return Storage.GetData() + static_cast<SIZE_T>(Index) * Struct->GetStructureSize();
}

void* FMetadataPool::AddDefaulted(int32 Owner)
{
	const int32 Size = Struct->GetStructureSize();
	Storage.AddUninitialized(Size);
	void* Element = Storage.GetData() + static_cast<SIZE_T>(Count) * Size;
	Struct->InitializeStruct(Element);
	Owners.Add(Owner);
	++Count;
	return Element;
}

int32 FMetadataPool::RemoveAtSwap(int32 Index)
{
	check(Index >= 0 && Index < Count);
	const int32 Size = Struct->GetStructureSize();
	const int32 Last = Count - 1;
	Struct->DestroyStruct(Get(Index));
	if (Index != Last)
	{
		// Bitwise relocation, the same assumption TArray makes about every element type
		FMemory::Memcpy(Get(Index), Get(Last), Size);
		Owners[Index] = Owners[Last];
	}
	Owners.Pop(EAllowShrinking::No);
	Storage.SetNum(Storage.Num() - Size, EAllowShrinking::No);
	--Count;
	return Index != Last ? Last : INDEX_NONE;
}

void FMetadataPool::Reset()
{
	if (Struct && Count > 0)
	{
		Struct->DestroyStruct(Storage.GetData(), Count);
	}
	Storage.Reset();
	Owners.Reset();
	Count = 0;
}

FEntityMetaDataStore::FEntityMetaDataStore()
{
	Reset();
}

FSoftObjectPath FEntityMetaDataStore::GetOuterPath(const FSoftObjectPath& Path)
{
	// The stored UTF-8 subpath: the FString accessor converts on every call
	const FUtf8StringView SubPath = Path.GetSubPathUtf8String();
	if (SubPath.IsEmpty())
	{
		return FSoftObjectPath();
	}
	int32 LastDot = INDEX_NONE;
	if (SubPath.FindLastChar('.', LastDot))
	{
		return FSoftObjectPath(Path.GetAssetPath(), FUtf8String(SubPath.Left(LastDot)));
	}
	return FSoftObjectPath::ConstructFromAssetPath(Path.GetAssetPath());
}

void FEntityMetaDataStore::ApplyPackage(const FPackageContents& Contents, FEntityMetaDataChanges* OutChanges)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FEntityMetaDataStore::ApplyPackage);

	const uint32 PackageIndex = Packages.AddRef(Contents.PackageName);

	TSet<int32> Stale;
	if (const TSet<int32>* Owned = RecordsByPackage.Find(PackageIndex))
	{
		Stale.Append(*Owned);
	}

	// A parent shares its children's asset path and its subpath is a strict prefix of theirs: shorter subpaths first adds parents
	// before their children
	TArray<int32> Order;
	TArray<int32> PathLengths;
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FEntityMetaDataStore::ApplyPackage_Sort);
		Order.Reserve(Contents.Entities.Num());
		PathLengths.Reserve(Contents.Entities.Num());
		for (int32 EntityIdx = 0; EntityIdx < Contents.Entities.Num(); ++EntityIdx)
		{
			Order.Add(EntityIdx);
			PathLengths.Add(Contents.Entities[EntityIdx].Path.GetSubPathUtf8String().Len());
		}
		Algo::StableSort(Order, [&PathLengths](int32 A, int32 B)
		{
			return PathLengths[A] < PathLengths[B];
		});
	}

	// Plan against the current records before changing anything, so the pending changes can be announced first
	struct FPlannedEntity
	{
		int32 EntityIdx = INDEX_NONE;
		/** INDEX_NONE for an entity to add. */
		int32 Slot = INDEX_NONE;
		bool bTransfer = false;
		bool bMetadataChanged = false;
		bool bChanged = false;
	};
	TArray<FPlannedEntity> Plan;
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FEntityMetaDataStore::ApplyPackage_Plan);
		Plan.Reserve(Order.Num());
		TSet<int32> PlannedSlots;
		for (const int32 EntityIdx : Order)
		{
			const FPackageEntity& Entity = Contents.Entities[EntityIdx];
			if (Entity.Path.IsNull())
			{
				continue;
			}

			// An add listed twice is planned twice: the update adds the first only
			const int32* Found = IndexByPath.Find(Entity.Path);
			if (!Found)
			{
				Plan.Add(FPlannedEntity{ EntityIdx });
				continue;
			}

			bool bAlreadyPlanned = false;
			PlannedSlots.Add(*Found, &bAlreadyPlanned);
			if (bAlreadyPlanned)
			{
				// The package lists the same path twice
				continue;
			}

			const FEntityRecord& Record = Records[*Found];
			FPlannedEntity& Planned = Plan.Add_GetRef(FPlannedEntity{ EntityIdx, *Found });
			// Saved by another package until now (externalized or internalized): this package takes it over
			Planned.bTransfer = Record.PackageIndex != PackageIndex;
			Stale.Remove(*Found);
			const uint32* ClassIndex = Classes.IndexByValue.Find(Entity.ClassPath);
			Planned.bMetadataChanged = !HasSameMetadata(*Found, Entity.Metadata);
			Planned.bChanged = Planned.bTransfer || Planned.bMetadataChanged || !ClassIndex || *ClassIndex != Record.ClassIndex
				|| Record.bExternalPackage != Entity.bExternalPackage || Record.bHasExternalChildren != Entity.bHasExternalChildren;
		}
	}

	if (ChangingEvent.IsBound())
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FEntityMetaDataStore::ApplyPackage_NotifyChanging);
		FEntityMetaDataPendingChanges Pending;
		TSet<int32> Reparenting;
		for (const FPlannedEntity& Planned : Plan)
		{
			if (Planned.Slot == INDEX_NONE)
			{
				TArray<int32> Adoptions;
				FindAdoptions(Contents.Entities[Planned.EntityIdx].Path, Adoptions);
				Reparenting.Append(Adoptions);
			}
			else if (Planned.bChanged)
			{
				Pending.Updating.Add(MakeId(Planned.Slot));
			}
		}
		for (const int32 Slot : Stale)
		{
			Pending.Removing.Add(MakeId(Slot));
			for (int32 Child = Records[Slot].FirstChild; Child != INDEX_NONE; Child = Records[Child].NextSibling)
			{
				Reparenting.Add(Child);
			}
		}
		for (const int32 Slot : Reparenting)
		{
			if (!Stale.Contains(Slot))
			{
				Pending.Reparenting.Add(MakeId(Slot));
			}
		}
		if (!Pending.IsEmpty())
		{
			ChangingEvent.Broadcast(*this, Pending);
		}
	}

	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FEntityMetaDataStore::ApplyPackage_Update);
		for (const FPlannedEntity& Planned : Plan)
		{
			const FPackageEntity& Entity = Contents.Entities[Planned.EntityIdx];
			if (Planned.Slot == INDEX_NONE)
			{
				// Absent when planned, so present now only if added for an earlier entity with this path: the first wins
				if (!IndexByPath.Contains(Entity.Path))
				{
					AddRecord(Entity, PackageIndex, OutChanges);
				}
				continue;
			}
			if (!Planned.bChanged)
			{
				continue;
			}

			const int32 Slot = Planned.Slot;
			if (Planned.bTransfer)
			{
				SetOwner(Slot, PackageIndex);
			}

			FEntityRecord& Record = Records[Slot];
			const uint32 ClassIndex = Classes.AddRef(Entity.ClassPath);
			Classes.Release(Record.ClassIndex);
			Record.ClassIndex = ClassIndex;
			Record.bExternalPackage = Entity.bExternalPackage;
			Record.bHasExternalChildren = Entity.bHasExternalChildren;
			if (Planned.bMetadataChanged)
			{
				SetMetadata(Slot, Entity.Metadata);
			}

			if (OutChanges)
			{
				OutChanges->Updated.Add(MakeId(Slot));
			}
		}
	}

	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FEntityMetaDataStore::ApplyPackage_RemoveStale);
		for (const int32 Slot : Stale)
		{
			RemoveRecord(Slot, OutChanges);
		}
	}

	if (Contents.bGatheredLive && RecordsByPackage.Contains(PackageIndex))
	{
		LivePackages.Add(Contents.PackageName);
	}
	else
	{
		LivePackages.Remove(Contents.PackageName);
	}

	// The records hold their own references
	Packages.Release(PackageIndex);

	if (OutChanges)
	{
		Private::NormalizeChanges(*OutChanges, *this);
	}
}

void FEntityMetaDataStore::RemovePackage(FName PackageName, FEntityMetaDataChanges* OutChanges)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FEntityMetaDataStore::RemovePackage);

	const uint32* PackageIndex = Packages.IndexByValue.Find(PackageName);
	const TSet<int32>* Owned = PackageIndex ? RecordsByPackage.Find(*PackageIndex) : nullptr;
	if (!Owned)
	{
		return;
	}

	const TArray<int32> Slots = Owned->Array();
	if (ChangingEvent.IsBound())
	{
		FEntityMetaDataPendingChanges Pending;
		for (const int32 Slot : Slots)
		{
			Pending.Removing.Add(MakeId(Slot));
			for (int32 Child = Records[Slot].FirstChild; Child != INDEX_NONE; Child = Records[Child].NextSibling)
			{
				if (!Owned->Contains(Child))
				{
					Pending.Reparenting.Add(MakeId(Child));
				}
			}
		}
		ChangingEvent.Broadcast(*this, Pending);
	}

	for (const int32 Slot : Slots)
	{
		RemoveRecord(Slot, OutChanges);
	}
	LivePackages.Remove(PackageName);

	if (OutChanges)
	{
		Private::NormalizeChanges(*OutChanges, *this);
	}
}

void FEntityMetaDataStore::ReplaceObjectReferences(const TMap<UObject*, UObject*>& ReplacementMap, FEntityMetaDataChanges* OutChanges)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FEntityMetaDataStore::ReplaceObjectReferences);

	if (ReplacementMap.IsEmpty())
	{
		return;
	}

	// First pass finds the affected records without touching them, so they can be announced with their old references
	TSet<int32> AffectedSlots;
	for (FMetadataPool& Pool : MetadataPools)
	{
		for (int32 Index = 0; Index < Pool.Count; ++Index)
		{
			Private::FMetadataReferenceReplacer Finder(ReplacementMap, /*bReplace*/ false);
			Finder.SerializeMetadata(Pool.Struct, Pool.Get(Index));
			if (Finder.HasFound())
			{
				AffectedSlots.Add(Pool.Owners[Index]);
			}
		}
	}
	if (AffectedSlots.IsEmpty())
	{
		return;
	}

	if (ChangingEvent.IsBound())
	{
		FEntityMetaDataPendingChanges Pending;
		for (const int32 Slot : AffectedSlots)
		{
			Pending.Updating.Add(MakeId(Slot));
		}
		ChangingEvent.Broadcast(*this, Pending);
	}

	for (FMetadataPool& Pool : MetadataPools)
	{
		for (int32 Index = 0; Index < Pool.Count; ++Index)
		{
			if (AffectedSlots.Contains(Pool.Owners[Index]))
			{
				Private::FMetadataReferenceReplacer Replacer(ReplacementMap, /*bReplace*/ true);
				Replacer.SerializeMetadata(Pool.Struct, Pool.Get(Index));
			}
		}
	}

	if (OutChanges)
	{
		for (const int32 Slot : AffectedSlots)
		{
			OutChanges->Updated.Add(MakeId(Slot));
		}
		Private::NormalizeChanges(*OutChanges, *this);
	}
}

void FEntityMetaDataStore::MarkUpdated(TConstArrayView<FEntityMetaDataId> Ids, FEntityMetaDataChanges* OutChanges)
{
	FEntityMetaDataPendingChanges Pending;
	for (const FEntityMetaDataId Id : Ids)
	{
		if (IsValid(Id))
		{
			Pending.Updating.AddUnique(Id);
		}
	}
	if (Pending.IsEmpty())
	{
		return;
	}

	ChangingEvent.Broadcast(*this, Pending);

	if (OutChanges)
	{
		OutChanges->Updated.Append(Pending.Updating);
		Private::NormalizeChanges(*OutChanges, *this);
	}
}

int32 FEntityMetaDataStore::AddRecord(const FPackageEntity& Entity, uint32 PackageIndex, FEntityMetaDataChanges* OutChanges)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FEntityMetaDataStore::AddRecord);

	int32 Slot;
	if (!FreeSlots.IsEmpty())
	{
		Slot = FreeSlots.Pop(EAllowShrinking::No);
		Records[Slot] = FEntityRecord();
	}
	else
	{
		Slot = Records.AddDefaulted();
	}
	++NumRecords;

	FEntityRecord& Record = Records[Slot];
	Record.Serial = NextSerial++;
	if (NextSerial == 0)
	{
		NextSerial = 1;
	}
	Record.Path = Entity.Path;
	Record.Name = Private::GetLeafName(Entity.Path);
	Record.ClassIndex = Classes.AddRef(Entity.ClassPath);
	Record.bExternalPackage = Entity.bExternalPackage;
	Record.bHasExternalChildren = Entity.bHasExternalChildren;
	IndexByPath.Add(Entity.Path, Slot);
	SetOwner(Slot, PackageIndex);
	SetMetadata(Slot, Entity.Metadata);

	// One walk up the outers finds the parent and the absent ancestors below it
	TArray<FSoftObjectPath, TInlineAllocator<4>> AbsentAncestors;
	const int32 Parent = FindNearestAncestor(Entity.Path, AbsentAncestors);
	Link(Parent, Slot, AbsentAncestors);
	AdoptDescendants(Slot, OutChanges);

	if (OutChanges)
	{
		OutChanges->Added.Add(MakeId(Slot));
	}
	return Slot;
}

void FEntityMetaDataStore::RemoveRecord(int32 Slot, FEntityMetaDataChanges* OutChanges)
{
	check(Records.IsValidIndex(Slot) && Records[Slot].Serial != 0);
	const FEntityMetaDataId Id = MakeId(Slot);

	// Children saved by other packages stay: they hang under the nearest remaining ancestor until their own package reports
	const int32 Parent = Records[Slot].Parent;
	while (Records[Slot].FirstChild != INDEX_NONE)
	{
		const int32 Child = Records[Slot].FirstChild;
		Unlink(Child);
		Link(Parent, Child);
		if (OutChanges)
		{
			OutChanges->Reparented.Add(MakeId(Child));
		}
	}

	Unlink(Slot);
	IndexByPath.Remove(Records[Slot].Path);
	ClearMetadata(Slot);
	ClearOwner(Slot);
	Classes.Release(Records[Slot].ClassIndex);

	Records[Slot] = FEntityRecord();
	FreeSlots.Add(Slot);
	--NumRecords;

	if (OutChanges)
	{
		OutChanges->Removed.Add(Id);
	}
}

void FEntityMetaDataStore::SetOwner(int32 Slot, uint32 PackageIndex)
{
	ClearOwner(Slot);
	FEntityRecord& Record = Records[Slot];
	Record.PackageIndex = Packages.AddRef(Packages.Values[PackageIndex]);
	RecordsByPackage.FindOrAdd(PackageIndex).Add(Slot);
}

void FEntityMetaDataStore::ClearOwner(int32 Slot)
{
	FEntityRecord& Record = Records[Slot];
	if (Record.PackageIndex == FEntityRecord::NoPackage)
	{
		return;
	}

	TSet<int32>& Owned = RecordsByPackage.FindChecked(Record.PackageIndex);
	Owned.Remove(Slot);
	if (Owned.IsEmpty())
	{
		RecordsByPackage.Remove(Record.PackageIndex);
	}
	Packages.Release(Record.PackageIndex);
	Record.PackageIndex = FEntityRecord::NoPackage;
}

void FEntityMetaDataStore::Link(int32 Parent, int32 Slot)
{
	Link(Parent, Slot, {});
	ForEachAbsentAncestor(Slot, [this, Slot](const FSoftObjectPath& AncestorPath)
	{
		RecordsByAbsentAncestor.Add(AncestorPath, Slot);
	});
}

void FEntityMetaDataStore::Link(int32 Parent, int32 Slot, TConstArrayView<FSoftObjectPath> AbsentAncestors)
{
	FEntityRecord& Record = Records[Slot];
	Record.Parent = Parent;
	int32& First = Parent == INDEX_NONE ? FirstRoot : Records[Parent].FirstChild;
	int32& Last = Parent == INDEX_NONE ? LastRoot : Records[Parent].LastChild;
	Record.PrevSibling = Last;
	Record.NextSibling = INDEX_NONE;
	if (Last != INDEX_NONE)
	{
		Records[Last].NextSibling = Slot;
	}
	else
	{
		First = Slot;
	}
	Last = Slot;
	if (Parent == INDEX_NONE)
	{
		++RootCount;
	}

	for (const FSoftObjectPath& AncestorPath : AbsentAncestors)
	{
		RecordsByAbsentAncestor.Add(AncestorPath, Slot);
	}
}

void FEntityMetaDataStore::Unlink(int32 Slot)
{
	ForEachAbsentAncestor(Slot, [this, Slot](const FSoftObjectPath& AncestorPath)
	{
		RecordsByAbsentAncestor.RemoveSingle(AncestorPath, Slot);
	});

	FEntityRecord& Record = Records[Slot];
	const int32 Parent = Record.Parent;
	int32& First = Parent == INDEX_NONE ? FirstRoot : Records[Parent].FirstChild;
	int32& Last = Parent == INDEX_NONE ? LastRoot : Records[Parent].LastChild;
	if (Record.PrevSibling != INDEX_NONE)
	{
		Records[Record.PrevSibling].NextSibling = Record.NextSibling;
	}
	else
	{
		First = Record.NextSibling;
	}
	if (Record.NextSibling != INDEX_NONE)
	{
		Records[Record.NextSibling].PrevSibling = Record.PrevSibling;
	}
	else
	{
		Last = Record.PrevSibling;
	}
	if (Parent == INDEX_NONE)
	{
		--RootCount;
	}
	Record.Parent = INDEX_NONE;
	Record.PrevSibling = INDEX_NONE;
	Record.NextSibling = INDEX_NONE;
}

void FEntityMetaDataStore::ForEachAbsentAncestor(int32 Slot, TFunctionRef<void(const FSoftObjectPath& AncestorPath)> Visitor) const
{
	const FEntityRecord& Record = Records[Slot];
	const FSoftObjectPath* ParentPath = Record.Parent != INDEX_NONE ? &Records[Record.Parent].Path : nullptr;
	for (FSoftObjectPath OuterPath = GetOuterPath(Record.Path); !OuterPath.IsNull(); OuterPath = GetOuterPath(OuterPath))
	{
		if (ParentPath && OuterPath == *ParentPath)
		{
			break;
		}
		Visitor(OuterPath);
	}
}

void FEntityMetaDataStore::FindAdoptions(const FSoftObjectPath& Path, TArray<int32>& OutSlots) const
{
	// A record lists Path among its absent ancestors only if Path lies between it and its parent, with no record in between
	RecordsByAbsentAncestor.MultiFind(Path, OutSlots);
}

void FEntityMetaDataStore::AdoptDescendants(int32 Slot, FEntityMetaDataChanges* OutChanges)
{
	TArray<int32> Adopted;
	FindAdoptions(Records[Slot].Path, Adopted);
	for (const int32 Child : Adopted)
	{
		if (Child == Slot)
		{
			continue;
		}
		Unlink(Child);
		Link(Slot, Child);
		if (OutChanges)
		{
			OutChanges->Reparented.Add(MakeId(Child));
		}
	}
}

int32 FEntityMetaDataStore::FindNearestAncestor(const FSoftObjectPath& Path, TArray<FSoftObjectPath, TInlineAllocator<4>>& OutAbsentAncestors) const
{
	// The same outers ForEachAbsentAncestor visits once the record is linked under the result
	OutAbsentAncestors.Reset();
	for (FSoftObjectPath OuterPath = GetOuterPath(Path); !OuterPath.IsNull(); OuterPath = GetOuterPath(OutAbsentAncestors.Last()))
	{
		if (const int32* Found = IndexByPath.Find(OuterPath))
		{
			return *Found;
		}
		OutAbsentAncestors.Add(MoveTemp(OuterPath));
	}
	return INDEX_NONE;
}

bool FEntityMetaDataStore::HasSameMetadata(int32 Slot, const TArray<FPackageMetadataStruct>& Metadata) const
{
	const FEntityRecord& Record = Records[Slot];
	if (Record.Metadata.Num() != Metadata.Num())
	{
		return false;
	}

	for (int32 MetadataIdx = 0; MetadataIdx < Metadata.Num(); ++MetadataIdx)
	{
		const FMetadataRef& Ref = Record.Metadata[MetadataIdx];
		const FMetadataPool& Pool = MetadataPools[Ref.Pool];
		const FInstancedStruct& Value = Metadata[MetadataIdx].Value;
		if (Pool.Struct != Value.GetScriptStruct() || !Pool.Struct->CompareScriptStruct(Pool.Get(Ref.Index), Value.GetMemory(), PPF_None))
		{
			return false;
		}
	}

	// Unresolved references are part of what was read: a reference that became resolvable, or that now names another object
	// (two unloaded objects both read as null), is a change too. Their order is not: releasing references can reorder them.
	TArray<TPair<uint16, FSoftObjectPath>> Unresolved;
	UnresolvedObjectPaths.MultiFind(Slot, Unresolved);
	for (int32 MetadataIdx = 0; MetadataIdx < Metadata.Num(); ++MetadataIdx)
	{
		const uint16 PoolIndex = Record.Metadata[MetadataIdx].Pool;
		for (const FSoftObjectPath& Path : Metadata[MetadataIdx].UnresolvedObjectPaths)
		{
			const int32 Found = Unresolved.IndexOfByKey(TPair<uint16, FSoftObjectPath>(PoolIndex, Path));
			if (Found == INDEX_NONE)
			{
				return false;
			}
			Unresolved.RemoveAtSwap(Found, EAllowShrinking::No);
		}
	}
	return Unresolved.IsEmpty();
}

void FEntityMetaDataStore::SetMetadata(int32 Slot, const TArray<FPackageMetadataStruct>& Metadata)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FEntityMetaDataStore::SetMetadata);

	ClearMetadata(Slot);

	for (const FPackageMetadataStruct& MetadataStruct : Metadata)
	{
		UScriptStruct* Struct = const_cast<UScriptStruct*>(MetadataStruct.Value.GetScriptStruct());
		if (!Struct || !ensureMsgf(Struct->GetMinAlignment() <= 16, TEXT("%s requires an alignment above 16, its metadata is skipped"), *Struct->GetName()))
		{
			continue;
		}

		const uint16 PoolIndex = FindOrAddPool(Struct);
		FMetadataPool& Pool = MetadataPools[PoolIndex];
		Struct->CopyScriptStruct(Pool.AddDefaulted(Slot), MetadataStruct.Value.GetMemory());
		Records[Slot].Metadata.Add(FMetadataRef{ PoolIndex, static_cast<uint32>(Pool.Count - 1) });

		for (const FSoftObjectPath& UnresolvedPath : MetadataStruct.UnresolvedObjectPaths)
		{
			UnresolvedObjectPaths.Add(Slot, TPair<uint16, FSoftObjectPath>(PoolIndex, UnresolvedPath));
		}
	}
}

void FEntityMetaDataStore::ClearMetadata(int32 Slot)
{
	// Read the refs back each time: removing an element can move another element of this record into its place
	FEntityRecord& Record = Records[Slot];
	for (int32 RefIdx = 0; RefIdx < Record.Metadata.Num(); ++RefIdx)
	{
		const FMetadataRef Ref = Record.Metadata[RefIdx];
		FMetadataPool& Pool = MetadataPools[Ref.Pool];
		const int32 MovedFrom = Pool.RemoveAtSwap(Ref.Index);
		if (MovedFrom == INDEX_NONE)
		{
			continue;
		}

		for (FMetadataRef& OwnerRef : Records[Pool.Owners[Ref.Index]].Metadata)
		{
			if (OwnerRef.Pool == Ref.Pool && OwnerRef.Index == static_cast<uint32>(MovedFrom))
			{
				OwnerRef.Index = Ref.Index;
				break;
			}
		}
	}
	Record.Metadata.Reset();
	UnresolvedObjectPaths.Remove(Slot);
}

uint16 FEntityMetaDataStore::FindOrAddPool(UScriptStruct* Struct)
{
	if (const uint16* Found = PoolByStruct.Find(Struct))
	{
		return *Found;
	}
	const uint16 Index = IntCastChecked<uint16>(MetadataPools.Emplace(Struct));
	PoolByStruct.Add(Struct, Index);
	return Index;
}

int32 FEntityMetaDataStore::NumMetadataStructs() const
{
	int32 Count = 0;
	for (const FMetadataPool& Pool : MetadataPools)
	{
		Count += Pool.Count;
	}
	return Count;
}

FEntityMetaDataId FEntityMetaDataStore::GetParent(FEntityMetaDataId Id) const
{
	const int32 Parent = GetRecord(Id).Parent;
	return Parent != INDEX_NONE ? MakeId(Parent) : FEntityMetaDataId();
}

FName FEntityMetaDataStore::GetPackageName(FEntityMetaDataId Id) const
{
	return Packages.Values[GetRecord(Id).PackageIndex];
}

FString FEntityMetaDataStore::GetPackageFilename(FEntityMetaDataId Id) const
{
	FString Filename;
	FPackageName::DoesPackageExist(GetPackageName(Id).ToString(), &Filename);
	return Filename;
}

const FTopLevelAssetPath& FEntityMetaDataStore::GetClassPath(FEntityMetaDataId Id) const
{
	return Classes.Values[GetRecord(Id).ClassIndex];
}

const void* FEntityMetaDataStore::GetMetadata(const FMetadataRef& Ref) const
{
	return MetadataPools[Ref.Pool].Get(Ref.Index);
}

const UScriptStruct* FEntityMetaDataStore::GetMetadataStruct(const FMetadataRef& Ref) const
{
	return MetadataPools[Ref.Pool].Struct;
}

const void* FEntityMetaDataStore::FindMetadata(FEntityMetaDataId Id, const UScriptStruct* Struct) const
{
	for (const FMetadataRef& Ref : GetMetadataRefs(Id))
	{
		if (MetadataPools[Ref.Pool].Struct == Struct)
		{
			return MetadataPools[Ref.Pool].Get(Ref.Index);
		}
	}
	return nullptr;
}

void FEntityMetaDataStore::GetUnresolvedObjectPaths(FEntityMetaDataId Id, const UScriptStruct* Struct, TArray<FSoftObjectPath>& OutPaths) const
{
	if (!IsValid(Id))
	{
		return;
	}

	const uint16* PoolIndex = PoolByStruct.Find(Struct);
	if (!PoolIndex)
	{
		return;
	}

	for (auto It = UnresolvedObjectPaths.CreateConstKeyIterator(Id.Index); It; ++It)
	{
		if (It.Value().Key == *PoolIndex)
		{
			OutPaths.Add(It.Value().Value);
		}
	}
}

FEntityMetaDataId FEntityMetaDataStore::FindEntity(const FSoftObjectPath& EntityPath) const
{
	const int32* Found = IndexByPath.Find(EntityPath);
	return Found ? MakeId(*Found) : FEntityMetaDataId();
}

bool FEntityMetaDataStore::HasPackage(FName PackageName) const
{
	const uint32* PackageIndex = Packages.IndexByValue.Find(PackageName);
	return PackageIndex && RecordsByPackage.Contains(*PackageIndex);
}

bool FEntityMetaDataStore::WasPackageGatheredLive(FName PackageName) const
{
	return LivePackages.Contains(PackageName);
}

void FEntityMetaDataStore::ForEachEntityInPackage(FName PackageName, TFunctionRef<void(FEntityMetaDataId Id)> Visitor) const
{
	const uint32* PackageIndex = Packages.IndexByValue.Find(PackageName);
	if (const TSet<int32>* Owned = PackageIndex ? RecordsByPackage.Find(*PackageIndex) : nullptr)
	{
		for (const int32 Slot : *Owned)
		{
			Visitor(MakeId(Slot));
		}
	}
}

void FEntityMetaDataStore::ForEachRoot(TFunctionRef<void(FEntityMetaDataId Id)> Visitor) const
{
	for (int32 Slot = FirstRoot; Slot != INDEX_NONE; Slot = Records[Slot].NextSibling)
	{
		Visitor(MakeId(Slot));
	}
}

void FEntityMetaDataStore::ForEachChild(FEntityMetaDataId Id, TFunctionRef<void(FEntityMetaDataId Child)> Visitor) const
{
	for (int32 Slot = GetRecord(Id).FirstChild; Slot != INDEX_NONE; Slot = Records[Slot].NextSibling)
	{
		Visitor(MakeId(Slot));
	}
}

void FEntityMetaDataStore::ForEachEntity(TFunctionRef<void(FEntityMetaDataId Id)> Visitor) const
{
	for (int32 Slot = 0; Slot < Records.Num(); ++Slot)
	{
		if (Records[Slot].Serial != 0)
		{
			Visitor(MakeId(Slot));
		}
	}
}

void FEntityMetaDataStore::ForEachEntityDepthFirst(TFunctionRef<void(FEntityMetaDataId Id, int32 Depth)> Visitor) const
{
	// Children are pushed last to first so they pop in sibling order
	TArray<TPair<int32, int32>, TInlineAllocator<64>> Stack;
	for (int32 Slot = LastRoot; Slot != INDEX_NONE; Slot = Records[Slot].PrevSibling)
	{
		Stack.Emplace(Slot, 0);
	}

	while (!Stack.IsEmpty())
	{
		const TPair<int32, int32> Entry = Stack.Pop(EAllowShrinking::No);
		Visitor(MakeId(Entry.Key), Entry.Value);
		for (int32 Child = Records[Entry.Key].LastChild; Child != INDEX_NONE; Child = Records[Child].PrevSibling)
		{
			Stack.Emplace(Child, Entry.Value + 1);
		}
	}
}

void FEntityMetaDataStore::ForEachInSubtree(FEntityMetaDataId Id, TFunctionRef<void(FEntityMetaDataId Descendant)> Visitor) const
{
	if (!IsValid(Id))
	{
		return;
	}

	TArray<int32, TInlineAllocator<64>> Stack;
	Stack.Add(Id.Index);
	while (!Stack.IsEmpty())
	{
		const int32 Slot = Stack.Pop(EAllowShrinking::No);
		Visitor(MakeId(Slot));
		for (int32 Child = Records[Slot].LastChild; Child != INDEX_NONE; Child = Records[Child].PrevSibling)
		{
			Stack.Add(Child);
		}
	}
}

void FEntityMetaDataStore::AddReferencedObjects(FReferenceCollector& Collector, const UObject* Owner)
{
	// Only the metadata types: the store mirrors packages on disk and keeps none of the objects its metadata references alive
	for (FMetadataPool& Pool : MetadataPools)
	{
		Collector.AddReferencedObject(Pool.Struct, Owner);
	}
}

void FEntityMetaDataStore::ReleaseUnreachableReferences()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FEntityMetaDataStore::ReleaseUnreachableReferences);

	TArray<FSoftObjectPath> ReleasedPaths;
	for (int32 PoolIdx = 0; PoolIdx < MetadataPools.Num(); ++PoolIdx)
	{
		FMetadataPool& Pool = MetadataPools[PoolIdx];
		if (!Pool.Struct->RefLink && !(Pool.Struct->StructFlags & STRUCT_SerializeNative))
		{
			// No object reference the serialization below could visit
			continue;
		}

		for (int32 Index = 0; Index < Pool.Count; ++Index)
		{
			ReleasedPaths.Reset();
			Private::FUnreachableReferenceReleaser Releaser(ReleasedPaths);
			Releaser.SerializeMetadata(Pool.Struct, Pool.Get(Index));
			for (FSoftObjectPath& Path : ReleasedPaths)
			{
				UnresolvedObjectPaths.Add(Pool.Owners[Index], TPair<uint16, FSoftObjectPath>(static_cast<uint16>(PoolIdx), MoveTemp(Path)));
			}
		}
	}
}

void FEntityMetaDataStore::Reset()
{
	Records.Reset();
	FreeSlots.Reset();
	NumRecords = 0;
	FirstRoot = INDEX_NONE;
	LastRoot = INDEX_NONE;
	RootCount = 0;
	Packages.Reset();
	Classes.Reset();
	RecordsByPackage.Reset();
	LivePackages.Reset();
	MetadataPools.Reset();
	PoolByStruct.Reset();
	IndexByPath.Reset();
	RecordsByAbsentAncestor.Reset();
	UnresolvedObjectPaths.Reset();

	// Index 0 of the class table is the unknown class, referenced forever
	Classes.AddRef(FTopLevelAssetPath());
}

SIZE_T FEntityMetaDataStore::GetAllocatedSize() const
{
	SIZE_T Size = Records.GetAllocatedSize() + FreeSlots.GetAllocatedSize() + Packages.GetAllocatedSize() + Classes.GetAllocatedSize()
		+ RecordsByPackage.GetAllocatedSize() + LivePackages.GetAllocatedSize() + MetadataPools.GetAllocatedSize() + PoolByStruct.GetAllocatedSize()
		+ IndexByPath.GetAllocatedSize() + RecordsByAbsentAncestor.GetAllocatedSize() + UnresolvedObjectPaths.GetAllocatedSize();
	for (const FEntityRecord& Record : Records)
	{
		Size += Record.Metadata.GetAllocatedSize() + Record.Path.GetSubPathUtf8String().GetAllocatedSize();
	}
	for (const TPair<uint32, TSet<int32>>& Pair : RecordsByPackage)
	{
		Size += Pair.Value.GetAllocatedSize();
	}
	for (const FMetadataPool& Pool : MetadataPools)
	{
		Size += Pool.Storage.GetAllocatedSize() + Pool.Owners.GetAllocatedSize();
	}
	return Size;
}

} // namespace UE::EntityMetaData
