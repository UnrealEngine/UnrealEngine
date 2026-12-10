// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ValuePageView.h"
#include "CoreTypes.h"
#include "Entity/EntityStreamConstants.h"
#include "Misc/AssertionMacros.h"

namespace UE::StateStream::Private
{

/** Whether an array emptied for reuse lets go of its allocation: when it is far larger than what it held, so a one-off spike
 *  (the frame that spawned the world) does not pin its peak for good */
FORCEINLINE bool ShouldTrimSlack(const int32 Capacity, const int32 RecentNum)
{
	return Capacity > MinTrimmedCapacity && Capacity > MaxTrimmedSlack * RecentNum;
}

/** Empty an array for reuse, keeping its allocation unless ShouldTrimSlack */
template<typename ElementType>
void ResetTrimmingSlack(TArray<ElementType>& Array)
{
	if (ShouldTrimSlack(Array.Max(), Array.Num()))
	{
		Array.Empty(Array.Num());
	}
	else
	{
		Array.Reset();
	}
}

/** Values taken as views until the next reset: a tick's write or close values, a frame's blend values. Reserved before the
 *  first view, so none moves. The values are destroyed at the reset ending their use, the allocation kept for the next; a type
 *  keeping its values (CKeepsValueMemory) keeps them constructed instead, their memory reused by the next use, and releases
 *  their references at the reset (CReleasesKeptValues). */
template<typename ValueType>
class TValueDataArray
{
public:
	TValueDataArray() = default;

	/** Moved with its views: the moved-from array holds none, so its next reset releases nothing */
	TValueDataArray(TValueDataArray&& Other)
		: ArrayValues(MoveTemp(Other.ArrayValues))
		, NumTaken(Other.NumTaken)
	{
		Other.NumTaken = 0;
	}

	/** See the move constructor: the values held before are destroyed */
	TValueDataArray& operator=(TValueDataArray&& Other)
	{
		ArrayValues = MoveTemp(Other.ArrayValues);
		NumTaken = Other.NumTaken;
		Other.NumTaken = 0;
		return *this;
	}

	/** Room for NumValues values from the first taken, the views taken until the next reset staying in place. Grown to exactly
	 *  that: the write values of a world are the largest array of a tick. */
	void ReserveArrayValues(const int32 NumValues)
	{
		checkSlow(NumTaken == 0);
		if (ArrayValues.Num() < NumValues)
		{
			ArrayValues.Reserve(NumValues);
			GrowConstructedValues(ArrayValues, NumValues);
		}
	}

	/** The next NumValues values, one after the other */
	FORCEINLINE ValueType* TakeValueRange(const int32 NumValues)
	{
		checkSlow(NumTaken + NumValues <= ArrayValues.Num());
		ValueType* const Values = ArrayValues.GetData() + NumTaken;
		NumTaken += NumValues;
		return Values;
	}

	/** A view of the next values for ViewMask's entities */
	FORCEINLINE TValuePageView<ValueType> TakeValueView(const uint64 ViewMask)
	{
		return TValuePageView<ValueType>{TakeValueRange(static_cast<int32>(FMath::CountBits64(ViewMask))), ViewMask};
	}

	/** The views let go of, the values destroyed. bTrimSlack: the memory held far beyond this use is let go of too. */
	void ResetArrayValues(const bool bTrimSlack)
	{
		const int32 NumUsed = NumTaken;
		NumTaken = 0;
		if (bTrimSlack && ShouldTrimSlack(ArrayValues.Max(), NumUsed))
		{
			ArrayValues.Empty(NumUsed);
		}
		else if constexpr (!CKeepsValueMemory<ValueType>)
		{
			ArrayValues.Reset();
		}
		else
		{
			ReleaseKeptValues(ArrayValues.GetData(), NumUsed);
		}
	}

	/** The views and the memory let go of */
	void EmptyArrayValues()
	{
		NumTaken = 0;
		ArrayValues.Empty();
	}

	/** The first value: views kept as offsets from it (see EPageIndexing::Direct) */
	FORCEINLINE ValueType* GetArrayData() const
	{
		return const_cast<ValueType*>(ArrayValues.GetData());
	}

	/** Values taken since the last reset */
	FORCEINLINE int32 NumTakenValues() const
	{
		return NumTaken;
	}

	/** Values the array holds room for without growing */
	FORCEINLINE int32 GetValueCapacity() const
	{
		return ArrayValues.Max();
	}

	uint64 GetAllocatedSize() const
	{
		return ArrayValues.GetAllocatedSize();
	}

private:
	/** The values, the first NumTaken taken */
	TArray<ValueType> ArrayValues;
	int32 NumTaken = 0;
};

} // namespace UE::StateStream::Private
