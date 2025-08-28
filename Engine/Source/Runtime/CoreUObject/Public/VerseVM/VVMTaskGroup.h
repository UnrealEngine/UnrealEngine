// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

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

	COREUOBJECT_API static VTaskGroup& New(FAllocationContext Context)
	{
		return *new (Context.AllocateFastCell(sizeof(VTaskGroup))) VTaskGroup(Context);
	}

	/** Reports the number of tasks in the group. */
	COREUOBJECT_API int64 GetNumActive() const
	{
		return ActiveTasks->Num();
	}

	/** Adds an existing VTask from the group. */
	COREUOBJECT_API void AddTask(FAllocationContext Context, VTask& Task)
	{
		ActiveTasks->AddValue(Context, Task);
	}

	/** Removes a VTask from the group. Does not terminate or otherwise affect the task itself. */
	COREUOBJECT_API bool RemoveTask(FAllocationContext Context, VTask& Task);

private:
	COREUOBJECT_API VTaskGroup(FAllocationContext Context)
		: VCell(Context, &GlobalTrivialEmergentType.Get(Context))
		, ActiveTasks(Context, &VMutableArray::New(Context, 0, /*InitialCapacity*/ 4, EArrayType::VValue))
	{
	}

	TWriteBarrier<VMutableArray> ActiveTasks;
};

} // namespace Verse

#endif // WITH_VERSE_VM
