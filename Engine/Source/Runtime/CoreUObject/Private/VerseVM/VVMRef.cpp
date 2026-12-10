// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "VerseVM/VVMRef.h"
#include "VerseVM/Inline/VVMAbstractVisitorInline.h"
#include "VerseVM/Inline/VVMCellInline.h"
#include "VerseVM/Inline/VVMMarkStackVisitorInline.h"
#include "VerseVM/Inline/VVMRefInline.h"
#include "VerseVM/Inline/VVMValueInline.h"
#include "VerseVM/Inline/VVMWriteBarrierInline.h"
#include "VerseVM/VVMBytecodesAndCaptures.h"
#include "VerseVM/VVMCppClassInfo.h"
#include "VerseVM/VVMNativeAllocationGuard.h"
#include "VerseVM/VVMStructuredArchiveVisitor.h"
#include "VerseVM/VVMTask.h"
#include "VerseVM/VVMValuePrinting.h"

namespace Verse
{
DEFINE_DERIVED_VCPPCLASSINFO(VRefRareData);
TGlobalTrivialEmergentTypePtr<&VRefRareData::StaticCppClassInfo> VRefRareData::EmergentType;

template <typename TVisitor>
void VRefRareData::VisitReferencesImpl(TVisitor& Visitor)
{
	Visitor.Visit(Domain, TEXT("Domain"));
	Visitor.Visit(PredictsOwner, TEXT("PredictsOwner"));
	// A ref set or an AutoRTFM undo can store a new live task at any time without the cell lock, so clear only the ended
	// task that was read. A store that wins ran the write barrier first, and Visit reads the slot again. An undo can only
	// run while marking is still on, since a collection cannot finish while a transaction is in flight.
	VTask* const ObservedLiveTask = LiveTask.LoadForCollector();
	const bool bClearedEndedTask = ObservedLiveTask
		&& ObservedLiveTask->bEndCommitted.load(std::memory_order_acquire)
		&& LiveTask.ClearIfEqual(ObservedLiveTask);
	if (!bClearedEndedTask && LiveTask)
	{
		Visitor.Visit(LiveTask, TEXT("LiveTask"));
	}

	FCellUniqueLock Lock(Mutex);
	for (auto I = AwaiterBuffer.CreateIterator(); I; ++I)
	{
		// Prune by committed arming epoch, not ContainsAwaitTask: a task that cannot be signalled right now may still
		// be arming its await, and this thread cannot read its scheduling state safely. An entry registered in a pass
		// that rolled back is kept, and keeps its task alive, until the task commits a later arming epoch, ends or is
		// terminated.
		if (I->ArmingEpoch >= I->Task->CommittedAwaitArmingEpoch.load(std::memory_order_relaxed))
		{
			Visitor.Visit(I->Task, TEXT("Tasks"));
		}
		else
		{
			I->Detach(AwaiterBuffer, AwaiterHeader);
			I.RemoveCurrent();
		}
	}
	Visitor.ReportNativeBytes(GetAllocatedSize());
}

void VRefRareData::SetLiveTask(FAllocationContext Context, VTask* Task)
{
	LiveTask.SetTransactionally(Context, Task);
}

VTask* VRefRareData::GetLiveTask() const
{
	return LiveTask.Get();
}

void VRefRareData::AddAwaitTask(FAccessContext Context, VTask& Task)
{
	// Not undone on abort: the await guard that registers runs in a failure context, which fails when the await is
	// first armed (bArmAndFail) and whenever the guard fails, and the task must still wake for what the guard read.
	// Entries from an outer pass that rolls back are pruned once the task commits a later arming epoch.
	FCellUniqueLock Lock(Mutex);
	TNativeAllocationGuard NativeAllocationGuard{this};
	FRefAwaiter Key{Context, Task, *Task.AwaitPC};
	const uint64 NewEpoch = Task.AwaitArmingEpoch.load(std::memory_order_relaxed);
	FSetElementId ElementId;
	FRefAwaiter* Awaiter;
	if (ElementId = AwaiterBuffer.FindId(Key); ElementId.IsValidId())
	{
		Awaiter = &AwaiterBuffer[ElementId];
		Awaiter->ArmingEpoch = NewEpoch;
		Awaiter->Detach(AwaiterBuffer, AwaiterHeader);
	}
	else
	{
		ElementId = AwaiterBuffer.Emplace(::MoveTemp(Key));
		Awaiter = &AwaiterBuffer[ElementId];
	}
	Awaiter->Attach(AwaiterBuffer, AwaiterHeader, ElementId);
}

bool VRefRareData::ContainsAwaitTask(const VTask& Task, const FOp& AwaitPC)
{
	if (Task.bRunning)
	{
		return false;
	}
	// Rely on transactional `ResumePC` updates to know when this map
	// entry's addition should have been rolled back or when this map
	// entry's task has moved passed the `await`.
	if (Task.ResumePC != &AwaitPC)
	{
		return false;
	}
	return true;
}

DEFINE_DERIVED_VCPPCLASSINFO(VRef);
TGlobalTrivialEmergentTypePtr<&VRef::StaticCppClassInfo> VRef::GlobalTrivialEmergentType;

template <typename TVisitor>
void VRef::VisitReferencesImpl(TVisitor& Visitor)
{
	Visitor.Visit(Value, TEXT("Value"));
	Visitor.Visit(RareData, TEXT("RareData"));
}

void VRef::AddAwaitTask(FAllocationContext Context, VTask& AwaitTask)
{
	if (!RareData)
	{
		RareData.Set(Context, VRefRareData::New(Context, {}));
	}
	RareData->AddAwaitTask(Context, AwaitTask);
}

void VRef::AppendToStringImpl(FAllocationContext Context, FUtf8StringBuilderBase& Builder, EValueStringFormat Format, TSet<const void*>& VisitedObjects, uint32 RecursionDepth)
{
	Get(Context).AppendToString(Context, Builder, Format, VisitedObjects, RecursionDepth + 1);
}

TSharedPtr<FJsonValue> VRef::ToJSONImpl(FRunningContext Context, EValueJSONFormat Format, TMap<const void*, EVisitState>& VisitedObjects, FToJsonCallback Callback, uint32 RecursionDepth, FJsonObject* Defs)
{
	return Get(Context).ToJSON(Context, Format, VisitedObjects, Callback, RecursionDepth, Defs);
}

void VRef::SerializeLayout(FAllocationContext Context, VRef*& This, FStructuredArchiveVisitor& Visitor)
{
	if (Visitor.IsLoading())
	{
		This = &VRef::New(Context, {});
	}
}

void VRef::VisitMembersImpl(FAllocationContext Context, FDebuggerVisitor& Visitor)
{
	if (Value.IsRoot())
	{
		return;
	}
	VCell* Cell = Value.Get(Context).ExtractCell();
	if (!Cell)
	{
		return;
	}
	Cell->VisitMembers(Context, Visitor);
}

void VRef::SerializeImpl(FAllocationContext Context, FStructuredArchiveVisitor& Visitor)
{
	Visitor.Visit(Value, TEXT("Value"));

	// VRefRareData has no serializer, and copies of this ref share it. A ref whose rare data holds only its
	// predicts binding is therefore written without rare data, and UVerseClass::PeekField binds it again
	// when its field is loaded.
	if (!Visitor.IsLoading() && RareData && RareData->HasOnlyPredictsField())
	{
		TWriteBarrier<VRefRareData> NoRareData;
		Visitor.Visit(NoRareData, TEXT("RareData"));
		return;
	}
	Visitor.Visit(RareData, TEXT("RareData"));
}

VTask* VRef::GetLiveTask() const
{
	return RareData ? RareData->GetLiveTask() : nullptr;
}

void VRef::SetPredictsField(FAllocationContext Context, VValue Owner, const FAnsiString& FieldName)
{
	if (!RareData)
	{
		RareData.Set(Context, VRefRareData::New(Context, {}));
	}
	RareData->SetPredictsField(Context, Owner, FieldName);
}

void VRef::SetLiveTask(FAllocationContext Context, VTask* Task)
{
	if (!RareData)
	{
		RareData.Set(Context, VRefRareData::New(Context, {}));
	}
	RareData->SetLiveTask(Context, Task);
}

DEFINE_DERIVED_VCPPCLASSINFO(VBatchedRefs);
TGlobalTrivialEmergentTypePtr<&VBatchedRefs::StaticCppClassInfo> VBatchedRefs::GlobalTrivialEmergentType;

template <typename TVisitor>
void VBatchedRefs::VisitReferencesImpl(TVisitor& Visitor)
{
	Visitor.Visit(BatchedRefs, TEXT("BatchedRefs"));
}
} // namespace Verse

#endif // WITH_VERSE_VM || defined(__INTELLISENSE__)
