// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/Platform.h"
#include "Concepts/ConvertibleTo.h"
#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "HAL/PlatformMath.h"
#include "Net/Core/NetBitArray.h"
#include <type_traits>

namespace UE::Net
{
	typedef uint32 FInternalNetRefIndex;
}

namespace UE::Net::Private
{

/**
 * A list of elements per owner internal index, such as the subobjects of a root object. Elements are internal indices or structs with a NetRefIndex member.
 * Lists keep the order their elements were added in and are stored per block of owners, so an update only touches the block of its owner.
 * Compaction stores the lists of a block in owner order, so visiting owners in internal index order reads memory sequentially.
 */
template<typename ElementType>
class TFlatInternalIndexLists
{
	static_assert(std::is_trivially_copyable_v<ElementType>, "Lists are moved with Memcpy and Memmove.");
	static_assert(std::is_same_v<ElementType, FInternalNetRefIndex> || requires(const ElementType& Element) { { Element.NetRefIndex } -> UE::CConvertibleTo<FInternalNetRefIndex>; }, "ElementType must be FInternalNetRefIndex or a struct with a FInternalNetRefIndex NetRefIndex member.");

public:
	/** Removes all lists and sizes the storage for owners below MaxInternalIndex. */
	void Init(uint32 MaxInternalIndex);
	void OnMaxInternalNetRefIndexIncreased(uint32 NewMaxInternalIndex);

	/** Appends Element to the list of OwnerIndex. May reallocate the storage of other lists. */
	void Add(FInternalNetRefIndex OwnerIndex, const ElementType& Element);

	/** Removes the element identified by Index from the list of OwnerIndex and keeps the order of the rest. Never reallocates, so the lists of other owners stay valid. */
	void Remove(FInternalNetRefIndex OwnerIndex, FInternalNetRefIndex Index);

	/** Removes all elements of OwnerIndex. Never reallocates. */
	void RemoveOwnedList(FInternalNetRefIndex OwnerIndex);

	/** Returns true if OwnerIndex has at least one element. */
	bool HasOwnedList(FInternalNetRefIndex OwnerIndex) const
	{
		return Owners.GetBit(OwnerIndex);
	}

	/** Returns the elements of OwnerIndex in the order they were added, or an empty view if it has none. Invalidated by an Add to any owner. */
	TConstArrayView<ElementType> GetOwnedList(FInternalNetRefIndex OwnerIndex) const;

	/**
	 * Calls Function(OwnerIndex, List) for the owners set in Objects in internal index order.
	 * Important: Function must not modify anything stored in this container.
	 */
	template<typename FunctionType>
	void ForAllOwnedLists(FNetBitArrayView Objects, FunctionType&& Function) const;

private:
	using StorageWordType = FNetBitArrayBase::StorageWordType;

	struct FListEntry
	{
		uint32 Offset = 0U;
		uint32 Count = 0U;
	};

	struct FBlock
	{
		/** Entries of the owners in the block in internal index order. */
		TArray<FListEntry> Entries;
		TArray<ElementType> Elements;
		/** Unused slots and elements stored out of owner order since the last compaction of the block. */
		uint32 DisorderedElementCount = 0U;
	};

	static constexpr uint32 BlockWordCount = 32U;
	static constexpr uint32 BlockIndexCount = BlockWordCount * FNetBitArrayBase::WordBitCount;

	static FInternalNetRefIndex GetElementIndex(const ElementType& Element)
	{
		if constexpr (std::is_same_v<ElementType, FInternalNetRefIndex>)
		{
			return Element;
		}
		else
		{
			return Element.NetRefIndex;
		}
	}

	/** Index of the entry of OwnerIndex in its block. Reads without range checks, so callers validate OwnerIndex first. */
	uint32 GetRankInBlock(FInternalNetRefIndex OwnerIndex) const;
	void AdjustOwnerCountAfterWord(uint32 WordIndex, int32 Delta);
	void RemoveEntry(FInternalNetRefIndex OwnerIndex, uint32 RankInBlock);
	void CompactIfNeeded(FBlock& Block, FListEntry& EntryToKeepLast);

	/** Objects with a list. */
	FNetBitArray Owners;
	/** Number of owners in the preceding words of the same block. Sized to whole blocks. */
	TArray<uint16> OwnerCountBeforeWordInBlock;
	TArray<FBlock> Blocks;
};

using FFlatInternalIndexLists = TFlatInternalIndexLists<FInternalNetRefIndex>;

template<typename ElementType>
uint32 TFlatInternalIndexLists<ElementType>::GetRankInBlock(FInternalNetRefIndex OwnerIndex) const
{
	const uint32 WordIndex = OwnerIndex / FNetBitArrayBase::WordBitCount;
	const StorageWordType PrecedingBitsMask = (StorageWordType(1) << (OwnerIndex % FNetBitArrayBase::WordBitCount)) - 1U;
	return OwnerCountBeforeWordInBlock.GetData()[WordIndex] + static_cast<uint32>(FPlatformMath::CountBits(Owners.GetData()[WordIndex] & PrecedingBitsMask));
}

template<typename ElementType>
TConstArrayView<ElementType> TFlatInternalIndexLists<ElementType>::GetOwnedList(FInternalNetRefIndex OwnerIndex) const
{
	if (!Owners.GetBit(OwnerIndex))
	{
		return TConstArrayView<ElementType>();
	}

	// An owner always has an entry in its block, so the entry is read without range checks.
	const FBlock& Block = Blocks.GetData()[OwnerIndex / BlockIndexCount];
	const FListEntry& Entry = Block.Entries.GetData()[GetRankInBlock(OwnerIndex)];
	return MakeArrayView(Block.Elements.GetData() + Entry.Offset, static_cast<int32>(Entry.Count));
}

template<typename ElementType>
template<typename FunctionType>
void TFlatInternalIndexLists<ElementType>::ForAllOwnedLists(FNetBitArrayView Objects, FunctionType&& Function) const
{
	const uint32 NumWords = Objects.GetNumWords();
	const StorageWordType* ObjectsData = Objects.GetDataChecked(NumWords);
	const StorageWordType* OwnersData = Owners.GetDataChecked(NumWords);
	for (uint32 WordIt = 0U; WordIt < NumWords; ++WordIt)
	{
		const StorageWordType OwnersWord = OwnersData[WordIt];
		StorageWordType OwnersToVisit = ObjectsData[WordIt] & OwnersWord;
		if (OwnersToVisit == 0U)
		{
			continue;
		}

		const FBlock& Block = Blocks.GetData()[WordIt / BlockWordCount];
		const uint32 OwnerCountBeforeWord = OwnerCountBeforeWordInBlock.GetData()[WordIt];
		for (; OwnersToVisit != 0U; OwnersToVisit &= OwnersToVisit - 1U)
		{
			const uint32 BitIndex = FPlatformMath::CountTrailingZeros(OwnersToVisit);
			const uint32 RankInBlock = OwnerCountBeforeWord + static_cast<uint32>(FPlatformMath::CountBits(OwnersWord & ((StorageWordType(1) << BitIndex) - 1U)));
			const FListEntry& Entry = Block.Entries.GetData()[RankInBlock];
			Function(WordIt * FNetBitArrayBase::WordBitCount + BitIndex, MakeArrayView(Block.Elements.GetData() + Entry.Offset, static_cast<int32>(Entry.Count)));
		}
	}
}

}
