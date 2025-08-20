// Copyright Epic Games, Inc. All Rights Reserved.

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "VerseVM/VVMRef.h"
#include "VerseVM/Inline/VVMAbstractVisitorInline.h"
#include "VerseVM/Inline/VVMCellInline.h"
#include "VerseVM/Inline/VVMMarkStackVisitorInline.h"
#include "VerseVM/Inline/VVMValueInline.h"
#include "VerseVM/Inline/VVMWriteBarrierInline.h"
#include "VerseVM/VVMBytecodesAndCaptures.h"
#include "VerseVM/VVMCppClassInfo.h"
#include "VerseVM/VVMStructuredArchiveVisitor.h"
#include "VerseVM/VVMTask.h"
#include "VerseVM/VVMValuePrinting.h"

namespace Verse
{
DEFINE_DERIVED_VCPPCLASSINFO(VRefRareData);
TGlobalTrivialEmergentTypePtr<&VRefRareData::StaticCppClassInfo> VRefRareData::EmergentType;

COREUOBJECT_API extern FOpErr StopInterpreterSentry;

template <typename TVisitor>
void VRefRareData::VisitReferencesImpl(TVisitor& Visitor)
{
	if (LiveTask)
	{
		if (LiveTask->ResumePC == &StopInterpreterSentry)
		{
			LiveTask.Reset();
		}
		else
		{
			Visitor.Visit(LiveTask, TEXT("LiveTask"));
		}
	}
	UE::TExternalMutex<Private::VCellMutexParams> ExternalMutex{Mutex};
	UE::TUniqueLock Lock{ExternalMutex};
	for (auto I = AwaitTasks.CreateIterator(); I; ++I)
	{
		if (ContainsAwaitTask(*I->Key, *I->Value))
		{
			Visitor.Visit(I->Key, TEXT("Tasks"));
		}
		else
		{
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

void VRefRareData::AddAwaitTask(FAccessContext Context, VTask& Task, const FOp& AwaitPC)
{
	UE::TExternalMutex<Private::VCellMutexParams> ExternalMutex(Mutex);
	UE::TUniqueLock Lock(ExternalMutex);
	TNativeAllocationGuard NativeAllocationGuard{this};
	// `Emplace` invalidates iterators, even when the added element is
	// already in the set.
	TWriteBarrier Key{Context, Task};
	if (!AwaitTasks.Contains(Key))
	{
		AwaitTasks.Emplace(::MoveTemp(Key), &AwaitPC);
	}
}

bool VRefRareData::ContainsAwaitTask(VTask& Task, const FOp& AwaitPC)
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

void VRef::AddAwaitTask(FAllocationContext Context, VTask& AwaitTask, const FOp& AwaitPC)
{
	if (!RareData)
	{
		RareData.Set(Context, VRefRareData::New(Context));
	}
	RareData->AddAwaitTask(Context, AwaitTask, AwaitPC);
}

void VRef::AppendToStringImpl(FUtf8StringBuilderBase& Builder, FAllocationContext Context, EValueStringFormat Format, uint32 RecursionDepth)
{
	Get(Context).AppendToString(Builder, Context, Format, RecursionDepth + 1);
}

void VRef::SerializeLayout(FAllocationContext Context, VRef*& This, FStructuredArchiveVisitor& Visitor)
{
	if (Visitor.IsLoading())
	{
		This = &VRef::New(Context);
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
	Visitor.Visit(RareData, TEXT("RareData"));
}

VTask* VRef::GetLiveTask() const
{
	return RareData ? RareData->GetLiveTask() : nullptr;
}

void VRef::SetLiveTask(FAllocationContext Context, VTask* Task)
{
	if (!RareData)
	{
		RareData.Set(Context, VRefRareData::New(Context));
	}
	RareData->SetLiveTask(Context, Task);
}
} // namespace Verse

#endif // WITH_VERSE_VM || defined(__INTELLISENSE__)
