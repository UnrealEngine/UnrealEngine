// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Util/HierarchicalBitSet.h"

#include "Math/UnrealMathUtility.h"
#include "Misc/AssertionMacros.h"

namespace UE
{
namespace Geometry
{

bool FHierarchicalBitSet::Add(int32 InIndex)
{
	// A negative index would write before the start of the bit array
	check(InIndex >= 0);
	if (Contains(InIndex))
	{
		return false;
	}
	++NumIndices;
	FirstIndexLowerBound = FMath::Min(FirstIndexLowerBound, InIndex);

	if (Levels.IsEmpty())
	{
		Levels.AddDefaulted();
	}

	// Set the index's bit, and each level's bit above it until one was already set
	int32 Index = InIndex;
	for (int32 Level = 0; Level < Levels.Num(); ++Level)
	{
		TArray<uint64>& Words = Levels[Level];
		const int32 Word = Index >> 6;
		if (Word >= Words.Num())
		{
			Words.SetNumZeroed(Word + 1);
		}
		const bool bWordWasEmpty = Words[Word] == 0;
		Words[Word] |= uint64(1) << (Index & 63);
		if (!bWordWasEmpty)
		{
			break;
		}
		Index = Word;
	}

	// Add levels until the top is a single word
	while (Levels.Last().Num() > 1)
	{
		const int32 BelowLevel = Levels.Num() - 1;
		TArray<uint64> Above;
		Above.SetNumZeroed((Levels[BelowLevel].Num() + 63) >> 6);
		for (int32 Word = 0; Word < Levels[BelowLevel].Num(); ++Word)
		{
			if (Levels[BelowLevel][Word] != 0)
			{
				Above[Word >> 6] |= uint64(1) << (Word & 63);
			}
		}
		Levels.Add(MoveTemp(Above));
	}
	return true;
}

bool FHierarchicalBitSet::Remove(int32 InIndex)
{
	if (!Contains(InIndex))
	{
		return false;
	}
	ClearBit(InIndex);
	return true;
}

int32 FHierarchicalBitSet::FindFirst() const
{
	return NumIndices == 0 ? INDEX_NONE : FindNext(FirstIndexLowerBound);
}

int32 FHierarchicalBitSet::FindNext(int32 InIndex) const
{
	int32 Index = FMath::Max(InIndex, 0);

	// Climb until a word has a set bit at or after the position, searching from the next word on the level above otherwise
	int32 Level = 0;
	for (; Level < Levels.Num(); ++Level)
	{
		const TArray<uint64>& Words = Levels[Level];
		const int32 Word = Index >> 6;
		if (Word >= Words.Num())
		{
			return INDEX_NONE;
		}
		const uint64 Bits = Words[Word] & (~uint64(0) << (Index & 63));
		if (Bits != 0)
		{
			Index = (Word << 6) + static_cast<int32>(FMath::CountTrailingZeros64(Bits));
			break;
		}
		Index = Word + 1;
	}
	if (Level == Levels.Num())
	{
		return INDEX_NONE;
	}

	// Descend from there, taking the lowest set bit on each level
	for (--Level; Level >= 0; --Level)
	{
		Index = (Index << 6) + static_cast<int32>(FMath::CountTrailingZeros64(Levels[Level][Index]));
	}
	return Index;
}

int32 FHierarchicalBitSet::TakeFirst()
{
	const int32 Index = FindFirst();
	if (Index != INDEX_NONE)
	{
		ClearBit(Index);
		FirstIndexLowerBound = Index;
	}
	return Index;
}

TArray<int32> FHierarchicalBitSet::ToArray() const
{
	TArray<int32> Result;
	Result.Reserve(NumIndices);

	// Find each word with a set bit, then take all of its bits at once
	for (int32 Index = FindFirst(); Index != INDEX_NONE;)
	{
		const int32 Word = Index >> 6;
		for (uint64 Bits = Levels[0][Word]; Bits != 0; Bits &= Bits - 1)
		{
			Result.Add((Word << 6) + static_cast<int32>(FMath::CountTrailingZeros64(Bits)));
		}
		Index = Word + 1 < Levels[0].Num() ? FindNext((Word + 1) << 6) : INDEX_NONE;
	}
	return Result;
}

void FHierarchicalBitSet::ClearBit(int32 InIndex)
{
	checkSlow(Contains(InIndex));
	--NumIndices;
	int32 Index = InIndex;
	for (int32 Level = 0; Level < Levels.Num(); ++Level)
	{
		uint64& Word = Levels[Level][Index >> 6];
		Word &= ~(uint64(1) << (Index & 63));
		if (Word != 0)
		{
			break;
		}
		Index >>= 6;
	}
}

} // end namespace UE::Geometry
} // end namespace UE
