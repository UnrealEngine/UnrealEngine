// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ContainerAllocationPolicies.h"
#include "CoreTypes.h"

namespace UE
{
namespace Geometry
{

/**
 * A set of non-negative int32 indices, stored as a tree of bitmasks --
 * a bit per index at level 0, then on levels > 0 a bit per 64-bit word in the previous level w/ a bit set.
 * Top level is always a single 64-bit word. Apart from ToArray and growing the range, each op touches at most two words per level, so is O(log_64(max index)).
 * Memory grows with the largest index added, not with Num().
 */
class FHierarchicalBitSet
{
public:
	int32 Num() const
	{
		return NumIndices;
	}

	bool IsEmpty() const
	{
		return NumIndices == 0;
	}

	bool Contains(int32 InIndex) const
	{
		const int32 Word = InIndex >> 6;
		return InIndex >= 0 && !Levels.IsEmpty() && Word < Levels[0].Num() && (Levels[0][Word] & (uint64(1) << (InIndex & 63))) != 0;
	}

	/** @param InIndex Must be >= 0. @return True if the index was added, false if it was already in the set. */
	GEOMETRYCORE_API bool Add(int32 InIndex);

	/** @return True if the index was removed, false if it was not in the set. */
	GEOMETRYCORE_API bool Remove(int32 InIndex);

	/** @return The smallest index in the set, or INDEX_NONE if it is empty. */
	GEOMETRYCORE_API int32 FindFirst() const;

	/** @return The smallest index in the set that is >= InIndex, or INDEX_NONE if there is none. */
	GEOMETRYCORE_API int32 FindNext(int32 InIndex) const;

	/** Removes the smallest index in the set. @return That index, or INDEX_NONE if the set is empty. */
	GEOMETRYCORE_API int32 TakeFirst();

	/** @return Every index in the set, ascending. */
	GEOMETRYCORE_API TArray<int32> ToArray() const;

	/** Removes every index, keeping the memory allocated for the current range. */
	void Reset()
	{
		for (TArray<uint64>& Words : Levels)
		{
			Words.Reset();
		}
		NumIndices = 0;
		FirstIndexLowerBound = 0;
	}

	/** Removes every index and frees the memory. */
	void Empty()
	{
		Levels.Empty();
		NumIndices = 0;
		FirstIndexLowerBound = 0;
	}

	SIZE_T GetAllocatedSize() const
	{
		SIZE_T Size = 0;
		for (const TArray<uint64>& Words : Levels)
		{
			Size += Words.GetAllocatedSize();
		}
		return Size;
	}

private:
	/**
	 * Helper to clear the bit for InIndex, and also clear the parent levels as needed where words became empty.
	 * @param InIndex The index of a bit that *must* be known to be valid and set.
	 */
	void ClearBit(int32 InIndex);

	// Hierarchy of set bits, with Levels[0] holding a bit per index. The last level is always a single word. 64^6 covers every int32, so six levels is always enough.
	TArray<TArray<uint64>, TFixedAllocator<6>> Levels;
	int32 NumIndices = 0;

	// No index below this is in the set. Used to accelerate FindFirst / TakeFirst queries
	int32 FirstIndexLowerBound = 0;
};

} // end namespace UE::Geometry
} // end namespace UE
