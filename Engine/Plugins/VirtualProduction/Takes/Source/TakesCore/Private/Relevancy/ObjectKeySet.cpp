// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Relevancy/ObjectKeySet.h"

#include "Math/UnrealMathUtility.h"
#include "Trace/TakesCoreTracing.h"

namespace UE::TakesCore
{

namespace Private
{

/** Removals from a key set that always justify reclaiming its memory, however few entries remain. */
static constexpr int32 MinRemovalsBeforeReclaim = 1024;

} // namespace Private

void FObjectKeySet::Add(FObjectKey InKey)
{
	Keys.Add(InKey);
}

bool FObjectKeySet::Contains(FObjectKey InKey) const
{
	return Keys.Contains(InKey);
}

bool FObjectKeySet::Remove(FObjectKey InKey)
{
	const int32 NumRemoved = Keys.Remove(InKey);
	NumRemovedSinceReclaim += NumRemoved;
	return NumRemoved > 0;
}

void FObjectKeySet::Sweep(int32 InBudget)
{
	const int32 MaxIndex = Keys.GetMaxIndex();
	if (MaxIndex == 0)
	{
		SweepCursor = 0;
		return;
	}

	for (int32 NumChecked = 0; NumChecked < InBudget; ++NumChecked)
	{
		if (SweepCursor >= MaxIndex)
		{
			SweepCursor = 0;
		}

		const FSetElementId ElementId = FSetElementId::FromInteger(SweepCursor);
		++SweepCursor;

		if (Keys.IsValidId(ElementId) && Keys[ElementId].ResolveObjectPtr() == nullptr)
		{
			Keys.Remove(ElementId);
			++NumRemovedSinceReclaim;
		}
	}
}

bool FObjectKeySet::NeedsReclaim() const
{
	return NumRemovedSinceReclaim > FMath::Max(Private::MinRemovalsBeforeReclaim, Keys.Num());
}

void FObjectKeySet::Reclaim()
{
	UE_SCOPED_TAKESCORE_TRACE(FObjectKeySet::Reclaim);

	if (Keys.IsEmpty())
	{
		Keys.Empty();
	}
	else
	{
		// Shrink alone frees only trailing slack, so the holes left by removals are closed first.
		Keys.Compact();
		Keys.Shrink();
	}

	SweepCursor = 0;
	NumRemovedSinceReclaim = 0;
}

} // namespace UE::TakesCore
