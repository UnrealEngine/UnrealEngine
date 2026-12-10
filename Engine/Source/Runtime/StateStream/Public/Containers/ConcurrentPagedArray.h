// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreTypes.h"
#include "Containers/StaticArray.h"
#include "Misc/AssertionMacros.h"
#include "Pow2ChunkedArray.h"
#include <atomic>

namespace UE::StateStream::Private
{

/** Sparse array stored in fixed-size pages, allocated on the first write to them. Pages never move and are only
 *  freed by TrimEmptyPages or destruction, so a reference from operator[] stays valid until then.
 *  Threading: operator[], SetDataValue and RemoveAt are lock-free and may run concurrently on different indices;
 *  a read of an index must not overlap a write of that same index. EnsureCapacity allows one grower at a time,
 *  concurrently with those calls on indices it already covers. Copy, TrimEmptyPages and destruction need
 *  exclusive access. */
template<typename DataType>
struct TConcurrentPagedArray
{
	static constexpr int32 PageSize = 1024;

	TConcurrentPagedArray() = default;

	/** InDefaultValue is fixed for the array's lifetime: the per-page value counts are taken against it */
	explicit TConcurrentPagedArray(const DataType& InDefaultValue)
		: DefaultValue(InDefaultValue)
	{
	}

	~TConcurrentPagedArray();
	TConcurrentPagedArray(const TConcurrentPagedArray& Other);
	TConcurrentPagedArray& operator=(const TConcurrentPagedArray& Other);

	/** Value at DataIndex, or DefaultValue when nothing was written there or DataIndex is out of range */
	const DataType& operator[](int32 DataIndex) const;

	/** Reset the value at DataIndex to DefaultValue */
	void RemoveAt(int32 DataIndex);

	/** Write the value at DataIndex, which EnsureCapacity must already cover */
	void SetDataValue(int32 DataIndex, const DataType& DataValue);

	/** Grow the page table to cover DataIndex */
	void EnsureCapacity(int32 DataIndex);

	/** One past the highest index ever written, 0 when nothing was */
	int32 GetMaxSize() const
	{
		return MaxIndex.load(std::memory_order_relaxed) + 1;
	}

	/** Free the pages holding no value other than DefaultValue. Needs exclusive access. */
	void TrimEmptyPages();

	/** Number of pages currently allocated */
	int32 GetNumAllocatedPages() const;

	/** Value reported for indices that hold nothing */
	const DataType& GetDefaultValue() const
	{
		return DefaultValue;
	}

private:
	struct FPagedBlock
	{
		explicit FPagedBlock(const DataType& InDefaultValue);
		FPagedBlock(const FPagedBlock& Other);

		TStaticArray<DataType, PageSize> DataBlock;

		/** Slots holding a value other than DefaultValue */
		std::atomic<int32> NumValues{0};
	};

	/** Copyable so the page table can grow with GrowToNumConstructed */
	struct FPageSlot
	{
		FPageSlot() = default;
		FPageSlot(const FPageSlot& Other)
			: Page(Other.Page.load(std::memory_order_relaxed))
		{
		}

		std::atomic<FPagedBlock*> Page{nullptr};
	};

	void CopyPagesFrom(const TConcurrentPagedArray& Other);
	void FreePages();

	/** Pointer-stable, so growing the table never moves a slot a concurrent reader or writer is using */
	FPow2ChunkedArray<FPageSlot> PageSlots;

	/** Highest index ever written, INDEX_NONE when none was */
	std::atomic<int32> MaxIndex{INDEX_NONE};

	DataType DefaultValue{};
};

template<typename DataType>
inline TConcurrentPagedArray<DataType>::FPagedBlock::FPagedBlock(const DataType& InDefaultValue)
{
	for (DataType& Value : DataBlock)
	{
		Value = InDefaultValue;
	}
}

template<typename DataType>
inline TConcurrentPagedArray<DataType>::FPagedBlock::FPagedBlock(const FPagedBlock& Other)
	: DataBlock(Other.DataBlock)
	, NumValues(Other.NumValues.load(std::memory_order_relaxed))
{
}

template<typename DataType>
inline TConcurrentPagedArray<DataType>::~TConcurrentPagedArray()
{
	FreePages();
}

template<typename DataType>
inline TConcurrentPagedArray<DataType>::TConcurrentPagedArray(const TConcurrentPagedArray<DataType>& Other)
	: DefaultValue(Other.DefaultValue)
{
	CopyPagesFrom(Other);
}

template<typename DataType>
inline TConcurrentPagedArray<DataType>& TConcurrentPagedArray<DataType>::operator=(const TConcurrentPagedArray<DataType>& Other)
{
	if (this != &Other)
	{
		FreePages();
		DefaultValue = Other.DefaultValue;
		CopyPagesFrom(Other);
	}
	return *this;
}

template<typename DataType>
inline void TConcurrentPagedArray<DataType>::CopyPagesFrom(const TConcurrentPagedArray<DataType>& Other)
{
	const uint32 NumPages = Other.PageSlots.Num();
	PageSlots.GrowToNumConstructed(NumPages, FPageSlot());
	for (uint32 PageIndex = 0; PageIndex < NumPages; ++PageIndex)
	{
		if (const FPagedBlock* OtherPage = Other.PageSlots[PageIndex].Page.load(std::memory_order_acquire))
		{
			PageSlots[PageIndex].Page.store(new FPagedBlock(*OtherPage), std::memory_order_relaxed);
		}
	}
	MaxIndex.store(Other.MaxIndex.load(std::memory_order_relaxed), std::memory_order_relaxed);
}

template<typename DataType>
inline void TConcurrentPagedArray<DataType>::FreePages()
{
	for (uint32 PageIndex = 0; PageIndex < PageSlots.Num(); ++PageIndex)
	{
		delete PageSlots[PageIndex].Page.exchange(nullptr, std::memory_order_relaxed);
	}
	MaxIndex.store(INDEX_NONE, std::memory_order_relaxed);
}

template<typename DataType>
inline const DataType& TConcurrentPagedArray<DataType>::operator[](int32 DataIndex) const
{
	if (DataIndex >= 0)
	{
		if (const FPageSlot* Slot = PageSlots.GetPtr(static_cast<uint32>(DataIndex / PageSize)))
		{
			if (const FPagedBlock* Page = Slot->Page.load(std::memory_order_acquire))
			{
				return Page->DataBlock[DataIndex % PageSize];
			}
		}
	}
	return DefaultValue;
}

template<typename DataType>
void TConcurrentPagedArray<DataType>::SetDataValue(int32 DataIndex, const DataType& DataValue)
{
	check(DataIndex >= 0);
	FPageSlot* Slot = PageSlots.GetPtr(static_cast<uint32>(DataIndex / PageSize));
	checkf(Slot, TEXT("Index %d is not covered by EnsureCapacity"), DataIndex);

	FPagedBlock* Page = Slot->Page.load(std::memory_order_acquire);
	if (!Page)
	{
		FPagedBlock* NewPage = new FPagedBlock(DefaultValue);
		if (Slot->Page.compare_exchange_strong(Page, NewPage, std::memory_order_acq_rel, std::memory_order_acquire))
		{
			Page = NewPage;
		}
		else
		{
			// Another writer published the page first; Page now holds it.
			delete NewPage;
		}
	}

	DataType& Value = Page->DataBlock[DataIndex % PageSize];
	const bool bWasSet = Value != DefaultValue;
	const bool bIsSet = DataValue != DefaultValue;
	Value = DataValue;
	if (bIsSet != bWasSet)
	{
		Page->NumValues.fetch_add(bIsSet ? 1 : -1, std::memory_order_relaxed);
	}

	int32 OldMaxIndex = MaxIndex.load(std::memory_order_relaxed);
	while (OldMaxIndex < DataIndex && !MaxIndex.compare_exchange_weak(OldMaxIndex, DataIndex, std::memory_order_relaxed))
	{
	}
}

template<typename DataType>
void TConcurrentPagedArray<DataType>::EnsureCapacity(int32 DataIndex)
{
	check(DataIndex >= 0);
	PageSlots.GrowToNumConstructed(static_cast<uint32>(DataIndex / PageSize) + 1, FPageSlot());
}

template<typename DataType>
inline void TConcurrentPagedArray<DataType>::RemoveAt(int32 DataIndex)
{
	check(DataIndex >= 0);
	if (const FPageSlot* Slot = PageSlots.GetPtr(static_cast<uint32>(DataIndex / PageSize)))
	{
		if (FPagedBlock* Page = Slot->Page.load(std::memory_order_acquire))
		{
			DataType& Value = Page->DataBlock[DataIndex % PageSize];
			if (Value != DefaultValue)
			{
				Value = DefaultValue;
				Page->NumValues.fetch_sub(1, std::memory_order_relaxed);
			}
		}
	}
}

template<typename DataType>
void TConcurrentPagedArray<DataType>::TrimEmptyPages()
{
	for (uint32 PageIndex = 0; PageIndex < PageSlots.Num(); ++PageIndex)
	{
		FPagedBlock* Page = PageSlots[PageIndex].Page.load(std::memory_order_relaxed);
		if (Page && Page->NumValues.load(std::memory_order_relaxed) == 0)
		{
			PageSlots[PageIndex].Page.store(nullptr, std::memory_order_relaxed);
			delete Page;
		}
	}
}

template<typename DataType>
int32 TConcurrentPagedArray<DataType>::GetNumAllocatedPages() const
{
	int32 NumAllocatedPages = 0;
	for (uint32 PageIndex = 0; PageIndex < PageSlots.Num(); ++PageIndex)
	{
		if (PageSlots[PageIndex].Page.load(std::memory_order_relaxed))
		{
			++NumAllocatedPages;
		}
	}
	return NumAllocatedPages;
}

}
