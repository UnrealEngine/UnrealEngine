// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "Containers/Set.h"
#include "VerseVM/VVMCell.h"
#include "VerseVM/VVMContext.h"
#include "VerseVM/VVMMutableArray.h"
#include "VerseVM/VVMTask.h"
#include "VerseVM/VVMWriteBarrier.h"

namespace Verse
{

struct VTaskGroup : VCell
{
	DECLARE_DERIVED_VCPPCLASSINFO(COREUOBJECT_API, VCell);
	COREUOBJECT_API static TGlobalTrivialEmergentTypePtr<&StaticCppClassInfo> GlobalTrivialEmergentType;

	static VTaskGroup& New(FAllocationContext Context)
	{
		return *new (Context.Allocate(FHeap::DestructorSpace, sizeof(VTaskGroup))) VTaskGroup(Context);
	}

	/** Reports the number of tasks in the group. */
	COREUOBJECT_API int64 GetNumActive();

	/** If the passed-in VTask is top-level, adds it to the task group and returns true; returns false otherwise. */
	COREUOBJECT_API bool AddTask(FAllocationContext Context, VTask& Task);

	/** Removes a VTask from the group. Does not terminate or otherwise affect the task itself. Returns true if the VTask was contained in the group. */
	COREUOBJECT_API bool RemoveTask(FAllocationContext, VTask& Task);

	/** If the passed-in VTask is top-level, adds it to the task group (transactionally) and returns true; returns false otherwise. */
	COREUOBJECT_API bool AddTaskTransactionally(FAllocationContext Context, VTask& Task);

	/** Removes a VTask from the group. Supports rollback. Does not terminate or otherwise affect the task itself. Returns true if the VTask was contained in the group. */
	COREUOBJECT_API bool RemoveTaskTransactionally(FAllocationContext, VTask& Task);

private:
	VTaskGroup(FAllocationContext Context)
		: VCell(Context, &GlobalTrivialEmergentType.Get(Context))
	{
	}

	TSet<TWriteBarrier<VTask>> ActiveTasks;
};

} // namespace Verse

#endif // WITH_VERSE_VM
