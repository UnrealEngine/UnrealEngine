// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "Containers/AnsiString.h"
#include "Containers/SparseSet.h"
#include "VerseVM/VVMGlobalTrivialEmergentTypePtr.h"
#include "VerseVM/VVMMutableArray.h"
#include "VerseVM/VVMRestValue.h"
#include "VerseVM/VVMTask.h"
#include "VerseVM/VVMType.h"

namespace Verse
{
enum class EValueStringFormat;
struct FRefAwaiter;
struct VRefRareData;

struct AUTORTFM_DISABLE FRefAwaiterHeader
{
	FRefAwaiterHeader() = default;

	FSetElementId Prev;
	FSetElementId Next;

	// Calls F with each awaiter's element id and the awaiter, in list order. F must not change the list.
	template <typename BinaryFunction>
	void ForEach(const TSparseSet<FRefAwaiter>&, BinaryFunction) const;
};

// A copy of an awaiter entry, taken under the ref's cell lock. Task is only safe to use after
// VRefRareData::IsStillAwaiting confirms the entry.
struct FRefAwaiterSnapshot
{
	VRefRareData* RareData;
	FSetElementId Id;
	VTask* Task;
	const FOp* AwaitPC;
};

using FRefAwaiterSnapshots = TArray<FRefAwaiterSnapshot, TInlineAllocator<8>>;

struct AUTORTFM_DISABLE FRefAwaiter : FRefAwaiterHeader
{
	inline FRefAwaiter(FAccessContext Context, VTask& Task, const FOp& AwaitPC);

	TWriteBarrier<VTask> Task;
	const FOp* AwaitPC;

	// Task->AwaitArmingEpoch when the task last registered this entry.
	uint64 ArmingEpoch;

	friend bool operator==(const FRefAwaiter&, const FRefAwaiter&);

	friend uint32 GetTypeHash(const FRefAwaiter&);

	void Attach(TSparseSet<FRefAwaiter>& Set, FRefAwaiterHeader& Header, FSetElementId ThisElementId)
	{
		Prev = Header.Prev;
		Get(Set, Header, Prev).Next = ThisElementId;
		Next = {};
		Get(Set, Header, Next).Prev = ThisElementId;
	}

	void Detach(TSparseSet<FRefAwaiter>& Set, FRefAwaiterHeader& Header)
	{
		Get(Set, Header, Prev).Next = Next;
		Get(Set, Header, Next).Prev = Prev;
	}

private:
	static FRefAwaiterHeader& Get(TSparseSet<FRefAwaiter>& Set, FRefAwaiterHeader& Header, FSetElementId ElementId)
	{
		if (ElementId.IsValidId())
		{
			return Set[ElementId];
		}
		return Header;
	}
};

struct AUTORTFM_DISABLE VRefRareData : VCell
{
	DECLARE_DERIVED_VCPPCLASSINFO(COREUOBJECT_API, VCell);
	COREUOBJECT_API static TGlobalTrivialEmergentTypePtr<&StaticCppClassInfo> EmergentType;

	static VRefRareData& New(FAllocationContext Context, VValue Domain)
	{
		return *new (Context.Allocate(FHeap::DestructorSpace, sizeof(VRefRareData))) VRefRareData{Context, Domain};
	}

	VValue GetDomain() const
	{
		return Domain.Get();
	}

	VTask* GetLiveTask() const;

	void SetLiveTask(FAllocationContext, VTask*);

	VValue GetPredictsOwner() const
	{
		return PredictsOwner.Get();
	}

	const FAnsiString* GetPredictsFieldName() const
	{
		return PredictsFieldName;
	}

	void SetPredictsField(FAllocationContext Context, VValue Owner, const FAnsiString& FieldName)
	{
		PredictsOwner.Set(Context, Owner);
		PredictsFieldName = &FieldName;
	}

	bool HasOnlyPredictsField() const
	{
		if (!PredictsFieldName || GetDomain() || LiveTask)
		{
			return false;
		}
		FCellUniqueLock Lock(Mutex);
		return AwaiterBuffer.IsEmpty();
	}

	void AddAwaitTask(FAccessContext, VTask&);

	// Appends the awaiters that can be signalled now. Check each copy with IsStillAwaiting before using its task. The
	// copies hold raw pointers: the collector cannot finish a cycle while a transaction is in flight, and Verse code
	// always runs inside one, so they stay valid until the caller returns to the VM's entry point.
	void AppendAwaiters(FRefAwaiterSnapshots& OutAwaiters);

	// Whether the copied awaiter is still in this ref's list for the same task and await, and can still be signalled.
	// A task that registered again since the copy is not skipped: the pass that registered may yet be rolled back
	// (registrations outlive their transaction), and skipping would lose the wake. At worst the task's guard runs again.
	bool IsStillAwaiting(const FRefAwaiterSnapshot& Awaiter);

	template <typename UnaryFunction>
	void ForEachAwaitTask(UnaryFunction);

	template <typename UnaryFunction>
	bool AnyAwaitTask(UnaryFunction);

	size_t GetAllocatedSize() const
	{
		return AwaiterBuffer.GetAllocatedSize();
	}

private:
	explicit VRefRareData(FAllocationContext Context, VValue Domain)
		: VCell{Context, &EmergentType.Get(Context)}
		, Domain{Context, Domain}
	{
		FHeap::ReportAllocatedNativeBytes(GetAllocatedSize());
	}

	VRefRareData(const VRefRareData&) = delete;

	VRefRareData(VRefRareData&&) = delete;

	VRefRareData& operator=(const VRefRareData&) = delete;

	VRefRareData& operator=(VRefRareData&&) = delete;

	~VRefRareData()
	{
		FHeap::ReportDeallocatedNativeBytes(GetAllocatedSize());
	}

	static bool ContainsAwaitTask(const VTask&, const FOp&);

	static bool CanSignal(const FRefAwaiter&);

	TWriteBarrier<VValue> Domain;
	TWriteBarrier<VValue> PredictsOwner;
	// Owned by the owner's UVerseClass, which the visited PredictsOwner keeps alive.
	const FAnsiString* PredictsFieldName = nullptr;
	TWriteBarrier<VTask> LiveTask;
	// The list links entries by element id, so ids must stay stable across removals. A TCompactSet, which TSet is
	// when bUseCompactSetAsDefault is set, moves its last element into the freed slot.
	TSparseSet<FRefAwaiter> AwaiterBuffer;
	FRefAwaiterHeader AwaiterHeader;
};

struct AUTORTFM_DISABLE VRef : VHeapValue
{
	DECLARE_DERIVED_VCPPCLASSINFO(COREUOBJECT_API, VHeapValue);
	COREUOBJECT_API static TGlobalTrivialEmergentTypePtr<&StaticCppClassInfo> GlobalTrivialEmergentType;

	static VRef& New(FAllocationContext Context, VValue Domain = {})
	{
		return *new (Context.AllocateFastCell(sizeof(VRef))) VRef(Context, Domain);
	}

	VValue Get(FAllocationContext Context)
	{
		return Value.Get(Context);
	}

	COREUOBJECT_API void SetPredictsField(FAllocationContext Context, VValue Owner, const FAnsiString& FieldName);

	void Set(FAllocationContext Context, VValue NewValue);

	void SetNonTransactionally(FAccessContext Context, VValue NewValue)
	{
		return Value.Set(Context, NewValue);
	}

	void AppendToStringImpl(FAllocationContext Context, FUtf8StringBuilderBase& Builder, EValueStringFormat Format, TSet<const void*>& VisitedObjects, uint32 RecursionDepth);
	TSharedPtr<FJsonValue> ToJSONImpl(FRunningContext, EValueJSONFormat, TMap<const void*, EVisitState>& VisitedObjects, FToJsonCallback, uint32 RecursionDepth, FJsonObject* Defs);
	static void SerializeLayout(FAllocationContext Context, VRef*& This, FStructuredArchiveVisitor& Visitor);
	void SerializeImpl(FAllocationContext Context, FStructuredArchiveVisitor& Visitor);
	static constexpr bool InstancedCell = true;

	VValue GetDomain() const
	{
		return RareData ? RareData->GetDomain() : VValue{};
	}

	VValue GetPredictsOwner() const
	{
		return RareData ? RareData->GetPredictsOwner() : VValue{};
	}

	VTask* GetLiveTask() const;

	void SetLiveTask(FAllocationContext, VTask*);

	void AddAwaitTask(FAllocationContext, VTask&);

	template <typename UnaryFunction>
	void ForEachAwaitTask(UnaryFunction F) const
	{
		if (RareData)
		{
			RareData->ForEachAwaitTask(F);
		}
	}

	template <typename UnaryFunction>
	bool AnyAwaitTask(UnaryFunction F) const
	{
		return RareData && RareData->AnyAwaitTask(F);
	}

	void AppendAwaiters(FRefAwaiterSnapshots& OutAwaiters) const
	{
		if (RareData)
		{
			RareData->AppendAwaiters(OutAwaiters);
		}
	}

	void VisitMembersImpl(FAllocationContext, FDebuggerVisitor&);

private:
	VRestValue Value;
	TWriteBarrier<VRefRareData> RareData;

	explicit VRef(FAllocationContext Context, VValue Domain)
		: VHeapValue{Context, &GlobalTrivialEmergentType.Get(Context)}
		// TODO: Figure out what split depth meets here.
		, Value{0}
		, RareData{Context, Domain ? &VRefRareData::New(Context, Domain) : nullptr}
	{
	}
};

// There are different designs going on in regards to VNativeRef and VTransparentRef in the VM currently, ie:
//
// VTransparentRef --> We call `UnwrapTransparentRef` in several OpCodes (see LoadField as example) to unwrap these
// and return the VCell it points to which allows us to directly mutate it which is our current impl of VCell 'deep mutability'.
//
// VNativeRef --> The `UnwrapTransparentRef` design does not work here, as we have no 'value' that can be directly passed around, and instead
// we create a VNativeRef when loading out of a native object via VObject::LoadField/UVerseClasss::LoadField and rely on `Freeze` OpCodes
// to unwrap them at the correct point.
//
// Long term, when we implement 'correct' deep mutability we will need to change from directly passing VCell's around to passing
// Ref's around which should let us align these two approaches. But for now they are separate and there may be holes where the VNativeRef
// returned by `LoadField` is not handled by a freeze before being passed to another OpCode and will most likely crash.
template <typename SetType>
AUTORTFM_DISABLE VValue UnwrapTransparentRef(FAllocationContext Context, VValue Value, VTask* Task, SetType Set)
{
	if (VRef* TransparentRef = Value.ExtractTransparentRef())
	{
		if (Task && Task->AwaitPC)
		{
			TransparentRef->AddAwaitTask(Context, *Task);
		}
		return TransparentRef->Get(Context);
	}
	if (Task && Task->AwaitPC)
	{
		VRef& NewRef = VRef::New(Context, {});
		NewRef.SetNonTransactionally(Context, Value);
		NewRef.AddAwaitTask(Context, *Task);
		Set(VValue::TransparentRef(NewRef));
	}
	return Value;
}

struct AUTORTFM_DISABLE VBatchedRefs : VHeapValue
{
	DECLARE_DERIVED_VCPPCLASSINFO(COREUOBJECT_API, VHeapValue);
	COREUOBJECT_API static TGlobalTrivialEmergentTypePtr<&StaticCppClassInfo> GlobalTrivialEmergentType;

	static VBatchedRefs& New(FAllocationContext Context)
	{
		return *new (Context.AllocateFastCell(sizeof(VBatchedRefs))) VBatchedRefs(Context);
	}

	void Add(FAllocationContext Context, VRef& BatchedRef)
	{
		V_DIE_IF(BatchNestingDepth == 0);
		BatchedRefs->AddValueTransactionally(Context, BatchedRef);
	}

	void BeginBatch(FAllocationContext Context)
	{
		Context.WriteTransactionally(BatchNestingDepth, BatchNestingDepth + 1);
	}

	void EndBatch(FAllocationContext Context)
	{
		V_DIE_IF(BatchNestingDepth == 0);
		Context.WriteTransactionally(BatchNestingDepth, BatchNestingDepth - 1);
	}

	bool Batched()
	{
		return BatchNestingDepth != 0;
	}

	template <typename UnaryFunction>
	void ForEach(UnaryFunction F) const
	{
		for (VValue RefValue : *BatchedRefs)
		{
			F(RefValue.StaticCast<VRef>());
		}
	}

	template <typename UnaryFunction>
	bool AnyOf(UnaryFunction F) const
	{
		for (VValue RefValue : *BatchedRefs)
		{
			if (F(RefValue.StaticCast<VRef>()))
			{
				return true;
			}
		}
		return false;
	}

	void Reset(FAllocationContext Context)
	{
		BatchedRefs->ResetTransactionally(Context);
	}

private:
	explicit VBatchedRefs(FAllocationContext Context)
		: VHeapValue{Context, &GlobalTrivialEmergentType.Get(Context)}
		, BatchedRefs{Context, VMutableArray::New(Context)}
	{
	}

	TWriteBarrier<VMutableArray> BatchedRefs;
	uint64 BatchNestingDepth{0};
};
} // namespace Verse
#endif // WITH_VERSE_VM
