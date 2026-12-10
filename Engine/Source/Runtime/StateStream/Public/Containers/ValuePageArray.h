// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ValuePageView.h"
#include "Containers/ValueDataArray.h"
#include "CoreTypes.h"
#include "Entity/EntityStreamConstants.h"
#include "HAL/UnrealMemory.h"
#include "Math/UnrealMathUtility.h"

namespace UE::StateStream::Private
{

/** How a page array finds a page's entry */
enum class EPageIndexing : uint8
{
	/** Only the pages listed, packed in page order, found as an entity's value is (per 64 page indices a view of the pages
	 *  listed: a word load and a popcount). Built afresh each use: a tick's pages, a frame's blend. */
	Listed,

	/** An entry per covered page, at its index, kept from one use to the next: the marks say which hold values. And per covered
	 *  page, apart from the entries, its view of the values by offset (FValueOffsetView): one load of 16 bytes on the write
	 *  path, rewritten only when it changes. The producer's pages. */
	Direct,
};

/** A page's view of a page array's values by offset: ViewMask's values one after the other from FirstValue, an entity's at its
 *  rank in the mask (as TValuePageView). An offset rather than a pointer: the same from one use of the values to the next when
 *  the page's entities are, so a layout writes it only when it changes, and the cores reading it keep their copy. */
struct FValueOffsetView
{
	uint64 ViewMask = 0;
	int32 FirstValue = 0;
};

/** Pages marked per 64 page indices, an entry per page (see EPageIndexing), and the values their views take (Direct: by
 *  offset, FValueOffsetView). Listed: marked
 *  in any order, counted, then each entry filled in place; PageType has an int32 PageIndex, and is zero-constructible. */
template<typename PageType, typename ValueType, EPageIndexing PageIndexing = EPageIndexing::Listed>
class TValuePageArray
{
public:
	/** Cover NumPages page indices: the new ones marked none. Direct: their entries default-constructed. */
	void CoverListedPages(const int32 NumPages)
	{
		const int32 NumWords = (NumPages + WordBits - 1) >> WordShift;
		if (WordPages.Num() < NumWords)
		{
			WordPages.SetNumZeroed(NumWords);
		}
		if constexpr (PageIndexing == EPageIndexing::Direct)
		{
			if (PageEntries.Num() < NumPages)
			{
				PageEntries.SetNum(NumPages);
				PageViews.SetNum(NumPages);
			}
		}
	}

	/** Mark a covered page */
	FORCEINLINE void MarkListedPage(const int32 PageIndex)
	{
		WordPages.GetData()[PageIndex >> WordShift].ViewMask |= 1ull << (PageIndex & (WordBits - 1));
	}

	/** Mark a covered word of pages at once: words apart from one another may be set on workers */
	FORCEINLINE void SetWordPages(const int32 WordIndex, const uint64 PageBits)
	{
		WordPages.GetData()[WordIndex].ViewMask = PageBits;
	}

	/** The pages marked of a covered word */
	FORCEINLINE uint64 GetWordPages(const int32 WordIndex) const
	{
		return WordPages.GetData()[WordIndex].ViewMask;
	}

	/** Words of 64 page indices covered */
	FORCEINLINE int32 NumCoveredWords() const
	{
		return WordPages.Num();
	}

	/** The pages marked: their number. Listed: their entries packed in page order, each with its index and else zeroed. */
	int32 CountListedPages()
	{
		int32 NumPages = 0;
		for (const TValuePageView<PageType>& Word : WordPages)
		{
			NumPages += static_cast<int32>(FMath::CountBits64(Word.ViewMask));
		}
		if constexpr (PageIndexing == EPageIndexing::Listed)
		{
			checkSlow(PageEntries.IsEmpty());
			PageEntries.SetNumZeroed(NumPages, EAllowShrinking::No);
			PageType* NextPage = PageEntries.GetData();
			for (int32 WordIndex = 0; WordIndex < WordPages.Num(); ++WordIndex)
			{
				TValuePageView<PageType>& Word = WordPages.GetData()[WordIndex];
				Word.ViewValues = NextPage;
				for (uint64 Bits = Word.ViewMask; Bits; Bits &= Bits - 1)
				{
					(NextPage++)->PageIndex = (WordIndex << WordShift) + static_cast<int32>(FMath::CountTrailingZeros64(Bits));
				}
			}
		}
		return NumPages;
	}

	/** Listed: the entry of a page listed, null for another, once counted. Direct: the entry of a covered page, marked or not,
	 *  null past them. */
	FORCEINLINE PageType* FindListedPage(const int32 PageIndex) const
	{
		if constexpr (PageIndexing == EPageIndexing::Listed)
		{
			const int32 WordIndex = PageIndex >> WordShift;
			return WordIndex < WordPages.Num() ? WordPages.GetData()[WordIndex].FindEntityValue(PageIndex & (WordBits - 1)) : nullptr;
		}
		else
		{
			return PageIndex < PageEntries.Num() ? const_cast<PageType*>(PageEntries.GetData()) + PageIndex : nullptr;
		}
	}

	/** Direct: the view of a covered page, null past them */
	FORCEINLINE FValueOffsetView* FindPageView(const int32 PageIndex) const
	{
		static_assert(PageIndexing == EPageIndexing::Direct, "A listed array's entries hold their own views");
		return PageIndex < PageViews.Num() ? const_cast<FValueOffsetView*>(PageViews.GetData()) + PageIndex : nullptr;
	}

	/** Direct: a page's view of the values, as a value view. Once laid out (LayOutPageViews) and the values taken. */
	FORCEINLINE TValuePageView<ValueType> GetValueView(const FValueOffsetView& PageView) const
	{
		return TValuePageView<ValueType>{PageView.ViewMask ? PageValues.GetArrayData() + PageView.FirstValue : nullptr, PageView.ViewMask};
	}

	/** Direct: each page marked given the next values, in page order, its view's offset written only when it changes. Returns
	 *  the values the views take: the values are then reserved and taken. */
	int32 LayOutPageViews()
	{
		static_assert(PageIndexing == EPageIndexing::Direct, "A listed array takes its entries' views itself");
		int32 FirstValue = 0;
		for (int32 WordIndex = 0; WordIndex < WordPages.Num(); ++WordIndex)
		{
			for (uint64 Pages = WordPages.GetData()[WordIndex].ViewMask; Pages; Pages &= Pages - 1)
			{
				FValueOffsetView& PageView = PageViews.GetData()[(WordIndex << WordShift) + static_cast<int32>(FMath::CountTrailingZeros64(Pages))];
				if (PageView.FirstValue != FirstValue)
				{
					PageView.FirstValue = FirstValue;
				}
				FirstValue += static_cast<int32>(FMath::CountBits64(PageView.ViewMask));
			}
		}
		return FirstValue;
	}

	/** Listed: the first entry of a covered word of page indices, the word's others following it in page order. Once counted. */
	FORCEINLINE PageType* FindFirstWordPage(const int32 WordIndex) const
	{
		static_assert(PageIndexing == EPageIndexing::Listed, "A direct array finds a page by its index");
		return WordPages.GetData()[WordIndex].ViewValues;
	}

	/** The values the pages' views take */
	FORCEINLINE TValueDataArray<ValueType>& GetPageValues()
	{
		return PageValues;
	}

	FORCEINLINE const TValueDataArray<ValueType>& GetPageValues() const
	{
		return PageValues;
	}

	/** The marks and the values let go of, the cover kept. Listed: the entries too; Direct: the entries kept. bTrimSlack: the
	 *  memory held far beyond this use is let go of too. */
	void ResetListedPages(const bool bTrimSlack)
	{
		if constexpr (PageIndexing == EPageIndexing::Listed)
		{
			if (bTrimSlack)
			{
				ResetTrimmingSlack(PageEntries);
			}
			else
			{
				PageEntries.Reset();
			}
		}
		if (WordPages.Num() > 0)
		{
			FMemory::Memzero(WordPages.GetData(), WordPages.Num() * sizeof(TValuePageView<PageType>));
		}
		PageValues.ResetArrayValues(bTrimSlack);
	}

	/** Every page and value let go of, the memory too: none covered */
	void EmptyArrayPages()
	{
		PageEntries.Empty();
		PageViews.Empty();
		WordPages.Empty();
		PageValues.EmptyArrayValues();
	}

	uint64 GetAllocatedSize() const
	{
		return PageEntries.GetAllocatedSize() + PageViews.GetAllocatedSize() + WordPages.GetAllocatedSize() + PageValues.GetAllocatedSize();
	}

	/** Listed: the pages listed since the last reset, in page order. Direct: an entry per covered page, at its index. */
	TArray<PageType> PageEntries;

	/** Direct: per covered page, at its index, its view of the values. Empty when listed. */
	TArray<FValueOffsetView> PageViews;

private:
	/** Per 64 page indices: the pages marked, and (Listed, once counted) their first entry */
	TArray<TValuePageView<PageType>> WordPages;

	TValueDataArray<ValueType> PageValues;
};

} // namespace UE::StateStream::Private
