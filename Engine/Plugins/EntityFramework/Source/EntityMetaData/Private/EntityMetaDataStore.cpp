// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityMetaDataStore.h"

#include "Algo/Sort.h"
#include "Algo/StableSort.h"
#include "Algo/Unique.h"
#include "Containers/Set.h"
#include "Misc/EditorPathHelper.h"
#include "Misc/PackageName.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "UObject/LazyObjectPtr.h"
#include "UObject/PropertyPortFlags.h"
#include "UObject/PropertyVisitor.h"
#include "UObject/SoftObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"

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

	/** One object reference of a metadata struct, as VisitReferences reports it. */
	struct FMetadataReference
	{
		enum class EKind : uint8
		{
			Hard,
			Weak,
			/** A soft (or lazy) pointer: references an object only while it resolves. */
			Soft,
			Interface,
		};

		const FProperty* Property = nullptr;
		void* Value = nullptr;
		EKind Kind = EKind::Hard;

		/** The referenced object: for a soft pointer, the object it resolves to now. */
		UObject* Get() const
		{
			switch (Kind)
			{
			case EKind::Weak:
				// Even if garbage: an object can be replaced after it was marked
				return FWeakObjectProperty::GetPropertyValue(Value).Get(/*bEvenIfGarbage*/ true);
			case EKind::Interface:
				return FInterfaceProperty::GetPropertyValue(Value).GetObject();
			default:
				return CastFieldChecked<FObjectPropertyBase>(Property)->GetObjectPropertyValue(Value);
			}
		}

		/** Whether a soft pointer names no object at all. */
		bool IsNullSoftPointer() const
		{
			if (Property->IsA<FSoftObjectProperty>())
			{
				return FSoftObjectProperty::GetPropertyValue(Value).IsNull();
			}
			return FLazyObjectProperty::GetPropertyValue(Value).IsNull();
		}

		void Set(UObject* Object) const
		{
			if (Kind == EKind::Interface)
			{
				FScriptInterface* Interface = FInterfaceProperty::GetPropertyValuePtr(Value);
				Interface->SetObject(Object);
				Interface->SetInterface(Object ? Object->GetInterfaceAddress(CastFieldChecked<FInterfaceProperty>(Property)->InterfaceClass) : nullptr);
			}
			else if (Property->IsA<FSoftObjectProperty>())
			{
				// Keeps the path as written when it already names the object, like reference replacement archives do
				FSoftObjectPtr* SoftPointer = FSoftObjectProperty::GetPropertyValuePtr(Value);
				const FSoftObjectPath ObjectPath = FEditorPathHelper::GetEditorPath(Object);
				if (ObjectPath == SoftPointer->GetUniqueID())
				{
					SoftPointer->ResetWeakPtr();
				}
				else
				{
					*SoftPointer = ObjectPath;
				}
			}
			else if (!Object && Property->IsA<FObjectProperty>())
			{
				// Written directly: the setter refuses null on a non-nullable property, which would keep the old object
				*FObjectProperty::GetPropertyValuePtr(Value) = nullptr;
			}
			else
			{
				const FObjectPropertyBase* ObjectProperty = CastFieldChecked<FObjectPropertyBase>(Property);
				UObject* const Previous = ObjectProperty->GetObjectPropertyValue(Value);
				ObjectProperty->SetObjectPropertyValue(Value, Object);
				// Clears an object the property cannot hold, as serializing through a replacement archive does
				ObjectProperty->CheckValidObject(Value, Previous);
			}
		}
	};

	/**
	 * Visits the object references a metadata struct holds through its reflected properties: UStruct::Visit over the reference
	 * properties, which skips the rest of the struct. Members that are not serialized are not references, nor are the objects
	 * of delegates. Structured metadata does not support native serialization, so the properties are all there is.
	 */
	template <typename FuncType>
	static void VisitReferences(UScriptStruct* Struct, void* Memory, FuncType&& Func)
	{
		Struct->Visit(Memory, [&Func](const FPropertyVisitorContext& Context)
		{
			const FPropertyVisitorInfo& Info = Context.Path.Top();
			const FProperty* Property = Info.Property;
			if (Info.ParentStructType && Property->HasAnyPropertyFlags(CPF_SkipSerialization))
			{
				return EPropertyVisitorControlFlow::StepOver;
			}

			if (Property->IsA<FObjectPropertyBase>())
			{
				const FMetadataReference::EKind Kind = Property->IsA<FWeakObjectProperty>() ? FMetadataReference::EKind::Weak
					: (Property->IsA<FSoftObjectProperty>() || Property->IsA<FLazyObjectProperty>()) ? FMetadataReference::EKind::Soft
					: FMetadataReference::EKind::Hard;
				Func(FMetadataReference{ Property, Context.Data.PropertyData, Kind });
				// Not into the properties of the referenced object
				return EPropertyVisitorControlFlow::StepOver;
			}
			if (Property->IsA<FInterfaceProperty>())
			{
				Func(FMetadataReference{ Property, Context.Data.PropertyData, FMetadataReference::EKind::Interface });
				return EPropertyVisitorControlFlow::StepOver;
			}
			return EPropertyVisitorControlFlow::StepInto;
		}, FPropertyVisitorContext::EScope::ObjectRefs);
	}

	/**
	 * Collects the objects a metadata struct references by hard or weak pointer, possibly more than once. Returns whether it
	 * holds a soft pointer: these reference an object whenever they resolve, which can change later, and are not collected.
	 */
	static bool CollectReferences(UScriptStruct* Struct, void* Memory, TArray<const UObject*, TInlineAllocator<8>>& OutObjects)
	{
		bool bHasSoftPointer = false;
		VisitReferences(Struct, Memory, [&OutObjects, &bHasSoftPointer](const FMetadataReference& Reference)
		{
			if (Reference.Kind == FMetadataReference::EKind::Soft)
			{
				bHasSoftPointer |= !Reference.IsNullSoftPointer();
			}
			else if (const UObject* Object = Reference.Get())
			{
				OutObjects.Add(Object);
			}
		});
		return bHasSoftPointer;
	}

	/** Whether a metadata struct references an object of the replacement map. */
	static bool ReferencesReplacedObject(UScriptStruct* Struct, void* Memory, const TMap<UObject*, UObject*>& ReplacementMap)
	{
		bool bFound = false;
		VisitReferences(Struct, Memory, [&ReplacementMap, &bFound](const FMetadataReference& Reference)
		{
			const UObject* Object = Reference.Get();
			bFound |= Object && ReplacementMap.Contains(Object);
		});
		return bFound;
	}

	/** Applies a replacement map to the references of a metadata struct. */
	static void ReplaceReferences(UScriptStruct* Struct, void* Memory, const TMap<UObject*, UObject*>& ReplacementMap)
	{
		VisitReferences(Struct, Memory, [&ReplacementMap](const FMetadataReference& Reference)
		{
			UObject* const Object = Reference.Get();
			UObject* const* Replacement = Object ? ReplacementMap.Find(Object) : nullptr;
			// A soft pointer keeps its path when the object is replaced by nothing
			if (Replacement && (*Replacement || Reference.Kind != FMetadataReference::EKind::Soft))
			{
				Reference.Set(*Replacement);
			}
		});
	}

	/**
	 * Clears the hard references of a metadata struct to objects the garbage collector found unreachable, keeping their paths: what a
	 * read of the package gives when those objects are not loaded. Weak and soft references are left to clear themselves.
	 */
	static void ReleaseUnreachableReferences(UScriptStruct* Struct, void* Memory, TArray<FSoftObjectPath>& OutReleasedPaths)
	{
		VisitReferences(Struct, Memory, [&OutReleasedPaths](const FMetadataReference& Reference)
		{
			if (Reference.Kind == FMetadataReference::EKind::Hard || Reference.Kind == FMetadataReference::EKind::Interface)
			{
				const UObject* Object = Reference.Get();
				if (Object && Object->IsUnreachable())
				{
					OutReleasedPaths.Emplace(Object);
					Reference.Set(nullptr);
				}
			}
		});
	}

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

	// Only the records referencing a replaced object, and those of the pools that are not indexed, can be affected
	TSet<int32> CandidateSlots;
	if (!ReferencersByObject.IsEmpty())
	{
		for (const TPair<UObject*, UObject*>& Replacement : ReplacementMap)
		{
			if (const TSet<int32>* Referencers = ReferencersByObject.Find(Replacement.Key))
			{
				CandidateSlots.Append(*Referencers);
			}
		}
	}
	for (const uint16 PoolIdx : UnindexedPools)
	{
		CandidateSlots.Append(MetadataPools[PoolIdx].Owners);
	}
	if (CandidateSlots.IsEmpty())
	{
		return;
	}

	// First pass finds the affected records without touching them, so they can be announced with their old references
	struct FAffectedRecord
	{
		int32 Slot = INDEX_NONE;
		/** First metadata struct holding a replaced object, in pool order. */
		FMetadataRef First;
	};
	auto IsBefore = [](const FMetadataRef& A, const FMetadataRef& B)
	{
		return A.Pool != B.Pool ? A.Pool < B.Pool : A.Index < B.Index;
	};
	TArray<FAffectedRecord> AffectedRecords;
	for (const int32 Slot : CandidateSlots)
	{
		const FMetadataRef* First = nullptr;
		for (const FMetadataRef& Ref : Records[Slot].Metadata)
		{
			FMetadataPool& Pool = MetadataPools[Ref.Pool];
			if (Private::ReferencesReplacedObject(Pool.Struct, Pool.Get(Ref.Index), ReplacementMap) && (!First || IsBefore(Ref, *First)))
			{
				First = &Ref;
			}
		}
		if (First)
		{
			AffectedRecords.Add(FAffectedRecord{ Slot, *First });
		}
	}
	if (AffectedRecords.IsEmpty())
	{
		return;
	}

	// Reported in the order a walk of the pools finds them
	AffectedRecords.Sort([&IsBefore](const FAffectedRecord& A, const FAffectedRecord& B)
	{
		return IsBefore(A.First, B.First);
	});

	if (ChangingEvent.IsBound())
	{
		FEntityMetaDataPendingChanges Pending;
		for (const FAffectedRecord& Affected : AffectedRecords)
		{
			Pending.Updating.Add(MakeId(Affected.Slot));
		}
		ChangingEvent.Broadcast(*this, Pending);
	}

	for (const FAffectedRecord& Affected : AffectedRecords)
	{
		UnindexReferences(Affected.Slot);
		for (const FMetadataRef& Ref : Records[Affected.Slot].Metadata)
		{
			FMetadataPool& Pool = MetadataPools[Ref.Pool];
			Private::ReplaceReferences(Pool.Struct, Pool.Get(Ref.Index), ReplacementMap);
		}
		IndexReferences(Affected.Slot);
	}

	if (OutChanges)
	{
		for (const FAffectedRecord& Affected : AffectedRecords)
		{
			OutChanges->Updated.Add(MakeId(Affected.Slot));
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

	IndexReferences(Slot);
}

void FEntityMetaDataStore::ClearMetadata(int32 Slot)
{
	UnindexReferences(Slot);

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

void FEntityMetaDataStore::GatherReferencedObjects(int32 Slot, TArray<const UObject*, TInlineAllocator<8>>& OutObjects)
{
	for (const FMetadataRef& Ref : Records[Slot].Metadata)
	{
		FMetadataPool& Pool = MetadataPools[Ref.Pool];
		if (Private::CollectReferences(Pool.Struct, Pool.Get(Ref.Index), OutObjects))
		{
			UnindexedPools.Add(Ref.Pool);
		}
	}
	// By pointer: TArray::Sort would dereference the objects and compare their names
	Algo::Sort(OutObjects);
	OutObjects.SetNum(Algo::Unique(OutObjects));
}

void FEntityMetaDataStore::IndexReferences(int32 Slot)
{
	TArray<const UObject*, TInlineAllocator<8>> Objects;
	GatherReferencedObjects(Slot, Objects);
	for (const UObject* Object : Objects)
	{
		ReferencersByObject.FindOrAdd(Object).Add(Slot);
	}
}

void FEntityMetaDataStore::UnindexReferences(int32 Slot)
{
	if (ReferencersByObject.IsEmpty())
	{
		return;
	}

	TArray<const UObject*, TInlineAllocator<8>> Objects;
	GatherReferencedObjects(Slot, Objects);
	for (const UObject* Object : Objects)
	{
		// Absent for a weakly referenced object that ReleaseUnreachableReferences already dropped
		if (TSet<int32>* Referencers = ReferencersByObject.Find(Object))
		{
			Referencers->Remove(Slot);
			if (Referencers->IsEmpty())
			{
				ReferencersByObject.Remove(Object);
			}
		}
	}
}

void FEntityMetaDataStore::GetReferencers(const UObject* Object, TArray<FEntityMetaDataId>& OutIds) const
{
	if (const TSet<int32>* Referencers = ReferencersByObject.Find(Object))
	{
		TArray<int32> Slots = Referencers->Array();
		Slots.Sort();
		for (const int32 Slot : Slots)
		{
			OutIds.Add(MakeId(Slot));
		}
	}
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

	// The index goes first: these objects are about to be destroyed, and weak references to them clear themselves
	TArray<int32> Slots;
	for (auto It = ReferencersByObject.CreateIterator(); It; ++It)
	{
		if (It.Key()->IsUnreachable())
		{
			Slots.Append(It.Value().Array());
			It.RemoveCurrent();
		}
	}
	if (Slots.IsEmpty())
	{
		return;
	}

	Slots.Sort();
	Slots.SetNum(Algo::Unique(Slots));

	TArray<FSoftObjectPath> ReleasedPaths;
	for (const int32 Slot : Slots)
	{
		for (const FMetadataRef& Ref : Records[Slot].Metadata)
		{
			FMetadataPool& Pool = MetadataPools[Ref.Pool];
			ReleasedPaths.Reset();
			Private::ReleaseUnreachableReferences(Pool.Struct, Pool.Get(Ref.Index), ReleasedPaths);
			for (FSoftObjectPath& Path : ReleasedPaths)
			{
				UnresolvedObjectPaths.Add(Slot, TPair<uint16, FSoftObjectPath>(Ref.Pool, MoveTemp(Path)));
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
	ReferencersByObject.Reset();
	UnindexedPools.Reset();

	// Index 0 of the class table is the unknown class, referenced forever
	Classes.AddRef(FTopLevelAssetPath());
}

SIZE_T FEntityMetaDataStore::GetAllocatedSize() const
{
	SIZE_T Size = Records.GetAllocatedSize() + FreeSlots.GetAllocatedSize() + Packages.GetAllocatedSize() + Classes.GetAllocatedSize()
		+ RecordsByPackage.GetAllocatedSize() + LivePackages.GetAllocatedSize() + MetadataPools.GetAllocatedSize() + PoolByStruct.GetAllocatedSize()
		+ IndexByPath.GetAllocatedSize() + RecordsByAbsentAncestor.GetAllocatedSize() + UnresolvedObjectPaths.GetAllocatedSize()
		+ ReferencersByObject.GetAllocatedSize() + UnindexedPools.GetAllocatedSize();
	for (const TPair<const UObject*, TSet<int32>>& Pair : ReferencersByObject)
	{
		Size += Pair.Value.GetAllocatedSize();
	}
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
