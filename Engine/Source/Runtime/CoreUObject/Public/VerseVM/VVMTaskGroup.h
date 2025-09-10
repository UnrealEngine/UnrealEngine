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

	/** Adds an existing VTask to the group. */
	COREUOBJECT_API void AddTask(FAllocationContext Context, VTask& Task);

	/** Removes a VTask from the group. Does not terminate or otherwise affect the task itself. */
	COREUOBJECT_API bool RemoveTask(FAllocationContext, VTask& Task);

	/** Adds an existing VTask to the group. Supports rollback. */
	COREUOBJECT_API void AddTaskTransactionally(FAllocationContext Context, VTask& Task);

	/** Removes a VTask from the group. Supports rollback. Does not terminate or otherwise affect the task itself. */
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
