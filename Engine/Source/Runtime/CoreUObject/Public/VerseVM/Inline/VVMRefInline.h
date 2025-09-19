// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "VerseVM/VVMRef.h"
#include "VerseVM/VVMRestValue.h"
#include "VerseVM/VVMTask.h"
#include "VerseVM/VVMTransaction.h"

namespace Verse
{
inline void VRestValue::SetTransactionally(FAllocationContext Context, VValue NewValue)
{
	checkSlow(!NewValue.IsRoot());
	Value.SetTransactionally(Context, NewValue);
}

inline void VRestValue::SetTrailed(FAllocationContext Context, VValue NewValue)
{
	checkSlow(!NewValue.IsRoot());
	Value.SetTrailed(Context, NewValue);
}

template <typename UnaryFunction>
inline bool VRefRareData::AnyAwaitTask(UnaryFunction F) const
{
	AutoRTFM::UnreachableIfClosed("#jira SOL-8415");

	TMap<VTask*, int32> Visited;
	for (auto Last = AwaitTasks.GetData(), I = Last + AwaitTasks.Num(); I != Last; --I)
	{
		auto& [Task, AwaitPC] = *(I - 1);
		if (!ContainsAwaitTask(*Task, *AwaitPC))
		{
			continue;
		}
		if (Visited.Contains(Task.Get()))
		{
			continue;
		}
		Visited.Emplace(Task.Get(), I - Last - 1);
	}
	for (auto Last = AwaitTasks.Num(), I = 0; I != Last; ++I)
	{
		auto& [Task, AwaitPC] = AwaitTasks[I];
		if (!ContainsAwaitTask(*Task, *AwaitPC))
		{
			continue;
		}
		if (Visited[Task.Get()] != I)
		{
			continue;
		}
		if (F(*Task))
		{
			return true;
		}
	}
	return false;
}

inline void VRef::Set(FAllocationContext Context, VValue NewValue)
{
	return Value.SetTransactionally(Context, NewValue);
}
} // namespace Verse
#endif // WITH_VERSE_VM
