// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#if WITH_VERSE_VM || defined(__INTELLISENSE__)

#include "VerseVM/VVMTransaction.h"
#include "VerseVM/VVMWriteBarrier.h"

namespace Verse
{

template <typename T>
inline void TWriteBarrier<T>::ResetTransactionally()
	requires bCanSetTransactionally
{
	AutoRTFM::RecordOpenWrite(this, AutoRTFMWriteFlagsFor<TWriteBarrier<T>>);

	Reset();
}

template <typename T>
inline void TWriteBarrier<T>::SetTransactionally(FAccessContext Context, TValue NewValue)
	requires bCanSetTransactionally
{
	AutoRTFM::RecordOpenWrite(this, AutoRTFMWriteFlagsFor<TWriteBarrier<T>>);

	Set(Context, NewValue);
}

template <typename T>
inline void TWriteBarrier<T>::SetNonCellNorPlaceholderTransactionally(VValue NewValue)
	requires bIsVValue
{
	AutoRTFM::RecordOpenWrite(this, AutoRTFMWriteFlagsFor<TWriteBarrier<T>>);

	SetNonCellNorPlaceholder(NewValue);
}

template <typename T>
inline void TWriteBarrier<T>::SetTrailed(FAllocationContext Context, TValue NewValue)
{
	if (FTrail* Trail = Context.CurrentTrail())
	{
		Trail->LogBeforeWrite(Context, *this);
	}
	Set(Context, NewValue);
}

template <typename T>
inline void TWriteBarrier<T>::SetNonCellNorPlaceholderTrailed(FAllocationContext Context, VValue NewValue)
	requires bIsVValue
{
	if (FTrail* Trail = Context.CurrentTrail())
	{
		Trail->LogBeforeWrite(Context, *this);
	}
	SetNonCellNorPlaceholder(NewValue);
}

} // namespace Verse

#endif
