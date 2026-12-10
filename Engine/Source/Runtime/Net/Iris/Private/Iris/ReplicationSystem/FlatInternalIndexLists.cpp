// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Iris/ReplicationSystem/FlatInternalIndexLists.h"
#include "HAL/UnrealMemory.h"
#include "Iris/ReplicationSystem/NetDependencyData.h"
#include "Math/UnrealMathUtility.h"
#include "Templates/UnrealTemplate.h"

namespace UE::Net::Private
{

template<typename ElementType>
void TFlatInternalIndexLists<ElementType>::Init(uint32 MaxInternalIndex)
{
	Owners.Init(MaxInternalIndex);
	const uint32 BlockCount = FMath::DivideAndRoundUp(Owners.GetNumWords(), BlockWordCount);
	OwnerCountBeforeWordInBlock.Reset();
	OwnerCountBeforeWordInBlock.SetNumZeroed(BlockCount * BlockWordCount);
	Blocks.Reset();
	Blocks.SetNum(BlockCount);
}

template<typename ElementType>
void TFlatInternalIndexLists<ElementType>::OnMaxInternalNetRefIndexIncreased(uint32 NewMaxInternalIndex)
{
	Owners.SetNumBits(NewMaxInternalIndex);
	const uint32 BlockCount = FMath::DivideAndRoundUp(Owners.GetNumWords(), BlockWordCount);
	OwnerCountBeforeWordInBlock.SetNumZeroed(BlockCount * BlockWordCount);
	Blocks.SetNum(BlockCount);
}

template<typename ElementType>
void TFlatInternalIndexLists<ElementType>::AdjustOwnerCountAfterWord(uint32 WordIndex, int32 Delta)
{
	const uint32 BlockEndWordIndex = (WordIndex / BlockWordCount + 1U) * BlockWordCount;
	for (uint32 WordIt = WordIndex + 1U; WordIt < BlockEndWordIndex; ++WordIt)
	{
		OwnerCountBeforeWordInBlock[WordIt] = static_cast<uint16>(static_cast<int32>(OwnerCountBeforeWordInBlock[WordIt]) + Delta);
	}
}

template<typename ElementType>
void TFlatInternalIndexLists<ElementType>::Add(FInternalNetRefIndex OwnerIndex, const ElementType& Element)
{
	const bool bIsNewOwner = !Owners.GetBit(OwnerIndex);
	FBlock& Block = Blocks[OwnerIndex / BlockIndexCount];
	TArray<ElementType>& Elements = Block.Elements;
	const uint32 RankInBlock = GetRankInBlock(OwnerIndex);
	if (bIsNewOwner)
	{
		Owners.SetBit(OwnerIndex);
		Block.Entries.Insert(FListEntry{ .Offset = static_cast<uint32>(Elements.Num()), .Count = 0U }, static_cast<int32>(RankInBlock));
		AdjustOwnerCountAfterWord(OwnerIndex / FNetBitArrayBase::WordBitCount, 1);
	}

	FListEntry& Entry = Block.Entries[RankInBlock];

	// Only a list at the end can grow in place.
	if (Entry.Offset + Entry.Count != static_cast<uint32>(Elements.Num()))
	{
		const uint32 NewOffset = static_cast<uint32>(Elements.Num());
		Elements.AddUninitialized(Entry.Count);
		FMemory::Memcpy(Elements.GetData() + NewOffset, Elements.GetData() + Entry.Offset, Entry.Count * sizeof(ElementType));

		// Both the slots left behind and the moved list count as disordered.
		Block.DisorderedElementCount += 2U * Entry.Count;
		Entry.Offset = NewOffset;
	}

	Elements.Add(Element);
	++Entry.Count;

	// Appending to the last owner keeps owner order, so adding owners in internal index order never compacts.
	if (&Entry != &Block.Entries.Last())
	{
		++Block.DisorderedElementCount;
	}

	CompactIfNeeded(Block, Entry);
}

template<typename ElementType>
void TFlatInternalIndexLists<ElementType>::Remove(FInternalNetRefIndex OwnerIndex, FInternalNetRefIndex Index)
{
	if (!Owners.GetBit(OwnerIndex))
	{
		return;
	}

	const uint32 RankInBlock = GetRankInBlock(OwnerIndex);
	FBlock& Block = Blocks[OwnerIndex / BlockIndexCount];
	FListEntry& Entry = Block.Entries[RankInBlock];

	ElementType* List = Block.Elements.GetData() + Entry.Offset;
	for (uint32 It = Entry.Count; It-- > 0U; )
	{
		if (GetElementIndex(List[It]) == Index)
		{
			FMemory::Memmove(List + It, List + It + 1U, (Entry.Count - It - 1U) * sizeof(ElementType));
			--Entry.Count;
			++Block.DisorderedElementCount;
			break;
		}
	}

	if (Entry.Count == 0U)
	{
		RemoveEntry(OwnerIndex, RankInBlock);
	}
}

template<typename ElementType>
void TFlatInternalIndexLists<ElementType>::RemoveOwnedList(FInternalNetRefIndex OwnerIndex)
{
	if (!Owners.GetBit(OwnerIndex))
	{
		return;
	}

	const uint32 RankInBlock = GetRankInBlock(OwnerIndex);
	FBlock& Block = Blocks[OwnerIndex / BlockIndexCount];
	Block.DisorderedElementCount += Block.Entries[RankInBlock].Count;
	RemoveEntry(OwnerIndex, RankInBlock);
}

template<typename ElementType>
void TFlatInternalIndexLists<ElementType>::RemoveEntry(FInternalNetRefIndex OwnerIndex, uint32 RankInBlock)
{
	Owners.ClearBit(OwnerIndex);
	Blocks[OwnerIndex / BlockIndexCount].Entries.RemoveAt(static_cast<int32>(RankInBlock), EAllowShrinking::No);
	AdjustOwnerCountAfterWord(OwnerIndex / FNetBitArrayBase::WordBitCount, -1);
}

template<typename ElementType>
void TFlatInternalIndexLists<ElementType>::CompactIfNeeded(FBlock& Block, FListEntry& EntryToKeepLast)
{
	// Compacting when more than half is disordered keeps the average cost per update constant.
	if (2U * Block.DisorderedElementCount <= static_cast<uint32>(Block.Elements.Num()))
	{
		return;
	}

	uint32 ElementCount = 0U;
	for (const FListEntry& Entry : Block.Entries)
	{
		ElementCount += Entry.Count;
	}

	// Moved lists grow the storage by up to half before the next compaction.
	TArray<ElementType> CompactedElements;
	CompactedElements.Reserve(static_cast<int32>(ElementCount + ElementCount / 2U));
	auto AppendList = [&Block, &CompactedElements](FListEntry& Entry)
	{
		const uint32 NewOffset = static_cast<uint32>(CompactedElements.Num());
		CompactedElements.Append(Block.Elements.GetData() + Entry.Offset, static_cast<int32>(Entry.Count));
		Entry.Offset = NewOffset;
	};

	for (FListEntry& Entry : Block.Entries)
	{
		if (&Entry != &EntryToKeepLast)
		{
			AppendList(Entry);
		}
	}

	// The list that grew stays last so it keeps growing in place.
	AppendList(EntryToKeepLast);

	Block.Elements = MoveTemp(CompactedElements);
	Block.DisorderedElementCount = 0U;
}

template class TFlatInternalIndexLists<FInternalNetRefIndex>;
template class TFlatInternalIndexLists<FDependentObjectInfo>;

}
