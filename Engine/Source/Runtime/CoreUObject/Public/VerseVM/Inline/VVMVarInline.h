// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "VerseVM/VVMRestValue.h"
#include "VerseVM/VVMTask.h"
#include "VerseVM/VVMTransaction.h"
#include "VerseVM/VVMVar.h"

namespace Verse
{
inline void VRestValue::SetTransactionally(FAllocationContext Context, VValue NewValue)
{
	checkSlow(!NewValue.IsRoot());
	Value.SetTransactionally(Context, NewValue);
}

template <typename UnaryFunction>
inline bool VVarAwaitTasks::Any(UnaryFunction F) const
{
	for (auto I = Tasks.CreateConstIterator(); I; ++I)
	{
		if (!ContainsEntry(*I->Key, *I->Value))
		{
			continue;
		}
		if (F(*I->Key))
		{
			return true;
		}
	}
	return false;
}

inline void VVar::Set(FAllocationContext Context, VValue NewValue)
{
	return Value.SetTransactionally(Context, NewValue);
}
} // namespace Verse
#endif // WITH_VERSE_VM
