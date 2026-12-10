// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "CoreTypes.h"
#include "Math/UnrealMathUtility.h"

namespace UE::VersePredicts
{

/** A set of record sequence numbers held as sorted, disjoint, non-adjacent inclusive ranges, so a long run of numbers costs one range. */
class FSeqRanges
{
public:
	/** Adds every number from First to Last; nothing when First is above Last. */
	void Add(uint32 First, uint32 Last)
	{
		if (First > Last)
		{
			return;
		}

		int32 Index = 0;
		while (Index < Ranges.Num() && static_cast<uint64>(Ranges[Index].Last) + 1 < First)
		{
			++Index;
		}
		int32 End = Index;
		while (End < Ranges.Num() && Ranges[End].First <= static_cast<uint64>(Last) + 1)
		{
			First = FMath::Min(First, Ranges[End].First);
			Last = FMath::Max(Last, Ranges[End].Last);
			++End;
		}
		Ranges.RemoveAt(Index, End - Index, EAllowShrinking::No);
		Ranges.Insert(FRange{First, Last}, Index);
	}

	/** Removes Seq; true when it was in the set. */
	bool Remove(uint32 Seq)
	{
		for (int32 Index = 0; Index < Ranges.Num(); ++Index)
		{
			FRange& Range = Ranges[Index];
			if (Seq < Range.First)
			{
				return false;
			}
			if (Seq > Range.Last)
			{
				continue;
			}

			if (Range.First == Range.Last)
			{
				Ranges.RemoveAt(Index, EAllowShrinking::No);
			}
			else if (Seq == Range.First)
			{
				++Range.First;
			}
			else if (Seq == Range.Last)
			{
				--Range.Last;
			}
			else
			{
				const FRange Upper{Seq + 1, Range.Last};
				Range.Last = Seq - 1;
				Ranges.Insert(Upper, Index + 1);
			}
			return true;
		}
		return false;
	}

	/** Removes every number up to and including Seq. */
	void RemoveUpTo(uint32 Seq)
	{
		int32 NumRemoved = 0;
		while (NumRemoved < Ranges.Num() && Ranges[NumRemoved].Last <= Seq)
		{
			++NumRemoved;
		}
		Ranges.RemoveAt(0, NumRemoved, EAllowShrinking::No);
		if (!Ranges.IsEmpty() && Ranges[0].First <= Seq)
		{
			Ranges[0].First = Seq + 1;
		}
	}

	bool Contains(uint32 Seq) const
	{
		for (const FRange& Range : Ranges)
		{
			if (Seq < Range.First)
			{
				return false;
			}
			if (Seq <= Range.Last)
			{
				return true;
			}
		}
		return false;
	}

	bool IsEmpty() const
	{
		return Ranges.IsEmpty();
	}

	/** How many numbers the set holds. */
	uint64 Num() const
	{
		uint64 Count = 0;
		for (const FRange& Range : Ranges)
		{
			Count += static_cast<uint64>(Range.Last) - Range.First + 1;
		}
		return Count;
	}

	int32 NumRanges() const
	{
		return Ranges.Num();
	}

private:
	struct FRange
	{
		uint32 First;
		uint32 Last;
	};
	TArray<FRange> Ranges;
};

} // namespace UE::VersePredicts
