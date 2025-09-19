// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "Containers/Set.h"
#include "VerseVM/VVMCell.h"
#include "VerseVM/VVMContext.h"
#include "VerseVM/VVMMutableArray.h"
#include "VerseVM/VVMTask.h"
#include "VerseVM/VVMWeakBarrier.h"

namespace Verse
{

struct VTaskGroup : VCell
{
	DECLARE_DERIVED_VCPPCLASSINFO(COREUOBJECT_API, VCell);
	COREUOBJECT_API static TGlobalTrivialEmergentTypePtr<&StaticCppClassInfo> GlobalTrivialEmergentType;

	static VTaskGroup& New(FAllocationContext Context)
	{
		// Our active-tasks set has a destructor; its elements are weak and must participate in census.
		return *new (Context.Allocate(FHeap::DestructorAndCensusSpace, sizeof(VTaskGroup))) VTaskGroup(Context);
	}

	/** Reports if there are any active tasks in the group; analogous to `GetNumActive() > 0`. */
	COREUOBJECT_API bool HasActiveTasks() const;

	/** Reports the number of tasks in the group. The exact number is considered an implementation detail and is meant for use in unit tests. */
	COREUOBJECT_API int64 GetNumActive() const;

	/** If the passed-in VTask is top-level, adds it to the task group and returns true; returns false otherwise. */
	COREUOBJECT_API bool AddTask(FAllocationContext, VTask& Task);

	/** Removes a VTask from the group. Does not terminate or otherwise affect the task itself. Returns true if the VTask was contained in the group. */
	COREUOBJECT_API bool RemoveTask(FAllocationContext, VTask& Task);

	/** If the passed-in VTask is top-level, adds it to the task group (transactionally) and returns true; returns false otherwise. */
	COREUOBJECT_API bool AddTaskTransactionally(FAllocationContext, VTask& Task);

	/** Removes a VTask from the group. Supports rollback. Does not terminate or otherwise affect the task itself. Returns true if the VTask was contained in the group. */
	COREUOBJECT_API bool RemoveTaskTransactionally(FAllocationContext, VTask& Task);

	/** Terminates every VTask in the group. This is not safe to do when VTasks are running; only terminate at the top level, or during unwinding. */
	COREUOBJECT_API void TerminateAll(FAllocationContext Context);

private:
	VTaskGroup(FAllocationContext Context)
		: VCell(Context, &GlobalTrivialEmergentType.Get(Context))
	{
	}

	VTask* GetAnyTask();

	void ConductCensusImpl();

	TSet<TWeakBarrier<VTask>> ActiveTasks;
};

} // namespace Verse

#endif // WITH_VERSE_VM
