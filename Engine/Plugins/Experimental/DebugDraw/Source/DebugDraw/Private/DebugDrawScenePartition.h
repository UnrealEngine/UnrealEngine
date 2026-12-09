// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/ContainerAllocationPolicies.h"
#include "HAL/Platform.h"
#include "HAL/UnrealMemory.h"
#include "Misc/AssertionMacros.h"

#include <type_traits>

namespace UE::DebugDraw::Private
{
	/** Contiguous run of one key's elements inside an array produced by PartitionByKey. */
	template <typename KeyType>
	struct TKeyRange
	{
		KeyType Key;
		int32 Offset;
		int32 Count;
	};

	/**
	 * Returns true when every entry of Keys equals Keys[0].
	 * Empty input counts as uniform.
	 * The publish path uses this to keep the copy-free pool handoff on frames where a single scene submitted.
	 */
	template <typename KeyType>
	bool AreKeysUniform(const TConstArrayView<KeyType> Keys)
	{
		for (int32 Index = 1; Index < Keys.Num(); ++Index)
		{
			if (Keys[Index] != Keys[0])
			{
				return false;
			}
		}
		return true;
	}

	/**
	 * Stable partition of Elements by the parallel Keys array: elements sharing a key become one contiguous run and keep
	 * their relative order inside it.
	 * Runs are laid out in order of each key's first occurrence, except that NullKey, when present, always leads - the
	 * render side draws the null run into every view family and one keyed run on top, so the scene-agnostic shapes end
	 * up behind the scene's own shapes regardless of interleaving at submission.
	 *
	 * OutElements is resized to Elements.Num() and receives the reordered copy; OutRanges receives one entry per distinct key.
	 * A single distinct key degenerates to a straight copy (the common case of one world submitting).
	 * Complexity is O(N * K) for K distinct keys, with a last-key cache that makes consecutive same-key submissions O(1).
	 */
	template <typename ElementType, typename KeyType, typename RangeAllocator>
	void PartitionByKey(
		const TConstArrayView<ElementType> Elements,
		const TConstArrayView<KeyType> Keys,
		const KeyType NullKey,
		TArray<ElementType>& OutElements,
		TArray<TKeyRange<KeyType>, RangeAllocator>& OutRanges)
	{
		static_assert(std::is_trivially_copyable_v<ElementType>, "PartitionByKey copies elements with memcpy.");
		check(Elements.Num() == Keys.Num());

		const int32 Count = Elements.Num();
		OutRanges.Reset();
		OutElements.SetNumUninitialized(Count);
		if (Count == 0)
		{
			return;
		}

		// Pass 1: distinct keys with their element counts.
		// Consecutive submissions overwhelmingly share a key, so the last hit is checked before the linear scan.
		int32 LastRangeIndex = INDEX_NONE;
		for (int32 Index = 0; Index < Count; ++Index)
		{
			const KeyType Key = Keys[Index];
			if (LastRangeIndex == INDEX_NONE || OutRanges[LastRangeIndex].Key != Key)
			{
				LastRangeIndex = INDEX_NONE;
				for (int32 RangeIndex = 0; RangeIndex < OutRanges.Num(); ++RangeIndex)
				{
					if (OutRanges[RangeIndex].Key == Key)
					{
						LastRangeIndex = RangeIndex;
						break;
					}
				}
				if (LastRangeIndex == INDEX_NONE)
				{
					if (Key == NullKey)
					{
						OutRanges.Insert(TKeyRange<KeyType>{ Key, 0, 0 }, 0);
						LastRangeIndex = 0;
					}
					else
					{
						LastRangeIndex = OutRanges.Add(TKeyRange<KeyType>{ Key, 0, 0 });
					}
				}
			}
			++OutRanges[LastRangeIndex].Count;
		}

		if (OutRanges.Num() == 1)
		{
			// StreamingMemcpy: write-once destination, non-temporal store, no cache-line pollution of the GT working set.
			FMemory::StreamingMemcpy(OutElements.GetData(), Elements.GetData(), Count * sizeof(ElementType));
			return;
		}

		// Pass 2: prefix offsets, then scatter.
		// Cursors start at each run's offset and advance as its elements land.
		TArray<int32, TInlineAllocator<8>> Cursors;
		Cursors.SetNumUninitialized(OutRanges.Num());
		int32 Offset = 0;
		for (int32 RangeIndex = 0; RangeIndex < OutRanges.Num(); ++RangeIndex)
		{
			OutRanges[RangeIndex].Offset = Offset;
			Cursors[RangeIndex] = Offset;
			Offset += OutRanges[RangeIndex].Count;
		}

		LastRangeIndex = INDEX_NONE;
		for (int32 Index = 0; Index < Count; ++Index)
		{
			const KeyType Key = Keys[Index];
			if (LastRangeIndex == INDEX_NONE || OutRanges[LastRangeIndex].Key != Key)
			{
				for (int32 RangeIndex = 0; RangeIndex < OutRanges.Num(); ++RangeIndex)
				{
					if (OutRanges[RangeIndex].Key == Key)
					{
						LastRangeIndex = RangeIndex;
						break;
					}
				}
			}
			check(LastRangeIndex != INDEX_NONE);
			OutElements[Cursors[LastRangeIndex]++] = Elements[Index];
		}
	}
}
