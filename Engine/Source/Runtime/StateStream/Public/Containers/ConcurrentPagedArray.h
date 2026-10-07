// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Containers/StaticArray.h"
#include "HAL/PlatformAtomics.h"

namespace UE::StateStream::Private
{

/** Paged array growing by fixed-size blocks. Pages are allocated lock-free and never move, so concurrent
 *  writes to different indices are safe. RemoveAt and EnsureCapacity are single-threaded. */
template<typename DataType>
struct TConcurrentPagedArray
{
	static constexpr int32 PageSize = 1024;

	TConcurrentPagedArray() = default;
	~TConcurrentPagedArray();
	TConcurrentPagedArray(const TConcurrentPagedArray& Other);
	TConcurrentPagedArray& operator=(const TConcurrentPagedArray& Other);

	/** Access data value at a given index - lock-free */
	const DataType& operator[](int32 DataIndex) const;

	/** Remove a value from the array - NOT thread-safe, call single-threaded only */
	void RemoveAt(int32 DataIndex);

	/** Set the data value at a specific index - lock-free for concurrent writes */
	void SetDataValue(int32 DataIndex, const DataType& DataValue);

	/** Pre-size the pages array - called single-threaded from EnsureComponentCapacity */
	void EnsureCapacity(int32 DataIndex);

	/** Get the max size of the paged array */
	int32 GetMaxSize() const { return FPlatformAtomics::AtomicRead(&MaxSize) + 1; }

	struct FPagedBlock
	{
		/** Static array of size PageSize */
		TStaticArray<DataType, PageSize> DataBlock;

		/** Number of real elements per block */
		volatile int32 BlockSize = 0;

		/** Initialize all block values to default */
		void InitDefaults(const DataType& InDefaultValue);
	};

	/** List of pages - raw pointers with atomic access via FPlatformAtomics */
	TArray<FPagedBlock*> PagePtrs;

	/** Default value used when no data available */
	DataType DefaultValue{};

	/** Max size that has been allocated */
	volatile int32 MaxSize = 0;
};

template<typename DataType>
inline void TConcurrentPagedArray<DataType>::FPagedBlock::InitDefaults(const DataType& InDefaultValue)
{
	for (auto& Value : DataBlock)
	{
		Value = InDefaultValue;
	}
}

template<typename DataType>
inline TConcurrentPagedArray<DataType>::~TConcurrentPagedArray()
{
	for (int32 i = 0; i < PagePtrs.Num(); ++i)
	{
		delete PagePtrs[i];
	}
}

template<typename DataType>
inline TConcurrentPagedArray<DataType>::TConcurrentPagedArray(const TConcurrentPagedArray<DataType>& Other)
	: DefaultValue(Other.DefaultValue)
	, MaxSize(Other.MaxSize)
{
	PagePtrs.SetNum(Other.PagePtrs.Num());
	for (int32 i = 0; i < Other.PagePtrs.Num(); ++i)
	{
		FPagedBlock* OtherPage = Other.PagePtrs[i];
		PagePtrs[i] = OtherPage ? new FPagedBlock(*OtherPage) : nullptr;
	}
}

template<typename DataType>
inline TConcurrentPagedArray<DataType>& TConcurrentPagedArray<DataType>::operator=(const TConcurrentPagedArray<DataType>& Other)
{
	if (this != &Other)
	{
		for (int32 i = 0; i < PagePtrs.Num(); ++i)
		{
			delete PagePtrs[i];
		}

		PagePtrs.SetNum(Other.PagePtrs.Num());
		for (int32 i = 0; i < Other.PagePtrs.Num(); ++i)
		{
			FPagedBlock* OtherPage = Other.PagePtrs[i];
			PagePtrs[i] = OtherPage ? new FPagedBlock(*OtherPage) : nullptr;
		}
		DefaultValue = Other.DefaultValue;
		MaxSize = Other.MaxSize;
	}
	return *this;
}

template<typename DataType>
inline const DataType& TConcurrentPagedArray<DataType>::operator[](int32 DataIndex) const
{
	const int32 PageIdx = DataIndex / PageSize;
	const int32 InnerIdx = DataIndex % PageSize;

	if (PagePtrs.IsValidIndex(PageIdx))
	{
		FPagedBlock* Page = (FPagedBlock*)FPlatformAtomics::AtomicRead((volatile const PTRINT*)&PagePtrs[PageIdx]);
		if (Page)
		{
			return Page->DataBlock[InnerIdx];
		}
	}
	return DefaultValue;
}

template<typename DataType>
void TConcurrentPagedArray<DataType>::SetDataValue(int32 DataIndex, const DataType& DataValue)
{
	const int32 PageIdx = DataIndex / PageSize;
	const int32 InnerIdx = DataIndex % PageSize;

	check(PagePtrs.IsValidIndex(PageIdx));

	FPagedBlock* Page = (FPagedBlock*)FPlatformAtomics::AtomicRead((volatile const PTRINT*)&PagePtrs[PageIdx]);

	if (!Page)
	{
		// Lock-free page allocation via compare-exchange
		FPagedBlock* NewPage = new FPagedBlock();
		NewPage->InitDefaults(DefaultValue);

		FPagedBlock* Result = (FPagedBlock*)FPlatformAtomics::InterlockedCompareExchangePointer(
			(void**)&PagePtrs[PageIdx], NewPage, nullptr);

		if (Result == nullptr)
		{
			Page = NewPage;  // We won the race
		}
		else
		{
			delete NewPage;  // Another thread created it first
			Page = Result;
		}
	}

	Page->DataBlock[InnerIdx] = DataValue;
	FPlatformAtomics::InterlockedIncrement(&Page->BlockSize);

	// Update max size atomically
	volatile int32* MaxSizePtr = &MaxSize;
	int32 OldMax = FPlatformAtomics::AtomicRead(MaxSizePtr);
	while (OldMax < DataIndex)
	{
		int32 Result = FPlatformAtomics::InterlockedCompareExchange(MaxSizePtr, DataIndex, OldMax);
		if (Result == OldMax)
		{
			break;
		}
		OldMax = Result;
	}
}

template<typename DataType>
void TConcurrentPagedArray<DataType>::EnsureCapacity(int32 DataIndex)
{
	const int32 PageIdx = DataIndex / PageSize;
	if (PagePtrs.Num() <= PageIdx)
	{
		const int32 OldNum = PagePtrs.Num();
		PagePtrs.SetNum(PageIdx + 1);
		for (int32 i = OldNum; i <= PageIdx; ++i)
		{
			PagePtrs[i] = nullptr;
		}
	}
}

template<typename DataType>
inline void TConcurrentPagedArray<DataType>::RemoveAt(int32 DataIndex)
{
	const int32 PageIdx = DataIndex / PageSize;
	const int32 InnerIdx = DataIndex % PageSize;

	if (PagePtrs.IsValidIndex(PageIdx))
	{
		FPagedBlock* Page = PagePtrs[PageIdx];
		if (Page && Page->DataBlock[InnerIdx] != DefaultValue)
		{
			int32 NewSize = FPlatformAtomics::InterlockedDecrement(&Page->BlockSize);

			if (NewSize == 0)
			{
				delete Page;
				PagePtrs[PageIdx] = nullptr;
			}
			else
			{
				Page->DataBlock[InnerIdx] = DefaultValue;
			}
		}
	}
}

}
