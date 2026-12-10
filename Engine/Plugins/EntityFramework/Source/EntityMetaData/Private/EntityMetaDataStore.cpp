// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityMetaDataStore.h"

#include "Algo/Count.h"
#include "Algo/Sort.h"
#include "Algo/StableSort.h"
#include "Algo/Unique.h"
#include "Containers/Set.h"
#include "MetaData/GeneratedStructs/EntityMetaDataGeneratedStructs.h"
#include "EntityMetaDataLog.h"
#include "MetaData/Record/EntityMetaDataRecord.h"
#include "Entity.h"
#include "Misc/EditorPathHelper.h"
#include "Misc/PackageName.h"
#include "Misc/StringBuilder.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "UObject/LazyObjectPtr.h"
#include "UObject/PropertyPortFlags.h"
#include "UObject/PropertyVisitor.h"
#include "UObject/SoftObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"

namespace UE::EntityMetaData
{

FString LexToString(EIssue InIssues)
{
	TStringBuilder<128> Out;

	auto Append = [&Out, InIssues](EIssue Flag, const TCHAR* Name)
	{
		if (!EnumHasAnyFlags(InIssues, Flag))
		{
			return;
		}
		if (Out.Len() > 0)
		{
			Out << TEXT(", ");
		}
		Out << Name;
	};

	Append(EIssue::BaseUnavailable, TEXT("BaseUnavailable"));
	Append(EIssue::DuplicateMetadata, TEXT("DuplicateMetadata"));
	Append(EIssue::NotRepresentable, TEXT("NotRepresentable"));
	Append(EIssue::StaleRecord, TEXT("StaleRecord"));
	Append(EIssue::TemplateChildMissing, TEXT("TemplateChildMissing"));
	Append(EIssue::InheritsStaleRecord, TEXT("InheritsStaleRecord"));
	Append(EIssue::RecordMissing, TEXT("RecordMissing"));
	Append(EIssue::ClassMissing, TEXT("ClassMissing"));
	Append(EIssue::PlaceholderClass, TEXT("PlaceholderClass"));
	Append(EIssue::MeshNotFromAsset, TEXT("MeshNotFromAsset"));
	Append(EIssue::RecordMappingDrift, TEXT("RecordMappingDrift"));
	Append(EIssue::RecordRulesRefused, TEXT("RecordRulesRefused"));
	Append(EIssue::UnrecordedValueSet, TEXT("UnrecordedValueSet"));
	Append(EIssue::MetaDataUnreadable, TEXT("MetaDataUnreadable"));

	return Out.Len() > 0 ? FString(Out.ToString()) : FString(TEXT("None"));
}

namespace Private
{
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

	/**
	 * Cleans a change set before it is reported, so each entity is listed once, in the list that describes it best.
	 * An entity added and removed in the same update is dropped from both lists: its id is no longer valid, and there is nothing to report.
	 * Removed keeps each id once. Updated and Reparented drop the ids that are no longer valid, the ids already in Added (a listener reads an
	 * added entity whole), and duplicates. An entity can still be in both Updated and Reparented.
	 */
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

	/**
	 * Whether a package's recorded removal placeholders (null when none) are the ones the package now holds, in any order: the same entries,
	 * each as many times. The lists hold one or two removals, so the quadratic compare costs nothing.
	 */
	static bool HasSameRemovalPlaceholders(const TArray<FEntityRemovalPlaceholder>* InCurrent, const TArray<FEntityRemovalPlaceholder>& InNext)
	{
		if (InCurrent == nullptr)
		{
			return InNext.IsEmpty();
		}
		if (InCurrent->Num() != InNext.Num())
		{
			return false;
		}
		for (const FEntityRemovalPlaceholder& Entry : *InCurrent)
		{
			auto IsEntry = [&Entry](const FEntityRemovalPlaceholder& Other) { return Other.Owner == Entry.Owner && Other.RemovedPath == Entry.RemovedPath; };
			if (Algo::CountIf(*InCurrent, IsEntry) != Algo::CountIf(InNext, IsEntry))
			{
				return false;
			}
		}
		return true;
	}

	/** A removal list when not empty, else null. */
	static const TArray<FName>* NullWhenEmpty(const TArray<FName>& InRemovals)
	{
		return !InRemovals.IsEmpty() ? &InRemovals : nullptr;
	}
}

UScriptStruct* Read::FindComposedStruct(const UScriptStruct* InStruct)
{
	return InStruct == FEntityMetaDataSavedRecord::StaticStruct() ? FEntityMetaDataComposedRecord::StaticStruct() : nullptr;
}

FMetadataPool::FMetadataPool(UScriptStruct* InStruct)
	: Struct(InStruct)
	, ComposedStruct(Read::FindComposedStruct(InStruct))
{
	checkf(InStruct->GetMinAlignment() <= 16, TEXT("%s requires an alignment above 16 and cannot be pooled"), *InStruct->GetName());
	checkf(ComposedStruct == nullptr || ComposedStruct->GetMinAlignment() <= 16, TEXT("%s requires an alignment above 16 and cannot be pooled"), *GetNameSafe(ComposedStruct));
}

FMetadataPool::FMetadataPool(FMetadataPool&& Other)
	: Struct(Other.Struct)
	, Storage(MoveTemp(Other.Storage))
	, Owners(MoveTemp(Other.Owners))
	, Count(Other.Count)
	, ComposedStruct(Other.ComposedStruct)
	, ComposedStorage(MoveTemp(Other.ComposedStorage))
	, NumComposed(Other.NumComposed)
{
	Other.Count = 0;
	Other.NumComposed = 0;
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
		ComposedStruct = Other.ComposedStruct;
		ComposedStorage = MoveTemp(Other.ComposedStorage);
		NumComposed = Other.NumComposed;
		Other.Count = 0;
		Other.NumComposed = 0;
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

	// Once composed, every element has a composed value at its own index; a new one starts default until the next compose. A pool emptied
	// by RemoveAtSwap or Reset is uncomposed again (NumComposed 0): its new elements have no composed value until the next compose
	if (HasComposedValues())
	{
		const int32 ComposedSize = ComposedStruct->GetStructureSize();
		ComposedStorage.AddUninitialized(ComposedSize);
		ComposedStruct->InitializeStruct(ComposedStorage.GetData() + static_cast<SIZE_T>(NumComposed) * ComposedSize);
		++NumComposed;
	}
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

	// The composed values move with their elements, so each stays at its element's index
	if (HasComposedValues())
	{
		check(NumComposed == Count);
		const int32 ComposedSize = ComposedStruct->GetStructureSize();
		ComposedStruct->DestroyStruct(GetComposed(Index));
		if (Index != Last)
		{
			// Bitwise relocation, the same assumption TArray makes about every element type
			FMemory::Memcpy(GetComposed(Index), GetComposed(Last), ComposedSize);
		}
		ComposedStorage.SetNum(ComposedStorage.Num() - ComposedSize, EAllowShrinking::No);
		--NumComposed;
	}
	--Count;
	return Index != Last ? Last : INDEX_NONE;
}

void FMetadataPool::Reset()
{
	if (Struct && Count > 0)
	{
		Struct->DestroyStruct(Storage.GetData(), Count);
	}
	if (HasComposedValues())
	{
		ComposedStruct->DestroyStruct(ComposedStorage.GetData(), NumComposed);
	}
	Storage.Reset();
	Owners.Reset();
	Count = 0;
	ComposedStorage.Reset();
	NumComposed = 0;
}

const void* FMetadataPool::GetComposed(int32 InIndex) const
{
	check(InIndex >= 0 && InIndex < Count);
	if (ComposedStruct == nullptr)
	{
		// A whole-value struct: its composed value is the nearest level that has it, the element's own level
		return Get(InIndex);
	}
	// Never the element in a composing pool: the element is another type. Not composed yet: null
	return InIndex < NumComposed ? ComposedStorage.GetData() + static_cast<SIZE_T>(InIndex) * ComposedStruct->GetStructureSize() : nullptr;
}

void* FMetadataPool::GetComposed(int32 InIndex)
{
	return const_cast<void*>(static_cast<const FMetadataPool*>(this)->GetComposed(InIndex));
}

void* FMetadataPool::GetMutableComposed(int32 InIndex)
{
	check(InIndex >= 0 && InIndex < Count && ComposedStruct != nullptr);
	const int32 Size = ComposedStruct->GetStructureSize();
	if (NumComposed < Count)
	{
		// Sized to every element at once, so a compose grows it once rather than once per element.
		ComposedStorage.AddUninitialized((Count - NumComposed) * Size);
		ComposedStruct->InitializeStruct(ComposedStorage.GetData() + static_cast<SIZE_T>(NumComposed) * Size, Count - NumComposed);
		NumComposed = Count;
	}
	return ComposedStorage.GetData() + static_cast<SIZE_T>(InIndex) * Size;
}

const FEntityMetaDataSavedRecord* FMetadataPool::GetSavedRecord(int32 InIndex) const
{
	if (!ensureMsgf(Struct == FEntityMetaDataSavedRecord::StaticStruct(), TEXT("A saved record asked of a pool of %s"), *GetNameSafe(Struct)))
	{
		return nullptr;
	}
	return static_cast<const FEntityMetaDataSavedRecord*>(Get(InIndex));
}

const FEntityMetaDataComposedRecord* FMetadataPool::GetComposedRecord(int32 InIndex) const
{
	if (!ensureMsgf(ComposedStruct == FEntityMetaDataComposedRecord::StaticStruct(), TEXT("A composed record asked of a pool whose composed values are %s"), *GetNameSafe(ComposedStruct)))
	{
		return nullptr;
	}
	return static_cast<const FEntityMetaDataComposedRecord*>(GetComposed(InIndex));
}

FEntityMetaDataComposedRecord& FMetadataPool::GetMutableComposedRecord(int32 InIndex)
{
	check(ComposedStruct == FEntityMetaDataComposedRecord::StaticStruct());
	return *static_cast<FEntityMetaDataComposedRecord*>(GetMutableComposed(InIndex));
}

FEntityMetaDataStore::FEntityMetaDataStore()
{
	Reset();
}

void FEntityMetaDataStore::CollectRemovedEntityOwners(FName InPackageName, const TArray<FEntityRemovalPlaceholder>* InRemovalPlaceholders, TSet<int32>& OutOwners) const
{
	auto AddOwners = [this, &OutOwners](const TArray<FEntityRemovalPlaceholder>& Removals)
	{
		for (const FEntityRemovalPlaceholder& Removal : Removals)
		{
			if (const int32* Slot = IndexByPath.Find(Removal.Owner))
			{
				OutOwners.Add(*Slot);
			}
		}
	};
	if (const TArray<FEntityRemovalPlaceholder>* Current = RemovalPlaceholdersByPackage.Find(InPackageName))
	{
		AddOwners(*Current);
	}
	if (InRemovalPlaceholders)
	{
		AddOwners(*InRemovalPlaceholders);
	}
}

void FEntityMetaDataStore::CollectRemovalPlaceholderOwners(FName InPackageName, TArray<FEntityMetaDataId>& OutOwners) const
{
	TSet<int32> Slots;
	CollectRemovedEntityOwners(InPackageName, nullptr, Slots);
	for (const int32 Slot : Slots)
	{
		OutOwners.Add(MakeId(Slot));
	}
}

void FEntityMetaDataStore::CollectChangedRemovalOwners(FName InPackageName, const TArray<FEntityRemovalPlaceholder>& InRemovalPlaceholders, TSet<int32>& OutOwners) const
{
	if (!Private::HasSameRemovalPlaceholders(RemovalPlaceholdersByPackage.Find(InPackageName), InRemovalPlaceholders))
	{
		CollectRemovedEntityOwners(InPackageName, &InRemovalPlaceholders, OutOwners);
	}
}

void FEntityMetaDataStore::AddRemovalOwnersToPending(const TSet<int32>& InOwners, const TSet<int32>& InRemoving, FEntityMetaDataPendingChanges& OutPending) const
{
	// An owner the same change removes is announced as removed only
	for (const int32 Slot : InOwners)
	{
		if (!InRemoving.Contains(Slot))
		{
			OutPending.Updating.Add(MakeId(Slot));
		}
	}
}

void FEntityMetaDataStore::SetPackageRemovalPlaceholders(FName InPackageName, const TArray<FEntityRemovalPlaceholder>& InRemovalPlaceholders, TArray<int32>& OutChangedOwners)
{
	const TArray<FEntityRemovalPlaceholder>* Current = RemovalPlaceholdersByPackage.Find(InPackageName);
	if (Private::HasSameRemovalPlaceholders(Current, InRemovalPlaceholders))
	{
		return;
	}

	TSet<int32> Owners;
	CollectRemovedEntityOwners(InPackageName, &InRemovalPlaceholders, Owners);
	OutChangedOwners.Append(Owners.Array());

	if (InRemovalPlaceholders.IsEmpty())
	{
		RemovalPlaceholdersByPackage.Remove(InPackageName);
	}
	else
	{
		RemovalPlaceholdersByPackage.Add(InPackageName, InRemovalPlaceholders);
	}

	RemovedPathsByOwner.Reset();
	RemovalPackagesByOwner.Reset();
	for (const TPair<FName, TArray<FEntityRemovalPlaceholder>>& Pair : RemovalPlaceholdersByPackage)
	{
		for (const FEntityRemovalPlaceholder& Removal : Pair.Value)
		{
			RemovedPathsByOwner.FindOrAdd(Removal.Owner).AddUnique(Removal.RemovedPath);
			RemovalPackagesByOwner.FindOrAdd(Removal.Owner).AddUnique(Pair.Key);
		}
	}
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

FSoftObjectPath FEntityMetaDataStore::MakeChildPath(const FSoftObjectPath& Path, FName ChildName)
{
	// The stored UTF-8 subpath: the FString accessor converts on every call
	const FUtf8StringView SubPath = Path.GetSubPathUtf8String();
	TUtf8StringBuilder<256> ChildSubPath;
	if (!SubPath.IsEmpty())
	{
		ChildSubPath << SubPath << '.';
	}
	ChildName.AppendString(ChildSubPath);
	return FSoftObjectPath(Path.GetAssetPath(), FUtf8String(ChildSubPath.ToView()));
}

FName FEntityMetaDataStore::GetLeafName(const FSoftObjectPath& Path)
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

void FEntityMetaDataStore::ApplyPackage(const FPackageContents& Contents, FEntityMetaDataChanges* OutChanges)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FEntityMetaDataStore::ApplyPackage);

	// Stores are read and changed on the game thread only, as every reader of entity metadata
	check(IsInGameThread());
	if (!ensureMsgf(!bBroadcastingChanging, TEXT("FEntityMetaDataStore::ApplyPackage of '%s' from an OnChanging listener: refused (the change being announced has not been made yet)"), *Contents.PackageName.ToString()))
	{
		return;
	}
	const uint32 PackageIndex = Packages.AddRef(Contents.PackageName);

	TSet<int32> Removing;
	if (const TSet<int32>* Owned = RecordsByPackage.Find(PackageIndex))
	{
		Removing.Append(*Owned);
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
			Removing.Remove(*Found);
			const uint32* ClassIndex = Classes.IndexByValue.Find(Entity.ClassPath);
			Planned.bMetadataChanged = !HasSameMetadata(*Found, Entity.Metadata);
			Planned.bChanged = Planned.bTransfer || Planned.bMetadataChanged || !ClassIndex || *ClassIndex != Record.ClassIndex
				|| Record.bExternalPackage != Entity.bExternalPackage || Record.bHasExternalChildren != Entity.bHasExternalChildren || Record.bRenamedOnLoad != Entity.bRenamedOnLoad || Record.bStaleContents
				|| (Record.Issues & ScanTimeIssues) != Entity.Issues;
		}
	}

	// Owners whose removal placeholders this package adds or drops are updated too: what they enumerate changes
	TSet<int32> RemovalOwners;
	CollectChangedRemovalOwners(Contents.PackageName, Contents.RemovalPlaceholders, RemovalOwners);

	if (ChangingEvent.IsBound())
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FEntityMetaDataStore::ApplyPackage_NotifyChanging);
		FEntityMetaDataPendingChanges Pending;
		AddRemovalOwnersToPending(RemovalOwners, Removing, Pending);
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
		for (const int32 Slot : Removing)
		{
			Pending.Removing.Add(MakeId(Slot));
			for (int32 Child = Records[Slot].FirstChild; Child != INDEX_NONE; Child = Records[Child].NextSibling)
			{
				Reparenting.Add(Child);
			}
		}
		for (const int32 Slot : Reparenting)
		{
			if (!Removing.Contains(Slot))
			{
				Pending.Reparenting.Add(MakeId(Slot));
			}
		}
		if (!Pending.IsEmpty())
		{
			BroadcastChanging(Pending);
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
			Record.bRenamedOnLoad = Entity.bRenamedOnLoad;
			Record.bStaleContents = false;
			if (Planned.bMetadataChanged)
			{
				SetMetadata(Slot, Entity.Metadata);
			}
			SetScanTimeIssues(Slot, Entity.Issues);
			MarkComposeDirtySlot(Slot);

			if (OutChanges)
			{
				OutChanges->Updated.Add(MakeId(Slot));
			}
		}
	}

	{
		TRACE_CPUPROFILER_EVENT_SCOPE(FEntityMetaDataStore::ApplyPackage_Remove);
		for (const int32 Slot : Removing)
		{
			RemoveRecord(Slot, OutChanges);
		}
	}

	TArray<int32> ChangedOwners;
	SetPackageRemovalPlaceholders(Contents.PackageName, Contents.RemovalPlaceholders, ChangedOwners);
	for (const int32 Slot : ChangedOwners)
	{
		if (Records.IsValidIndex(Slot) && Records[Slot].Serial != 0)
		{
			MarkComposeDirtySlot(Slot);
			if (OutChanges)
			{
				OutChanges->Updated.Add(MakeId(Slot));
			}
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

	// Stores are read and changed on the game thread only, as every reader of entity metadata
	check(IsInGameThread());
	if (!ensureMsgf(!bBroadcastingChanging, TEXT("FEntityMetaDataStore::RemovePackage of '%s' from an OnChanging listener: refused (the change being announced has not been made yet)"), *PackageName.ToString()))
	{
		return;
	}
	const uint32* PackageIndex = Packages.IndexByValue.Find(PackageName);
	const TSet<int32>* Owned = PackageIndex ? RecordsByPackage.Find(*PackageIndex) : nullptr;
	const TArray<int32> Slots = Owned ? Owned->Array() : TArray<int32>();
	const TSet<int32> Removing(Slots);

	// A removal placeholder package owns no record: deleting the placeholder brings back the child its owner had removed, so the
	// placeholder's owners are updated.
	// Everything is announced while the records and the removals still hold their old values, as ApplyPackage does.
	TSet<int32> RemovalOwners;
	CollectChangedRemovalOwners(PackageName, TArray<FEntityRemovalPlaceholder>(), RemovalOwners);
	if (ChangingEvent.IsBound())
	{
		FEntityMetaDataPendingChanges Pending;
		AddRemovalOwnersToPending(RemovalOwners, Removing, Pending);
		for (const int32 Slot : Slots)
		{
			Pending.Removing.Add(MakeId(Slot));
			for (int32 Child = Records[Slot].FirstChild; Child != INDEX_NONE; Child = Records[Child].NextSibling)
			{
				if (!Removing.Contains(Child))
				{
					Pending.Reparenting.Add(MakeId(Child));
				}
			}
		}
		if (!Pending.IsEmpty())
		{
			BroadcastChanging(Pending);
		}
	}

	{
		TArray<int32> ChangedOwners;
		SetPackageRemovalPlaceholders(PackageName, TArray<FEntityRemovalPlaceholder>(), ChangedOwners);
		for (const int32 Slot : ChangedOwners)
		{
			MarkComposeDirtySlot(Slot);
			if (OutChanges)
			{
				OutChanges->Updated.Add(MakeId(Slot));
			}
		}
	}

	if (Slots.IsEmpty())
	{
		if (OutChanges)
		{
			Private::NormalizeChanges(*OutChanges, *this);
		}
		return;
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
	if (!ensureMsgf(!bBroadcastingChanging, TEXT("FEntityMetaDataStore::ReplaceObjectReferences from an OnChanging listener: refused (the change being announced has not been made yet)")))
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

	// The records whose composed values reference a replaced object, such as the class of a component that no saved value names: their
	// composed values are not replaced, so they are composed again
	IndexWrittenComposedValues();
	TSet<int32> ComposedReferencerSlots;
	if (!ComposedReferencersByObject.IsEmpty())
	{
		for (const TPair<UObject*, UObject*>& Replacement : ReplacementMap)
		{
			if (const TSet<int32>* Referencers = ComposedReferencersByObject.Find(Replacement.Key))
			{
				ComposedReferencerSlots.Append(*Referencers);
			}
		}
	}
	if (CandidateSlots.IsEmpty() && ComposedReferencerSlots.IsEmpty())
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

	// The records to compose again whose saved values do not change, by slot
	for (const FAffectedRecord& Affected : AffectedRecords)
	{
		ComposedReferencerSlots.Remove(Affected.Slot);
	}
	TArray<int32> RecomposedSlots = ComposedReferencerSlots.Array();
	RecomposedSlots.Sort();

	if (AffectedRecords.IsEmpty() && RecomposedSlots.IsEmpty())
	{
		return;
	}

	// Reported in the order a walk of the pools finds them, then the records only composed again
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
		for (const int32 Slot : RecomposedSlots)
		{
			Pending.Updating.Add(MakeId(Slot));
		}
		BroadcastChanging(Pending);
	}

	for (const FAffectedRecord& Affected : AffectedRecords)
	{
		UnindexReferences(Affected.Slot, EMetadataValue::Saved);
		for (const FMetadataRef& Ref : Records[Affected.Slot].Metadata)
		{
			FMetadataPool& Pool = MetadataPools[Ref.Pool];
			Private::ReplaceReferences(Pool.Struct, Pool.Get(Ref.Index), ReplacementMap);
		}
		IndexReferences(Affected.Slot, EMetadataValue::Saved);
		MarkComposeDirtySlot(Affected.Slot);
		if (OutChanges)
		{
			OutChanges->Updated.Add(MakeId(Affected.Slot));
		}
	}
	for (const int32 Slot : RecomposedSlots)
	{
		MarkComposeDirtySlot(Slot);
		if (OutChanges)
		{
			OutChanges->Updated.Add(MakeId(Slot));
		}
	}
	if (OutChanges)
	{
		Private::NormalizeChanges(*OutChanges, *this);
	}
}

void FEntityMetaDataStore::MarkUpdated(TConstArrayView<FEntityMetaDataId> Ids, FEntityMetaDataChanges* OutChanges)
{
	// Stores are read and changed on the game thread only, as every reader of entity metadata
	check(IsInGameThread());
	if (!ensureMsgf(!bBroadcastingChanging, TEXT("FEntityMetaDataStore::MarkUpdated from an OnChanging listener: refused (the change being announced has not been made yet)")))
	{
		return;
	}
	// Deduplicated in a set: a whole-store update lists every entity
	FEntityMetaDataPendingChanges Pending;
	TSet<FEntityMetaDataId> Listed;
	Listed.Reserve(Ids.Num());
	for (const FEntityMetaDataId Id : Ids)
	{
		if (IsValid(Id))
		{
			bool bAlreadyListed = false;
			Listed.Add(Id, &bAlreadyListed);
			if (!bAlreadyListed)
			{
				Pending.Updating.Add(Id);
			}
		}
	}
	if (Pending.IsEmpty())
	{
		return;
	}

	BroadcastChanging(Pending);

	for (const FEntityMetaDataId Id : Pending.Updating)
	{
		MarkComposeDirtySlot(Id.Index);
	}

	if (OutChanges)
	{
		OutChanges->Updated.Append(Pending.Updating);
		Private::NormalizeChanges(*OutChanges, *this);
	}
}

void FEntityMetaDataStore::NormalizeChanges(FEntityMetaDataChanges& InOutChanges) const
{
	Private::NormalizeChanges(InOutChanges, *this);
}

void FEntityMetaDataStore::BroadcastChanging(const FEntityMetaDataPendingChanges& InPending)
{
	TGuardValue<bool> Broadcasting(bBroadcastingChanging, true);
	ChangingEvent.Broadcast(*this, InPending);
}

void FEntityMetaDataStore::MarkComposeDirtySlot(int32 InSlot)
{
	FEntityRecord& Record = Records[InSlot];
	if (Record.bComposeDirty)
	{
		// Every descendant of a dirty entity is dirty already: whatever marks an entity marks its subtree, and composing clears an entity
		// only after its dirty ancestors
		return;
	}
	Record.bComposeDirty = true;
	++NumComposeDirtyEntities;
	ComposeDirtySlots.Add(InSlot);
	for (int32 Child = Record.FirstChild; Child != INDEX_NONE; Child = Records[Child].NextSibling)
	{
		MarkComposeDirtySlot(Child);
	}
}

void FEntityMetaDataStore::MarkAllComposeDirty()
{
	for (int32 Slot = 0; Slot < Records.Num(); ++Slot)
	{
		FEntityRecord& Record = Records[Slot];
		if (Record.Serial != 0 && !Record.bComposeDirty)
		{
			Record.bComposeDirty = true;
			++NumComposeDirtyEntities;
			ComposeDirtySlots.Add(Slot);
		}
	}
}

void FEntityMetaDataStore::ClearComposeDirty(FEntityMetaDataId InId)
{
	if (IsValid(InId) && Records[InId.Index].bComposeDirty)
	{
		Records[InId.Index].bComposeDirty = false;
		--NumComposeDirtyEntities;
	}
}

void FEntityMetaDataStore::TakeEntitiesToCompose(TArray<FEntityMetaDataId>& OutIds)
{
	OutIds.Reset(NumComposeDirtyEntities);
	for (const int32 Slot : ComposeDirtySlots)
	{
		// A slot stays listed when its entity is removed, and is listed again when it is marked again after being composed (both entries are
		// then given: composing the second one finds the entity composed)
		if (Records.IsValidIndex(Slot) && Records[Slot].Serial != 0 && Records[Slot].bComposeDirty)
		{
			OutIds.Add(MakeId(Slot));
		}
	}
	ComposeDirtySlots.Reset();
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
	Record.Name = GetLeafName(Entity.Path);
	Record.ClassIndex = Classes.AddRef(Entity.ClassPath);
	Record.bExternalPackage = Entity.bExternalPackage;
	Record.bHasExternalChildren = Entity.bHasExternalChildren;
	Record.bRenamedOnLoad = Entity.bRenamedOnLoad;
	IndexByPath.Add(Entity.Path, Slot);
	SetOwner(Slot, PackageIndex);
	SetMetadata(Slot, Entity.Metadata);
	SetScanTimeIssues(Slot, Entity.Issues);

	// One walk up the outers finds the parent and the absent ancestors below it
	TArray<FSoftObjectPath, TInlineAllocator<4>> AbsentAncestors;
	const int32 Parent = FindNearestAncestor(Entity.Path, AbsentAncestors);
	Link(Parent, Slot, AbsentAncestors);
	AdoptDescendants(Slot, OutChanges);
	// Together with the records the new entity adopted, which are now its descendants
	MarkComposeDirtySlot(Slot);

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

	// Children saved by other packages stay: they hang under the nearest remaining ancestor until their own package reports. In a world's
	// store that is within the same update: the packages whose owner left are removed with it
	// (UEntityWorldMetaData::RemoveOwnedPackagesNoLongerExternal)
	const int32 Parent = Records[Slot].Parent;
	while (Records[Slot].FirstChild != INDEX_NONE)
	{
		const int32 Child = Records[Slot].FirstChild;
		Unlink(Child);
		Link(Parent, Child);
		MarkComposeDirtySlot(Child);
		if (OutChanges)
		{
			OutChanges->Reparented.Add(MakeId(Child));
		}
	}

	if (Records[Slot].bComposeDirty)
	{
		--NumComposeDirtyEntities;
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
	const FSoftObjectPath* ParentEntityPath = Record.Parent != INDEX_NONE ? &Records[Record.Parent].Path : nullptr;
	for (FSoftObjectPath OuterPath = GetOuterPath(Record.Path); !OuterPath.IsNull(); OuterPath = GetOuterPath(OuterPath))
	{
		if (ParentEntityPath && OuterPath == *ParentEntityPath)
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

	IndexReferences(Slot, EMetadataValue::Saved);
}

void FEntityMetaDataStore::ClearMetadata(int32 Slot)
{
	UnindexReferences(Slot, EMetadataValue::Saved);
	// The composed values go with their elements (FMetadataPool::RemoveAtSwap). A record handed out for writing (GetMutableComposedRecord) has
	// none indexed until IndexWrittenComposedValues: it only leaves that list
	if (ComposedWriteSlots.Remove(Slot) == 0)
	{
		UnindexReferences(Slot, EMetadataValue::Composed);
	}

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

void FEntityMetaDataStore::ForEachValue(int32 InSlot, EMetadataValue InWhich, TFunctionRef<void(const FMetadataRef& Ref, UScriptStruct* Struct, void* Memory)> InVisitor)
{
	for (const FMetadataRef& Ref : Records[InSlot].Metadata)
	{
		FMetadataPool& Pool = MetadataPools[Ref.Pool];
		if (InWhich == EMetadataValue::Saved)
		{
			InVisitor(Ref, Pool.Struct, Pool.Get(Ref.Index));
		}
		// Only a pool with composed values of their own, once composed: the composed value of a whole-value struct is its element
		else if (Pool.ComposedStruct != nullptr)
		{
			if (void* Composed = Pool.GetComposed(Ref.Index))
			{
				InVisitor(Ref, Pool.ComposedStruct, Composed);
			}
		}
	}
}

void FEntityMetaDataStore::GatherReferencedObjects(int32 InSlot, EMetadataValue InWhich, TArray<const UObject*, TInlineAllocator<8>>& OutObjects)
{
	ForEachValue(InSlot, InWhich, [this, InWhich, &OutObjects](const FMetadataRef& Ref, UScriptStruct* Struct, void* Memory)
	{
		// Whether a composed value holds a soft pointer does not matter: composed values are not replaced, and soft pointers are not released
		if (Private::CollectReferences(Struct, Memory, OutObjects) && InWhich == EMetadataValue::Saved)
		{
			UnindexedPools.Add(Ref.Pool);
		}
	});
	// By pointer: TArray::Sort would dereference the objects and compare their names
	Algo::Sort(OutObjects);
	OutObjects.SetNum(Algo::Unique(OutObjects));
}

void FEntityMetaDataStore::IndexReferences(int32 InSlot, EMetadataValue InWhich)
{
	TMap<const UObject*, TSet<int32>>& Referencers = InWhich == EMetadataValue::Saved ? ReferencersByObject : ComposedReferencersByObject;
	TArray<const UObject*, TInlineAllocator<8>> Objects;
	GatherReferencedObjects(InSlot, InWhich, Objects);
	for (const UObject* Object : Objects)
	{
		Referencers.FindOrAdd(Object).Add(InSlot);
	}
}

/** Takes InSlot out of the index entries of InObjects, and removes the entries left empty. */
static void RemoveSlotFromIndex(TMap<const UObject*, TSet<int32>>& InOutIndex, TConstArrayView<const UObject*> InObjects, int32 InSlot)
{
	for (const UObject* Object : InObjects)
	{
		// Absent for a weakly referenced object that ReleaseUnreachableReferences already dropped
		if (TSet<int32>* Referencers = InOutIndex.Find(Object))
		{
			Referencers->Remove(InSlot);
			if (Referencers->IsEmpty())
			{
				InOutIndex.Remove(Object);
			}
		}
	}
}

void FEntityMetaDataStore::UnindexReferences(int32 InSlot, EMetadataValue InWhich)
{
	TMap<const UObject*, TSet<int32>>& Referencers = InWhich == EMetadataValue::Saved ? ReferencersByObject : ComposedReferencersByObject;
	if (Referencers.IsEmpty())
	{
		return;
	}

	TArray<const UObject*, TInlineAllocator<8>> Objects;
	GatherReferencedObjects(InSlot, InWhich, Objects);
	RemoveSlotFromIndex(Referencers, Objects, InSlot);
}

void FEntityMetaDataStore::IndexWrittenComposedValues()
{
	for (const int32 Slot : ComposedWriteSlots)
	{
		// A record removed since left the list (ClearMetadata): checked all the same, as the slot is read below
		if (Records.IsValidIndex(Slot) && Records[Slot].Serial != 0)
		{
			IndexReferences(Slot, EMetadataValue::Composed);
		}
	}
	ComposedWriteSlots.Reset();
}

int32 FEntityMetaDataStore::NumComposedReferencedObjects()
{
	IndexWrittenComposedValues();
	return ComposedReferencersByObject.Num();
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

const void* FEntityMetaDataStore::GetComposedMetaData(const FMetadataRef& InRef) const
{
	return MetadataPools[InRef.Pool].GetComposed(InRef.Index);
}

const UScriptStruct* FEntityMetaDataStore::GetComposedMetaDataStruct(const FMetadataRef& InRef) const
{
	const FMetadataPool& Pool = MetadataPools[InRef.Pool];
	return Pool.ComposedStruct != nullptr ? Pool.ComposedStruct : Pool.Struct;
}

FEntityMetaDataComposedRecord& FEntityMetaDataStore::GetMutableComposedRecord(const FMetadataRef& InRef)
{
	// The record's composed values leave the index while they still hold what was indexed: what is written through the reference is
	// indexed again before the index is next visited
	const int32 Slot = MetadataPools[InRef.Pool].Owners[InRef.Index];
	if (!ComposedWriteSlots.Contains(Slot))
	{
		UnindexReferences(Slot, EMetadataValue::Composed);
		ComposedWriteSlots.Add(Slot);
	}
	return MetadataPools[InRef.Pool].GetMutableComposedRecord(InRef.Index);
}

const FMetadataRef* FEntityMetaDataStore::FindSavedRecordRef(FEntityMetaDataId InId) const
{
	if (!IsValid(InId))
	{
		return nullptr;
	}
	for (const FMetadataRef& Ref : GetMetadataRefs(InId))
	{
		if (MetadataPools[Ref.Pool].Struct == FEntityMetaDataSavedRecord::StaticStruct())
		{
			return &Ref;
		}
	}
	return nullptr;
}

const FEntityMetaDataSavedRecord* FEntityMetaDataStore::GetSavedRecord(const FMetadataRef& InRef) const
{
	return MetadataPools[InRef.Pool].GetSavedRecord(InRef.Index);
}

const FEntityMetaDataComposedRecord* FEntityMetaDataStore::FindComposedRecord(const FMetadataRef& InRef) const
{
	const FEntityMetaDataComposedRecord* Composed = MetadataPools[InRef.Pool].GetComposedRecord(InRef.Index);
	// See FindComposedRecord(FEntityMetaDataId): a store read and not composed
	ensureMsgf(Composed != nullptr, TEXT("Entity metadata: a composed record was asked for before its store was composed; null is returned"));
	return Composed;
}

const FEntityMetaDataComposedRecord* FEntityMetaDataStore::FindComposedRecord(FEntityMetaDataId InId) const
{
	const FMetadataRef* Ref = FindSavedRecordRef(InId);
	return Ref != nullptr ? FindComposedRecord(*Ref) : nullptr;
}

const FEntityMetaDataComposedRecord* FEntityMetaDataStore::FindComposedRecordIfComposed(FEntityMetaDataId InId) const
{
	const FMetadataRef* Ref = FindSavedRecordRef(InId);
	return Ref != nullptr ? MetadataPools[Ref->Pool].GetComposedRecord(Ref->Index) : nullptr;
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

const void* FEntityMetaDataStore::FindComposedMetaData(FEntityMetaDataId InId, const UScriptStruct* InStruct, bool* bOutOwned) const
{
	if (bOutOwned != nullptr)
	{
		*bOutOwned = false;
	}
	for (const FMetadataRef& Ref : GetMetadataRefs(InId))
	{
		const FMetadataPool& Pool = MetadataPools[Ref.Pool];
		if (GetComposedMetaDataStruct(Ref) == InStruct)
		{
			if (bOutOwned != nullptr)
			{
				*bOutOwned = true;
			}
			return Pool.GetComposed(Ref.Index);
		}
		if (Pool.ComposedStruct != nullptr && Pool.Struct == InStruct)
		{
			ensureMsgf(false, TEXT("FindComposedMetaData asked for %s, whose composed value is a %s"), *InStruct->GetName(), *Pool.ComposedStruct->GetName());
			return nullptr;
		}
	}
	return nullptr;
}

const TArray<FName>* FEntityMetaDataStore::FindOwnRemovedComponents(FEntityMetaDataId InId) const
{
	// Null until the store is composed, as the removals are decoded by composing: no ensure, as readers (Read::Private::GetComposedRemovedSubObjects)
	// ask before the first compose too (an entity with no composed record has no removal to give)
	const FEntityMetaDataComposedRecord* Composed = FindComposedRecordIfComposed(InId);
	return Composed != nullptr ? Private::NullWhenEmpty(Composed->RemovedComponents) : nullptr;
}

const TArray<FName>* FEntityMetaDataStore::FindOwnRemovedEntities(FEntityMetaDataId InId) const
{
	if (!IsValid(InId))
	{
		return nullptr;
	}
	const FEntityMetaDataSavedRecord* OwnRecord = FindMetadata<FEntityMetaDataSavedRecord>(InId);
	const TArray<FName>* OwnRemovals = OwnRecord != nullptr ? Private::NullWhenEmpty(OwnRecord->Decoded.RemovedEntities) : nullptr;
	// An owner that saves its owned entities in their own packages saves no removal with them, only the Externalized marker:
	// loading takes its removals from the placeholders alone, matched by archetype path (FindRemovalPlaceholderPaths), on an
	// instance as on a prefab's template entity
	bool bIgnoreOwnRemovals = GetRecord(InId).bHasExternalChildren;
	return bIgnoreOwnRemovals ? nullptr : OwnRemovals;
}

const TArray<FSoftObjectPath>* FEntityMetaDataStore::FindRemovalPlaceholderPaths(FEntityMetaDataId InId) const
{
	if (!IsValid(InId))
	{
		return nullptr;
	}
	// Same gate as FindOwnRemovedEntities: an owner that stopped saving its owned entities in their own packages leaves its
	// placeholders on disk, and loading ignores them (KEB_RemovalPlaceholderCountsOnlyWhenExternal in EntityMetaDataKnownEngineBehaviors.h)
	const FEntityRecord& Owner = GetRecord(InId);
	if (!Owner.bHasExternalChildren)
	{
		return nullptr;
	}
	return RemovedPathsByOwner.Find(Owner.Path);
}

const TArray<FName>* FEntityMetaDataStore::FindRemovalPlaceholderPackages(FEntityMetaDataId InId) const
{
	// Same gate as FindRemovalPlaceholderPaths
	if (!IsValid(InId))
	{
		return nullptr;
	}
	const FEntityRecord& Owner = GetRecord(InId);
	if (!Owner.bHasExternalChildren)
	{
		return nullptr;
	}
	return RemovalPackagesByOwner.Find(Owner.Path);
}

void FEntityMetaDataStore::MarkContentsStale(FEntityMetaDataId InId)
{
	if (IsValid(InId))
	{
		Records[InId.Index].bStaleContents = true;
	}
}

void FEntityMetaDataStore::AddEntityIssue(FEntityMetaDataId InId, EIssue InIssue)
{
	if (IsValid(InId))
	{
		AddIssues(InId.Index, InIssue);
	}
}

void FEntityMetaDataStore::ClearEntityIssues(FEntityMetaDataId InId, EIssue InMask)
{
	if (IsValid(InId))
	{
		Records[InId.Index].Issues &= ~InMask;
	}
}

void FEntityMetaDataStore::SetScanTimeIssues(int32 InSlot, EIssue InIssues)
{
	Records[InSlot].Issues &= ~ScanTimeIssues;
	AddIssues(InSlot, InIssues & ScanTimeIssues);
}

void FEntityMetaDataStore::AddIssues(int32 InSlot, EIssue InIssues)
{
	// Only what this call actually adds, so the log line below is not written again while the entity keeps the issue. A compose-time issue
	// is cleared before each compose of the entity (ComposeEntityAndParents) and added again, so it is logged each time the entity is composed again.
	FEntityRecord& Record = Records[InSlot];
	const EIssue Added = InIssues & ~Record.Issues;
	if (Added == EIssue::None)
	{
		return;
	}

	Record.Issues |= Added;

	// A child whose template child is gone is the normal state of a map saved before its prefab changed: loading drops that
	// child the same way, so there is nothing to fix. Everything else says the metadata cannot be trusted.
	if (Added == EIssue::TemplateChildMissing)
	{
		UE_LOGF(LogEntityMetaData, Verbose, "Entity metadata of '%ls' is not usable: %ls", *Record.Path.ToString(), *LexToString(Added));
		return;
	}

	// A missing class is reported once, on the entity whose class is missing; that entity's descendants only follow
	if (Added == EIssue::ClassMissing && Records.IsValidIndex(Record.Parent) && EnumHasAnyFlags(Records[Record.Parent].Issues, EIssue::ClassMissing))
	{
		UE_LOGF(LogEntityMetaData, Verbose, "Entity metadata of '%ls' is not usable: %ls", *Record.Path.ToString(), *LexToString(Added));
		return;
	}

	// Metadata the scan could not use is reported where the scan finds it, once per package or payload: a package saved without entity
	// metadata, which every package is with entity metadata off, at Verbose; a record of another format version at Log; an unreadable
	// index, table entry or payload with a Warning
	// So is what follows from it alone, which compose adds in one call: an entity whose own record or whose parent's record the scan could
	// not use, of which compose cannot tell whether loading creates it (BaseUnavailable), as every entity a level added in a package saved
	// with entity metadata off; and an entity whose own record the scan could not use, for which no level has a record (RecordMissing)
	const bool bOwnUnreadable = EnumHasAnyFlags(Record.Issues, EIssue::MetaDataUnreadable);
	const bool bParentEntityUnreadable = Records.IsValidIndex(Record.Parent) && EnumHasAnyFlags(Records[Record.Parent].Issues, EIssue::MetaDataUnreadable);
	EIssue ScanReported = EIssue::MetaDataUnreadable;
	if (bOwnUnreadable || bParentEntityUnreadable)
	{
		ScanReported |= EIssue::BaseUnavailable;
	}
	if (bOwnUnreadable)
	{
		ScanReported |= EIssue::RecordMissing;
	}
	const bool bScanReported = !EnumHasAnyFlags(Added, ~ScanReported);
	if (bScanReported)
	{
		UE_LOGF(LogEntityMetaData, Verbose, "Entity metadata of '%ls' is not usable: %ls", *Record.Path.ToString(), *LexToString(Added));
		return;
	}

	UE_LOGF(LogEntityMetaData, Warning, "Entity metadata of '%ls' is not usable: %ls", *Record.Path.ToString(), *LexToString(Added));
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

bool FEntityMetaDataStore::IsExternalOwner(const FSoftObjectPath& InOwnerPath) const
{
	const int32* Slot = InOwnerPath.IsNull() ? nullptr : IndexByPath.Find(InOwnerPath);
	return Slot != nullptr && Records[*Slot].bHasExternalChildren;
}

bool FEntityMetaDataStore::IsExternalEntityPackage(const FPackageContents& InContents) const
{
	for (const FPackageEntity& Entity : InContents.Entities)
	{
		if (Entity.bExternalPackage && IsExternalOwner(FEntityMetaDataStore::GetOuterPath(Entity.Path)))
		{
			return true;
		}
	}
	for (const FEntityRemovalPlaceholder& Removal : InContents.RemovalPlaceholders)
	{
		if (IsExternalOwner(Removal.Owner))
		{
			return true;
		}
	}
	return false;
}

bool FEntityMetaDataStore::IsStoredExternalEntityPackage(FName InPackageName) const
{
	// The same rule as IsExternalEntityPackage, over the package's records instead of its contents
	bool bExternal = false;
	ForEachEntityInPackage(InPackageName, [this, &bExternal](FEntityMetaDataId Id)
	{
		const FEntityRecord& Record = GetRecord(Id);
		bExternal = bExternal || (Record.bExternalPackage && IsExternalOwner(FEntityMetaDataStore::GetOuterPath(Record.Path)));
	});
	if (const TArray<FEntityRemovalPlaceholder>* Removals = bExternal ? nullptr : RemovalPlaceholdersByPackage.Find(InPackageName))
	{
		bExternal = Removals->ContainsByPredicate([this](const FEntityRemovalPlaceholder& Removal) { return IsExternalOwner(Removal.Owner); });
	}
	return bExternal;
}

void FEntityMetaDataStore::CollectEntityPackagesInSubtree(FEntityMetaDataId InOwner, TSet<FName>& OutPackages) const
{
	ForEachInSubtree(InOwner, [this, InOwner, &OutPackages](FEntityMetaDataId Id)
	{
		const FEntityRecord& Record = GetRecord(Id);
		// The owner's own package is the package that changed the owner, not one of the owner's owned packages
		if (Record.bExternalPackage && Id != InOwner)
		{
			OutPackages.Add(Packages.Values[Record.PackageIndex]);
		}
		if (const TArray<FName>* Placeholders = RemovalPackagesByOwner.Find(Record.Path))
		{
			OutPackages.Append(*Placeholders);
		}
	});
}

int32 FEntityMetaDataStore::RemoveNoLongerExternalPackages(const TSet<FName>& InCandidates, FEntityMetaDataChanges* InOutChanges)
{
	// Stores are read and changed on the game thread only, as every reader of entity metadata
	check(IsInGameThread());
	TArray<FName> Remaining = InCandidates.Array();
	int32 NumRemoved = 0;
	bool bRemovedAny = true;
	while (bRemovedAny)
	{
		bRemovedAny = false;
		for (int32 Index = Remaining.Num() - 1; Index >= 0; --Index)
		{
			const FName PackageName = Remaining[Index];
			const bool bHeld = HasPackage(PackageName) || HasRemovedEntities(PackageName);
			if (bHeld && IsStoredExternalEntityPackage(PackageName))
			{
				// Checked again after the next removal, which can remove this package's owner too
				continue;
			}
			Remaining.RemoveAtSwap(Index, EAllowShrinking::No);
			if (bHeld)
			{
				UE_LOGF(LogEntityMetaData, Verbose, "Package '%ls' is no longer an external entity package of the store: removed", *PackageName.ToString());
				RemovePackage(PackageName, InOutChanges);
				++NumRemoved;
				bRemovedAny = true;
			}
		}
	}
	return NumRemoved;
}

bool FEntityMetaDataStore::HasRemovedEntities(FName InPackageName) const
{
	return RemovalPlaceholdersByPackage.Contains(InPackageName);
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
	ForEachChildBreakable(Id, [&Visitor](FEntityMetaDataId Child)
	{
		Visitor(Child);
		return true;
	});
}

bool FEntityMetaDataStore::ForEachChildBreakable(FEntityMetaDataId Id, TFunctionRef<bool(FEntityMetaDataId Child)> Visitor) const
{
	for (int32 Slot = GetRecord(Id).FirstChild; Slot != INDEX_NONE; Slot = Records[Slot].NextSibling)
	{
		if (!Visitor(MakeId(Slot)))
		{
			return false;
		}
	}
	return true;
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
		if (Pool.ComposedStruct == nullptr)
		{
			continue;
		}
		Collector.AddReferencedObject(Pool.ComposedStruct, Owner);
		if (Pool.ComposedStruct != FEntityMetaDataComposedRecord::StaticStruct())
		{
			continue;
		}
		// And the generated payload struct of every composed component. Generated structs dropped (InvalidateGeneratedStructs) are kept only
		// by the values still of them: a composed record is made again from the new types only when its store composes again, not inside the
		// drop (a world store told of the drop while it cannot change composes later), and a garbage collection can run in between. Without
		// this, the collection frees the type and destroying or reading the old payload uses the freed type
		const UScriptStruct* LastReported = nullptr;
		auto ReportPayloadType = [&Collector, Owner, &LastReported](const TMap<FName, FEntityMetaDataComposedComponent>& InComponents)
		{
			for (const TPair<FName, FEntityMetaDataComposedComponent>& Pair : InComponents)
			{
				const UScriptStruct* Type = Pair.Value.Payload.GetScriptStruct();
				// Most components of a store share a few types: a repeat of the last one reported adds nothing
				if (Type != nullptr && Type != LastReported)
				{
					LastReported = Type;
					TObjectPtr<const UScriptStruct> Reported = Type;
					Collector.AddReferencedObject(Reported, Owner);
				}
			}
		};
		for (int32 Index = 0; Index < FMath::Min(Pool.NumComposed, Pool.Count); ++Index)
		{
			if (const FEntityMetaDataComposedRecord* Composed = Pool.GetComposedRecord(Index))
			{
				ReportPayloadType(Composed->Components);
				ReportPayloadType(Composed->ShadowedComponents);
			}
		}
	}
}

void FEntityMetaDataStore::ReleaseUnreachableReferences(TArray<FEntityMetaDataId>* OutComposeStale)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(FEntityMetaDataStore::ReleaseUnreachableReferences);

	// The written composed values are indexed first, so that the index holds every reference
	IndexWrittenComposedValues();

	// The index goes first: these objects are about to be destroyed, and weak references to them clear themselves
	auto TakeUnreachable = [](TMap<const UObject*, TSet<int32>>& InOutReferencers, TArray<int32>& OutSlots)
	{
		for (auto It = InOutReferencers.CreateIterator(); It; ++It)
		{
			if (It.Key()->IsUnreachable())
			{
				OutSlots.Append(It.Value().Array());
				It.RemoveCurrent();
			}
		}
		OutSlots.Sort();
		OutSlots.SetNum(Algo::Unique(OutSlots));
	};
	TArray<int32> Slots;
	TakeUnreachable(ReferencersByObject, Slots);
	TArray<int32> ComposedSlots;
	TakeUnreachable(ComposedReferencersByObject, ComposedSlots);

	TArray<FSoftObjectPath> ReleasedPaths;
	for (const int32 Slot : Slots)
	{
		ForEachValue(Slot, EMetadataValue::Saved, [this, Slot, &ReleasedPaths](const FMetadataRef& Ref, UScriptStruct* Struct, void* Memory)
		{
			ReleasedPaths.Reset();
			Private::ReleaseUnreachableReferences(Struct, Memory, ReleasedPaths);
			for (FSoftObjectPath& Path : ReleasedPaths)
			{
				UnresolvedObjectPaths.Add(Slot, TPair<uint16, FSoftObjectPath>(Ref.Pool, MoveTemp(Path)));
			}
		});
	}

	// The composed values are rebuilt from the records and the class metadata, which keep the paths: only their references go, and no path is
	// kept for them (UnresolvedObjectPaths holds what the entity's own package read gave, which HasSameMetadata compares with the next read).
	// Every entity whose composed values referenced an unreachable object is reported, a weak reference that clears itself included
	for (const int32 Slot : ComposedSlots)
	{
		ForEachValue(Slot, EMetadataValue::Composed, [&ReleasedPaths](const FMetadataRef& Ref, UScriptStruct* Struct, void* Memory)
		{
			ReleasedPaths.Reset();
			Private::ReleaseUnreachableReferences(Struct, Memory, ReleasedPaths);
		});
		if (OutComposeStale != nullptr)
		{
			OutComposeStale->Add(MakeId(Slot));
		}
	}
}

void FEntityMetaDataStore::Reset()
{
	if (!ensureMsgf(!bBroadcastingChanging, TEXT("FEntityMetaDataStore::Reset from an OnChanging listener: refused (the change being announced has not been made yet)")))
	{
		return;
	}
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
	RemovalPlaceholdersByPackage.Reset();
	RemovedPathsByOwner.Reset();
	RemovalPackagesByOwner.Reset();
	ComposeDirtySlots.Reset();
	NumComposeDirtyEntities = 0;
	ComposeInputsHash = 0;
	ReferencersByObject.Reset();
	UnindexedPools.Reset();
	ComposedReferencersByObject.Reset();
	ComposedWriteSlots.Reset();

	// Index 0 of the class table is the unknown class, referenced forever
	Classes.AddRef(FTopLevelAssetPath());
}

SIZE_T FEntityMetaDataStore::GetAllocatedSize() const
{
	SIZE_T Size = Records.GetAllocatedSize() + FreeSlots.GetAllocatedSize() + Packages.GetAllocatedSize() + Classes.GetAllocatedSize()
		+ RecordsByPackage.GetAllocatedSize() + LivePackages.GetAllocatedSize() + MetadataPools.GetAllocatedSize() + PoolByStruct.GetAllocatedSize()
		+ IndexByPath.GetAllocatedSize() + RecordsByAbsentAncestor.GetAllocatedSize() + UnresolvedObjectPaths.GetAllocatedSize()
		+ RemovalPlaceholdersByPackage.GetAllocatedSize() + RemovedPathsByOwner.GetAllocatedSize() + RemovalPackagesByOwner.GetAllocatedSize() + ComposeDirtySlots.GetAllocatedSize()
		+ ReferencersByObject.GetAllocatedSize() + UnindexedPools.GetAllocatedSize() + ComposedReferencersByObject.GetAllocatedSize() + ComposedWriteSlots.GetAllocatedSize();
	for (const TPair<const UObject*, TSet<int32>>& Pair : ReferencersByObject)
	{
		Size += Pair.Value.GetAllocatedSize();
	}
	for (const TPair<const UObject*, TSet<int32>>& Pair : ComposedReferencersByObject)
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
		Size += Pool.Storage.GetAllocatedSize() + Pool.Owners.GetAllocatedSize() + Pool.ComposedStorage.GetAllocatedSize();
	}
	return Size;
}

} // namespace UE::EntityMetaData
