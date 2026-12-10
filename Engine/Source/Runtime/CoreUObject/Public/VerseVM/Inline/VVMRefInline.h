// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "Templates/TypeHash.h"

#include "VerseVM/VVMPredictsMutation.h"
#include "VerseVM/VVMRef.h"
#include "VerseVM/VVMRestValue.h"
#include "VerseVM/VVMTask.h"
#include "VerseVM/VVMTransaction.h"
#include "VerseVM/Inline/VVMWriteBarrierInline.h"

namespace Verse
{
inline void VRestValue::ResetTransactionally(FAllocationContext Context, uint16 SplitDepth)
{
	SetNonCellNorPlaceholderTransactionally(Context, VValue::Root(SplitDepth));
}

inline void VRestValue::SetTransactionally(FAllocationContext Context, VValue NewValue)
{
	checkSlow(!NewValue.IsRoot());
	Value.SetTransactionally(Context, NewValue);
}

inline void VRestValue::SetNonCellNorPlaceholderTransactionally(FAllocationContext Context, VValue NewValue)
{
	Value.SetNonCellNorPlaceholderTransactionally(Context, NewValue);
}

inline void VRestValue::SetTrailed(FAllocationContext Context, FTrail& Trail, VValue NewValue)
{
	checkSlow(!NewValue.IsRoot());
	Value.SetTrailed(Context, Trail, NewValue);
}

template <typename BinaryFunction>
void FRefAwaiterHeader::ForEach(const TSparseSet<FRefAwaiter>& Set, BinaryFunction F) const
{
	for (FSetElementId I = Next; I.IsValidId(); I = Set.Get(I).Next)
	{
		F(I, Set[I]);
	}
}

FRefAwaiter::FRefAwaiter(FAccessContext Context, VTask& Task, const FOp& AwaitPC)
	: Task{Context, Task}
	, AwaitPC{&AwaitPC}
	, ArmingEpoch{Task.AwaitArmingEpoch.load(std::memory_order_relaxed)}
{
}

inline bool operator==(const FRefAwaiter& Left, const FRefAwaiter& Right)
{
	return Left.Task == Right.Task && Left.AwaitPC == Right.AwaitPC;
}

inline uint32 GetTypeHash(const FRefAwaiter& Arg)
{
	uint32 Result = 0;
	Result = HashCombineFast(Result, PointerHash(Arg.Task.Get()));
	Result = HashCombineFast(Result, PointerHash(Arg.AwaitPC));
	return Result;
}

inline bool VRefRareData::CanSignal(const FRefAwaiter& Awaiter)
{
	return ContainsAwaitTask(*Awaiter.Task, *Awaiter.AwaitPC)
		&& Awaiter.ArmingEpoch >= Awaiter.Task->CommittedAwaitArmingEpoch.load(std::memory_order_relaxed);
}

inline void VRefRareData::AppendAwaiters(FRefAwaiterSnapshots& OutAwaiters)
{
	// The collector removes entries under the cell lock.
	FCellUniqueLock Lock(Mutex);
	AwaiterHeader.ForEach(AwaiterBuffer, [this, &OutAwaiters](FSetElementId Id, const FRefAwaiter& Awaiter) {
		if (CanSignal(Awaiter))
		{
			OutAwaiters.Add(FRefAwaiterSnapshot{this, Id, Awaiter.Task.Get(), Awaiter.AwaitPC});
		}
	});
}

inline bool VRefRareData::IsStillAwaiting(const FRefAwaiterSnapshot& Awaiter)
{
	checkSlow(Awaiter.RareData == this);
	// Ids are stable, so an entry at the same id holding the same task and await is the copied awaiter. The task is not
	// read until the entry is confirmed.
	FCellUniqueLock Lock(Mutex);
	if (!AwaiterBuffer.IsValidId(Awaiter.Id))
	{
		return false;
	}
	const FRefAwaiter& Entry = AwaiterBuffer[Awaiter.Id];
	return Entry.Task.Get() == Awaiter.Task
		&& Entry.AwaitPC == Awaiter.AwaitPC
		&& CanSignal(Entry);
}

// F runs outside the cell lock, because a resumed task registers on this ref again. Each copied awaiter is checked
// again just before F, so one that stopped awaiting in the meantime, for example through an earlier F of the same
// walk, is skipped.
template <typename UnaryFunction>
bool VRefRareData::AnyAwaitTask(UnaryFunction F)
{
	FRefAwaiterSnapshots Awaiters;
	AppendAwaiters(Awaiters);
	for (const FRefAwaiterSnapshot& Awaiter : Awaiters)
	{
		if (IsStillAwaiting(Awaiter) && F(*Awaiter.Task))
		{
			return true;
		}
	}
	return false;
}

template <typename UnaryFunction>
void VRefRareData::ForEachAwaitTask(UnaryFunction F)
{
	AnyAwaitTask([&](VTask& Task) {
		F(Task);
		return false;
	});
}

inline void VRef::Set(FAllocationContext Context, VValue NewValue)
{
	Value.SetTransactionally(Context, NewValue);
	if (RareData)
	{
		if (const FAnsiString* FieldName = RareData->GetPredictsFieldName())
		{
			FPredictsMutation::WriteRef(Context, *this, RareData->GetPredictsOwner(), *FieldName);
		}
	}
}
} // namespace Verse
#endif // WITH_VERSE_VM
