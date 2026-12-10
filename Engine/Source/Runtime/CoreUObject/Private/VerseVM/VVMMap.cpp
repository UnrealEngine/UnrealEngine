// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "VerseVM/VVMMap.h"
#include "Misc/PackageName.h"
#include "Templates/TypeHash.h"
#include "VerseVM/Inline/VVMEqualInline.h"
#include "VerseVM/Inline/VVMMapInline.h"
#include "VerseVM/Inline/VVMMarkStackVisitorInline.h"
#include "VerseVM/Inline/VVMValueInline.h"
#include "VerseVM/Inline/VVMWriteBarrierInline.h"
#include "VerseVM/VVMDebuggerVisitor.h"
#include "VerseVM/VVMEngineEnvironment.h"
#include "VerseVM/VVMJson.h"
#include "VerseVM/VVMLog.h"
#include "VerseVM/VVMOpResult.h"
#include "VerseVM/VVMRef.h"
#include "VerseVM/VVMRuntimeError.h"
#include "VerseVM/VVMStructuredArchiveVisitor.h"
#include "VerseVM/VVMTransaction.h"
#include "VerseVM/VVMValuePrinting.h"
#include "VerseVM/VVMVerseModuleClass.h"
#include "VerseVM/VVMWriteBarrier.h"

namespace Verse
{

DEFINE_DERIVED_VCPPCLASSINFO(VMapBase);

template <typename TVisitor>
void VMapBase::VisitReferencesImpl(TVisitor& Visitor)
{
	FCellUniqueLock Lock(Mutex);

	Visitor.VisitAux(Data.Get().GetPtr(), TEXT("Data")); // Visit the buffer we allocated for the array as Aux memory
	Visitor.VisitAux(SequenceData.Get().GetPtr(), TEXT("SequenceData"));

	// Visit elements without RangedForIterator. The iterator follows placeholders, but the GC needs to mark them.
	for (uint32 Index = 0; Index < SequenceLength; ++Index)
	{
		PairType& Pair = GetPairTable()[GetSequenceTable()[Index]];
		if (!IsRemoved(Pair))
		{
			Visitor.Visit(Pair, TEXT(""));
		}
	}
}

ECompares VMapBase::EqualImpl(FAllocationContext Context, VCell* Other, const TFunction<void(::Verse::VValue, ::Verse::VValue)>& HandlePlaceholder)
{
	if (!Other->IsA<VMapBase>())
	{
		return ECompares::Neq;
	}

	VMapBase& OtherMap = Other->StaticCast<VMapBase>();
	if (Num() != OtherMap.Num())
	{
		return ECompares::Neq;
	}

	// Walk both in order with iterators rather than by index, since either map may have removed
	// entries in its sequence table
	for (RangedForIterator It0 = begin(), It1 = OtherMap.begin(); It0 != end(); ++It0, ++It1)
	{
		TPair<VValue, VValue> P0 = *It0;
		TPair<VValue, VValue> P1 = *It1;
		if (ECompares CmpKey = VValue::Equal(Context, P0.Key, P1.Key, HandlePlaceholder); CmpKey != ECompares::Eq)
		{
			return CmpKey;
		}
		if (ECompares CmpVal = VValue::Equal(Context, P0.Value, P1.Value, HandlePlaceholder); CmpVal != ECompares::Eq)
		{
			return CmpVal;
		}
	}
	return ECompares::Eq;
}

uint32 VMapBase::GetTypeHashImpl()
{
	uint32 Result = 0;
	for (auto MapIt : *this)
	{
		Result = ::HashCombineFast(Result, ::HashCombineFast(GetTypeHash(MapIt.Key), GetTypeHash(MapIt.Value)));
	}
	return Result;
}

void VMapBase::VisitMembersImpl(FAllocationContext Context, FDebuggerVisitor& Visitor)
{
	Visitor.VisitMap([this, &Visitor] {
		for (TPair<VValue, VValue> Pair : *this)
		{
			Visitor.Visit(Pair.Key, "Key");
			Visitor.Visit(Pair.Value, "Value");
		}
	});
}

void VMapBase::AppendToStringImpl(FAllocationContext Context, FUtf8StringBuilderBase& Builder, EValueStringFormat Format, TSet<const void*>& VisitedObjects, uint32 RecursionDepth)
{
	if (!IsCellFormat(Format))
	{
		Builder << UTF8TEXT("map{");
	}

	FUtf8StringView Separator = UTF8TEXT("");
	for (TPair<VValue, VValue> Pair : *this)
	{
		Builder << Separator;
		Separator = UTF8TEXT(", ");

		Pair.Key.AppendToString(Context, Builder, Format, VisitedObjects, RecursionDepth + 1);
		Builder << UTF8TEXT(" => ");
		Pair.Value.AppendToString(Context, Builder, Format, VisitedObjects, RecursionDepth + 1);
	}

	if (!IsCellFormat(Format))
	{
		Builder << UTF8TEXT("}");
	}
}

TSharedPtr<FJsonValue> VMapBase::ToJSONImpl(FRunningContext Context, EValueJSONFormat Format, TMap<const void*, EVisitState>& VisitedObjects, FToJsonCallback Callback, uint32 RecursionDepth, FJsonObject* Defs)
{
	TArray<TSharedPtr<FJsonValue>> Array;
	Array.Reserve(Num());
	FString KeyString = Format == EValueJSONFormat::Persistence ? Persistence::KeyKey : TEXT("Key");
	FString ValueString = Format == EValueJSONFormat::Persistence ? Persistence::ValueKey : TEXT("Value");
	for (auto&& [Key, Value] : *this)
	{
		TSharedPtr<FJsonValue> JsonKey = Key.ToJSON(Context, Format, VisitedObjects, Callback, RecursionDepth, Defs);
		if (!JsonKey)
		{
			return nullptr;
		}
		TSharedPtr<FJsonValue> JsonValue = Value.ToJSON(Context, Format, VisitedObjects, Callback, RecursionDepth, Defs);
		if (!JsonValue)
		{
			return nullptr;
		}
		TSharedRef<FJsonObject> Entry = MakeShared<FJsonObject>();
		// Wrap in an object to match legacy representation.
		Entry->SetField(KeyString, Wrap(::MoveTemp(JsonKey), Format));
		Entry->SetField(ValueString, Wrap(::MoveTemp(JsonValue), Format));
		Array.Add(MakeShared<FJsonValueObject>(::MoveTemp(Entry)));
	}
	return MakeShared<FJsonValueArray>(::MoveTemp(Array));
}

void VMapBase::SerializeImpl(FAllocationContext Context, FStructuredArchiveVisitor& Visitor)
{
	if (Visitor.IsLoading())
	{
		int32 ScratchNumElements = 0;
		Visitor.Visit(ScratchNumElements, TEXT("NumElements"));
		Visitor.VisitArray(TEXT("Elements"), [this, Context, &Visitor, ScratchNumElements] {
			FCellUniqueLock Lock(Mutex);

			Reserve(Context, ScratchNumElements * 2);
			for (uint64 I = 0; I < ScratchNumElements; ++I)
			{
				TPair<VValue, VValue> Pair;
				Visitor.Visit(Pair, TEXT(""));

				uint32 KeyHash = GetTypeHash(Pair.Key);
				AddWithoutLocking(Context, KeyHash, Pair.Key, Pair.Value);
			}
		});
	}
	else if (Visitor.IsModifying())
	{
		// Unlike loading, the map already exists. The iterator only yields pairs by value, so visit a copy and write the visited values
		// back into the existing entries, as arrays and options do when visited in place. Keys are not written back.
		Visitor.Visit(NumElements, TEXT("NumElements"));

		TArray<TPair<VValue, VValue>> Elements;
		TArray<TPair<VValue, VValue>> OldElements;
		{
			FCellUniqueLock Lock(Mutex);
			Elements.Reserve(NumElements);
			for (RangedForIterator It = begin(); It != end(); ++It)
			{
				Elements.Add(*It);
			}
			OldElements = Elements;
		}
		Visitor.Visit(Elements.GetData(), Elements.Num(), TEXT("Elements"));

		for (int32 Index = 0; Index < Elements.Num(); ++Index)
		{
			ensureMsgf(Elements[Index].Key == OldElements[Index].Key, TEXT("%s replaced a Verse map key, which is not supported. The key is left unchanged."), *Visitor.GetArchiveName());
		}

		FCellUniqueLock Lock(Mutex);
		PairType* PairTable = GetPairTable();
		SequenceType* SequenceTable = GetSequenceTable();
		// The copy only holds live pairs, but the sequence table still has removed slots.
		// Skip those while walking the sequence table so each live slot lines up with its copy.
		for (uint32 Index = 0, LiveIndex = 0; Index < SequenceLength && LiveIndex < static_cast<uint32>(Elements.Num()); ++Index)
		{
			PairType& StoredPair = PairTable[SequenceTable[Index]];
			if (IsRemoved(StoredPair))
			{
				continue;
			}
			if (StoredPair.Value.Follow() == OldElements[LiveIndex].Value)
			{
				StoredPair.Value.Set(Context, Elements[LiveIndex].Value);
			}
			++LiveIndex;
		}
	}
	else
	{
		Visitor.Visit(NumElements, TEXT("NumElements"));
		Visitor.Visit(begin(), end(), TEXT("Elements"));
	}
}

AUTORTFM_DISABLE inline VValue FindInPairDataByHashWithSlot(FAllocationContext Context, VMapBase::PairType* PairData, uint32 Capacity, uint32 Hash, VValue Key, uint32* OutSlot)
{
	check(Capacity > 0);
	uint32 HashMask = Capacity - 1;
	uint32 Slot = Hash & HashMask;
	uint32 LoopCount = 0;
	while (!PairData[Slot].Key.Get().IsUninitialized() && LoopCount++ < Capacity)
	{
		// A removed slot still belongs to the collision chain, so keep walking past it
		if (VMapBase::IsRemoved(PairData[Slot]))
		{
			Slot = (Slot + 1) & HashMask;
			continue;
		}
		if (ECompares Cmp = VValue::Equal(Context, PairData[Slot].Key.Get(), Key, [](VValue Left, VValue Right) {}); Cmp == ECompares::Eq)
		{
			*OutSlot = Slot;
			return PairData[Slot].Value.Follow();
		}
		Slot = (Slot + 1) & HashMask; // dumb linear probe, @TODO: something better
	}
	*OutSlot = Slot;
	return VValue();
}

VValue VMapBase::FindByHashWithSlot(FAllocationContext Context, uint32 Hash, VValue Key, uint32* OutSlot)
{
	return FindInPairDataByHashWithSlot(Context, GetPairTable(), Capacity, Hash, Key, OutSlot);
}

void VMapBase::Reserve(FAllocationContext Context, uint32 InCapacity)
{
	uint32 NewCapacity = FMath::RoundUpToPowerOfTwo(InCapacity < 8 ? 8 : InCapacity);
	if (NewCapacity <= Capacity)
	{
		return;
	}
	Rehash(Context, NewCapacity);
}

void VMapBase::Rehash(FAllocationContext Context, uint32 NewCapacity)
{
	TAux<PairType> NewData = TAux<PairType>(Context.AllocateAuxCell(GetPairTableSizeForCapacity(NewCapacity)));
	TAux<SequenceType> NewSequenceData = TAux<SequenceType>(Context.AllocateAuxCell(GetSequenceTableSizeForCapacity(NewCapacity)));

	FMemory::Memzero(NewData.GetPtr(), GetPairTableSizeForCapacity(NewCapacity));

	if (Data)
	{
		PairType* OldPairTable = GetPairTable();
		SequenceType* OldSequenceTable = GetSequenceTable();

		PairType* NewPairTable = static_cast<PairType*>(NewData.GetPtr());
		SequenceType* NewSequenceTable = static_cast<SequenceType*>(NewSequenceData.GetPtr());

		int32 NumElementsInsertedIntoNewData = 0;

		for (uint32 ElemIdx = 0; ElemIdx < SequenceLength; ++ElemIdx)
		{
			PairType* OldPair = OldPairTable + OldSequenceTable[ElemIdx];
			if (IsRemoved(*OldPair))
			{
				continue; // Rebuilding is where removed slots are reclaimed
			}
			uint32 NewSlot;
			VValue ExistingValInNewTable = FindInPairDataByHashWithSlot(Context, NewPairTable, NewCapacity, GetTypeHash(OldPair->Key), OldPair->Key.Get(), &NewSlot);
			check(ExistingValInNewTable.IsUninitialized()); // duplicate keys should be impossible since we're building from an existing set of data
			while (!NewPairTable[NewSlot].Key.Get().IsUninitialized())
			{
				NewSlot = (NewSlot + 1) & (NewCapacity - 1); // dumb linear probe, @TODO: something better
			}
			NewPairTable[NewSlot] = {OldPair->Key, OldPair->Value};
			NewSequenceTable[NumElementsInsertedIntoNewData++] = NewSlot;
		}
		check(NumElementsInsertedIntoNewData == NumElements);
	}

	Data.Set(Context, NewData);
	SequenceData.Set(Context, NewSequenceData);
	SequenceLength = NumElements;
	Capacity = NewCapacity;
}

TPair<uint32, bool> VMapBase::AddWithoutLocking(FAllocationContext Context, uint32 KeyHash, VValue Key, VValue Value, bool bTransactional)
{
	checkSlow(!Key.IsUninitialized());
	checkSlow(!Value.IsUninitialized());

	bool bRehashed = false;
	uint32 OldCapacity;
	TAux<PairType> OldData;
	TAux<SequenceType> OldSequenceData;
	const uint32 OldNumElements = NumElements;
	const uint32 OldSequenceLength = SequenceLength;

	// Removed slots still take up room in the pair table, so they count toward the load factor.
	// When most of the occupied slots are removed ones, rebuilding at the same capacity reclaims
	// them instead of growing
	if (2 * SequenceLength >= Capacity) // occupied slots >= Capacity/2
	{
		if (bTransactional)
		{
			bRehashed = true;
			OldCapacity = Capacity;
			OldData = Data.Get();
			OldSequenceData = SequenceData.Get();
		}

		if (4 * NumElements < Capacity)
		{
			Rehash(Context, Capacity);
		}
		else
		{
			Reserve(Context, Capacity * 2);
		}
	}

	bool bAddedNewEntry = false;

	uint32 Slot;
	VValue ExistingVal = FindByHashWithSlot(Context, KeyHash, Key, &Slot);

	if (ExistingVal.IsUninitialized())
	{
		// Never reuses a removed slot: its old sequence entry still points at it
		GetSequenceTable()[SequenceLength++] = Slot;
		++NumElements;
		bAddedNewEntry = true;
	}

	if (ExistingVal != Value)
	{
		PairType* PairTable = GetPairTable();
		checkSlow(PairTable[Slot].Key.Get().IsUninitialized() || ECompares::Eq == VValue::Equal(Context, PairTable[Slot].Key.Get(), Key, [](VValue R, VValue L) {}));
		// See comment below. These can be reverted without locking because the
		// table is zero initialized. So if the GC races with the stores to revert
		// these values, it's guaranteed to see a valid VValue.
		if (bTransactional)
		{
			PairTable[Slot].Get<0>().SetTransactionally(Context, Key);
			PairTable[Slot].Get<1>().SetTransactionally(Context, Value);
		}
		else
		{
			PairTable[Slot].Get<0>().Set(Context, Key);
			PairTable[Slot].Get<1>().Set(Context, Value);
		}
	}

	if (bTransactional && (bRehashed || bAddedNewEntry))
	{
		// TODO: Check that `this` always lives long enough!
		Context.OnAbort([this, bRehashed, OldCapacity, OldData, OldSequenceData, OldNumElements, OldSequenceLength] {
			// It's safe to do this in a different critical section to reverting the
			// stores to key/value because the pair table is zero initialized. The
			// GC is guaranteed to visit valid VValues even if we race with it. It
			// might see uninitialized, the new value, or the old value -- all which
			// are valid VValues.
			FCellUniqueLock Lock(Mutex);

			NumElements = OldNumElements;
			SequenceLength = OldSequenceLength;

			if (bRehashed)
			{
				FRunningContext CurrentContext = FRunningContext(FRunningContextPromise());
				Capacity = OldCapacity;
				Data.Set(CurrentContext, OldData);
				SequenceData.Set(CurrentContext, OldSequenceData);
			}
		});
	}

	bool bReplacedExistingEntry = !bAddedNewEntry;
	return {Slot, bReplacedExistingEntry};
}

bool VMapBase::RemoveTransactionally(FAllocationContext Context, VValue Key)
{
	FCellUniqueLock Lock(Mutex);

	const uint32 KeyHash = GetTypeHash(Key);
	uint32 Slot;
	if (FindByHashWithSlot(Context, KeyHash, Key, &Slot).IsUninitialized())
	{
		return false; // Absent key is a no-op
	}

	PairType& Pair = GetPairTable()[Slot];
	const uint32 OldNumElements = NumElements;
	const uint32 OldSequenceLength = SequenceLength;
	const uint32 OldCapacity = Capacity;
	const TAux<PairType> OldData = Data.Get();
	const TAux<SequenceType> OldSequenceData = SequenceData.Get();

	// Mark the slot removed instead of clearing it. Its sequence entry
	// stays where it is and iteration skips it
	Pair.Get<0>().SetTransactionally(Context, RemovedMarker());
	Pair.Get<1>().SetTransactionally(Context, RemovedMarker());
	--NumElements;

	// Removed slots make lookups walk further, since a probe only stops at an empty slot. Once there
	// are at least half as many removed slots as live keys, rebuild to drop them. The rebuild is O(n),
	// but it needs O(n) removals since the last one, so removal stays O(1) on average. The floor of 8
	// removed slots keeps a small map from rebuilding on almost every removal. Rebuilding at 4x the live
	// count, but never above the current capacity, lets a map that lost most of its keys shrink, while
	// leaving room before the next growth
	const uint32 NumRemoved = SequenceLength - NumElements;
	bool bRehashed = false;
	if (NumRemoved >= 8 && 2 * NumRemoved >= NumElements)
	{
		const uint32 NewCapacity = FMath::Min(Capacity, FMath::RoundUpToPowerOfTwo(FMath::Max(8u, 4 * NumElements)));
		Rehash(Context, NewCapacity);
		bRehashed = true;
	}

	Context.OnAbort([this, bRehashed, OldNumElements, OldSequenceLength, OldCapacity, OldData, OldSequenceData] {
		FCellUniqueLock Lock(Mutex);
		NumElements = OldNumElements;
		SequenceLength = OldSequenceLength;
		if (bRehashed)
		{
			// The marker written into the old table is undone by the transaction itself
			FRunningContext CurrentContext = FRunningContext(FRunningContextPromise());
			Capacity = OldCapacity;
			Data.Set(CurrentContext, OldData);
			SequenceData.Set(CurrentContext, OldSequenceData);
		}
	});

	return true;
}

template <typename FunctionType>
void VMapBase::ForEachImpl(FunctionType F)
{
	PairType* PairTable = GetPairTable();
	SequenceType* SequenceTable = GetSequenceTable();
	for (uint32 I = 0, Last = SequenceLength; I != Last; ++I)
	{
		PairType& Pair = PairTable[SequenceTable[I]];
		if (!IsRemoved(Pair))
		{
			F(Pair);
		}
	}
}

template <typename FunctionType>
void VMapBase::ForEach(FunctionType F)
{
	ForEachImpl([&](PairType& Pair) {
		F(Pair.Key.Get(), Pair.Value.Get());
	});
}

template <typename MapType, typename FunctionType>
MapType& VMapBase::TraverseImpl(FAllocationContext Context, FunctionType F)
{
	MapType& Result = VMapBase::New<MapType>(Context, Num());
	ForEachImpl([&](PairType& Pair) {
		VValue Key = Pair.Key.Get();
		Result.AddWithoutLocking(Context, GetTypeHash(Key), Key, F(Pair));
	});
	return Result;
}

template <typename MapType, typename FunctionType>
MapType& VMapBase::Traverse(FAllocationContext Context, FunctionType F)
{
	return TraverseImpl<MapType>(Context, [&](PairType& Pair) {
		return F(Pair.Key.Get(), Pair.Value.Get());
	});
}

VValue VMapBase::MeltImpl(FAllocationContext Context)
{
	return Traverse<VMutableMap>(Context, [&](VValue Key, VValue Value) {
		return VValue::Melt(Context, Value.Follow());
	});
}

void VMutableMap::AddKeySetAwaitTask(FAllocationContext Context, VTask& Task)
{
	if (!KeyAddedSignal)
	{
		AUTORTFM_SANITIZER_DISABLE_SCOPE();
		KeyAddedSignal.Set(Context, VRef::New(Context));
	}
	KeyAddedSignal->AddAwaitTask(Context, Task);
}

FOpResult VMutableMap::FreezeImpl(FAllocationContext Context, VTask* Task)
{
	if (Task && Task->AwaitPC)
	{
		AddKeySetAwaitTask(Context, *Task);
	}

	VValue Result = TraverseImpl<VMap>(Context, [&](PairType& Pair) {
		VValue Key = Pair.Key.Get();
		VValue Value = Pair.Value.Get();
		VValue UnwrappedValue = UnwrapTransparentRef(Context, Value, Task, [&](VValue Value) {
			AUTORTFM_SANITIZER_DISABLE_SCOPE();
			Pair.Value.Set(Context, Value);
		});
		FOpResult FrozenValue = VValue::Freeze(Context, UnwrappedValue, Task);
		V_DIE_UNLESS(FrozenValue.IsReturn());
		return FrozenValue.Value;
	});
	V_RETURN(Result);
}

VPersistentMap& VPersistentMap::Register(FAllocationContext Context, FString Path, FString RelativePath, EPersistenceExternalAccess ExternalAccess, UObject* Outer, VValue ValueType)
{
	std::byte* Buffer = Context.Allocate(FHeap::DestructorSpace, sizeof(VPersistentMap));
	VPersistentMap& Result = *new (Buffer) VPersistentMap(Context, Path, RelativePath, ExternalAccess, ValueType);
	FString PackagePath = Outer->GetPackage()->GetName();
	Result.RegisterWithSaveService(FPackageName::GetPackageMountPoint(PackagePath));
	if (UVerseModuleClass* ModuleClass = Cast<UVerseModuleClass>(Outer->GetClass()))
	{
		ModuleClass->SetHasPersistentMaps();
	}
	return Result;
}

void VPersistentMap::SerializeLayout(FAllocationContext Context, VPersistentMap*& This, FStructuredArchiveVisitor& Visitor)
{
	if (Visitor.IsLoading())
	{
		This = new (Context.Allocate(FHeap::DestructorSpace, sizeof(VPersistentMap))) VPersistentMap(Context);
	}
}

void VPersistentMap::SerializeImpl(FAllocationContext Context, FStructuredArchiveVisitor& Visitor)
{
	VMapBase::SerializeImpl(Context, Visitor);
	Visitor.Visit(ValueType, TEXT("ValueType"));

	if (Visitor.IsLoading())
	{
		FUtf8String ScratchPath;
		Visitor.Visit(ScratchPath, TEXT("Path"));
		Path = FString(::MoveTemp(ScratchPath));
		FUtf8String ScratchRelativePath;
		Visitor.Visit(ScratchRelativePath, TEXT("RelativePath"));
		RelativePath = FString(::MoveTemp(ScratchRelativePath));
		uint8 ScratchExternalAccess;
		Visitor.Visit(ScratchExternalAccess, TEXT("ExternalAccess"));
		ExternalAccess = static_cast<EPersistenceExternalAccess>(ScratchExternalAccess);
		FString PackagePath = Visitor.GetArchiveName();
		RegisterWithSaveService(FPackageName::GetPackageMountPoint(PackagePath));
	}
	else
	{
		FUtf8String ScratchPath(Path);
		Visitor.Visit(ScratchPath, TEXT("Path"));
		FUtf8String ScratchRelativePath(RelativePath);
		Visitor.Visit(ScratchRelativePath, TEXT("RelativePath"));
		std::uint8_t ScratchExternalAccess = static_cast<uint8>(ExternalAccess);
		Visitor.Visit(ScratchExternalAccess, TEXT("ExternalAccess"));
	}
}

void VPersistentMap::NotifyKeyUpdate(FAllocationContext Context, VValue Key)
{
	Context.OnCommit([this, Key] {
		FAllocationContext Context = FAllocationContextPromise();
		VValue MeltedValue = Find(Context, Key);
		if (VRef* TransparentRef = MeltedValue.ExtractTransparentRef())
		{
			MeltedValue = TransparentRef->Get(Context);
		}
		FOpResult FreezeResult = VValue::Freeze(Context, MeltedValue, /*Task*/ nullptr);
		V_DIE_UNLESS(FreezeResult.IsReturn());
		FUpdatedPersistentPairVM Pair(Path, RelativePath, Key, FreezeResult.Value);
		VerseVM::GetEngineEnvironment()->GetPersistence()->UpdatePersistentPairs(&Pair, &Pair + 1);
	});
}

template <typename TVisitor>
void VPersistentMap::VisitReferencesImpl(TVisitor& Visitor)
{
	Visitor.Visit(ValueType, TEXT("ValueType"));
}

void VPersistentMap::RegisterWithSaveService(FName MountPointName)
{
	VerseVM::GetEngineEnvironment()->GetPersistence()->AddPersistentMap(Path, RelativePath, ExternalAccess, MountPointName.ToString(), *this);
}

DEFINE_DERIVED_VCPPCLASSINFO(VMap);
DEFINE_TRIVIAL_VISIT_REFERENCES(VMap);
TGlobalTrivialEmergentTypePtr<&VMap::StaticCppClassInfo> VMap::GlobalTrivialEmergentType;

DEFINE_DERIVED_VCPPCLASSINFO(VMutableMap);
TGlobalTrivialEmergentTypePtr<&VMutableMap::StaticCppClassInfo> VMutableMap::GlobalTrivialEmergentType;

template <typename TVisitor>
void VMutableMap::VisitReferencesImpl(TVisitor& Visitor)
{
	Visitor.Visit(KeyAddedSignal, TEXT("KeyAddedSignal"));
}

DEFINE_DERIVED_VCPPCLASSINFO(VPersistentMap);
TGlobalTrivialEmergentTypePtr<&VPersistentMap::StaticCppClassInfo> VPersistentMap::GlobalTrivialEmergentType;

} // namespace Verse
#endif // WITH_VERSE_VM || defined(__INTELLISENSE__)
