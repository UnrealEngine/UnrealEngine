// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "VerseVM/VVMTaskGroup.h"
#include "VerseVM/Inline/VVMAbstractVisitorInline.h"
#include "VerseVM/Inline/VVMCellInline.h"
#include "VerseVM/Inline/VVMMarkStackVisitorInline.h"
#include "VerseVM/VVMAbstractVisitor.h"
#include "VerseVM/VVMCppClassInfo.h"
#include "VerseVM/VVMTransaction.h"

namespace Verse
{

DEFINE_DERIVED_VCPPCLASSINFO(VTaskGroup);
DEFINE_TRIVIAL_VISIT_REFERENCES(VTaskGroup);
TGlobalTrivialEmergentTypePtr<&VTaskGroup::StaticCppClassInfo> VTaskGroup::GlobalTrivialEmergentType;

void VTaskGroup::ConductCensusImpl()
{
	FCellUniqueLock Lock(Mutex);
	for (auto It = WeakActiveTasks.CreateIterator(); It; ++It)
	{
		if (!FHeap::IsMarked(*It))
		{
			It.RemoveCurrent();
		}
	}
}

int64 VTaskGroup::GetNumActive() const
{
	FAccessContext Context = FAccessContextPromise{};

	FCellUniqueLock Lock(Mutex);

	int64 Num = 0;
	for (auto It = WeakActiveTasks.CreateConstIterator(); It; ++It)
	{
		if (VCell* RootTask = Context.RunWeakReadBarrier(*It))
		{
			Num += static_cast<VTask*>(RootTask)->GetNumChildrenRecursively() + 1;
		}
	}
	return Num;
}

bool VTaskGroup::HasActiveTasks() const
{
	FCellUniqueLock Lock(Mutex);
	return !WeakActiveTasks.IsEmpty();
}

bool VTaskGroup::AddTask(FAllocationContext, VTask& Task)
{
	// Only root-level tasks are needed in the task group.
	// Child tasks can be found by walking the task graph.
	if (Task.Parent != nullptr)
	{
		return false;
	}

	FCellUniqueLock Lock(Mutex);
	WeakActiveTasks.Add(&Task);

	return true;
}

bool VTaskGroup::AddTaskTransactionally(FAllocationContext Context, VTask& Task)
{
	// Only root-level tasks are needed in the task group.
	// Child tasks can be found by walking the task graph.
	if (Task.Parent != nullptr)
	{
		return false;
	}

	bool bAlreadyInGroup = false;
	{
		FCellUniqueLock Lock(Mutex);
		WeakActiveTasks.Add(&Task, &bAlreadyInGroup);
	}
	if (!bAlreadyInGroup)
	{
		Context.OnAbort([this, &Task] {
			FCellUniqueLock Lock(Mutex);
			WeakActiveTasks.Remove(&Task);
		});
	}

	return true;
}

bool VTaskGroup::RemoveTask(FAllocationContext, VTask& Task)
{
	FCellUniqueLock Lock(Mutex);
	return WeakActiveTasks.Remove(&Task) > 0;
}

bool VTaskGroup::RemoveTaskTransactionally(FAllocationContext Context, VTask& Task)
{
	bool bFoundTask = false;
	{
		FCellUniqueLock Lock(Mutex);
		bFoundTask = WeakActiveTasks.Remove(&Task) > 0;
	}
	if (bFoundTask)
	{
		Context.OnAbort([this, &Task] {
			FCellUniqueLock Lock(Mutex);
			WeakActiveTasks.Add(&Task);
		});
	}

	return bFoundTask;
}

void VTaskGroup::TerminateAll(FAllocationContext Context)
{
	while (VTask* Task = GetAnyTask(Context))
	{
		Task->Terminate(Context);
	}
}

VTask* VTaskGroup::GetAnyTask(FAccessContext Context)
{
	FCellUniqueLock Lock(Mutex);
	while (VTask** Element = WeakActiveTasks.FindArbitraryElement())
	{
		if (VTask* Task = static_cast<VTask*>(Context.RunWeakReadBarrier(*Element)))
		{
			return Task;
		}
		else
		{
			WeakActiveTasks.Remove(*Element);
		}
	}
	return nullptr;
}

} // namespace Verse

#endif // WITH_VERSE_VM
