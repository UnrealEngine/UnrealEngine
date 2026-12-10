// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Entity/WriterTickData.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Templates/AlignmentTemplates.h"

namespace UE::StateStream::Private
{
	void FWriterPageMask::TakeSetWords(const TConstArrayView<FWriterPageMask*> Arrays, TArray<FIndexedBitWord>& OutWords, int32* const OutNumSharedWords,
		TArray<uint64>* const OutSharedBits)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(StateStream::TakeSetWords);
		OutWords.Reset();
		if (OutNumSharedWords)
		{
			*OutNumSharedWords = 0;
		}
		if (OutSharedBits)
		{
			OutSharedBits->Reset();
		}
		int32 NumSummaryWords = 0;
		for (const FWriterPageMask* Array : Arrays)
		{
			NumSummaryWords = FMath::Max(NumSummaryWords, Array->SummaryWords.Num());
		}
		if (Arrays.Num() == 1)
		{
			FWriterPageMask& Array = *Arrays[0];
			for (int32 SummaryIndex = 0; SummaryIndex < NumSummaryWords; ++SummaryIndex)
			{
				for (uint64 Summary = Array.SummaryWords[SummaryIndex]; Summary; Summary &= Summary - 1)
				{
					FIndexedBitWord& Word = OutWords.AddDefaulted_GetRef();
					Word.WordIndex = (SummaryIndex << WordShift) + static_cast<int32>(FMath::CountTrailingZeros64(Summary));
					Word.WordBits = Array.BitWords[Word.WordIndex];
					Array.BitWords[Word.WordIndex] = 0;
				}
				Array.SummaryWords[SummaryIndex] = 0;
			}
			if (OutSharedBits)
			{
				OutSharedBits->SetNumZeroed(OutWords.Num());
			}
			return;
		}

		// The words listed first, and those several arrays set counted, then each word's bits read off the arrays holding it
		int32 NumSharedWords = 0;
		for (int32 SummaryIndex = 0; SummaryIndex < NumSummaryWords; ++SummaryIndex)
		{
			uint64 Summary = 0;
			uint64 SharedSummary = 0;
			for (const FWriterPageMask* Array : Arrays)
			{
				const uint64 ArraySummary = SummaryIndex < Array->SummaryWords.Num() ? Array->SummaryWords[SummaryIndex] : 0;
				SharedSummary |= Summary & ArraySummary;
				Summary |= ArraySummary;
			}
			NumSharedWords += static_cast<int32>(FMath::CountBits64(SharedSummary));
			for (; Summary; Summary &= Summary - 1)
			{
				OutWords.AddDefaulted_GetRef().WordIndex = (SummaryIndex << WordShift) + static_cast<int32>(FMath::CountTrailingZeros64(Summary));
			}
		}
		if (OutNumSharedWords)
		{
			*OutNumSharedWords = NumSharedWords;
		}
		if (OutSharedBits)
		{
			OutSharedBits->SetNumZeroed(OutWords.Num());
		}
		uint64* const SharedBits = OutSharedBits ? OutSharedBits->GetData() : nullptr;
		ParallelForWork(OutWords.Num(), OutWords.Num() * Arrays.Num() * PageBitsWork, [&OutWords, &Arrays, SharedBits](const int32 OutIndex)
		{
			FIndexedBitWord& Word = OutWords[OutIndex];
			const int32 SummaryIndex = Word.WordIndex >> WordShift;
			const uint64 SummaryBit = 1ull << (Word.WordIndex & (WordBits - 1));
			uint64 Shared = 0;
			for (const FWriterPageMask* Array : Arrays)
			{
				if (SummaryIndex < Array->SummaryWords.Num() && (Array->SummaryWords[SummaryIndex] & SummaryBit))
				{
					// An entity several threads wrote in a tick (in its passes, one after the other): its bits merge
					const uint64 ArrayBits = Array->BitWords[Word.WordIndex];
					Shared |= Word.WordBits & ArrayBits;
					Word.WordBits |= ArrayBits;
				}
			}
			if (SharedBits)
			{
				SharedBits[OutIndex] = Shared;
			}
		});
		for (FWriterPageMask* Array : Arrays)
		{
			Array->bHoldsTakenWords = true;
		}
	}

	void FWriterPageMask::GrowBitWords(const int32 WordIndex)
	{
		// Geometric, so bits set in order grow the words a few times only; in whole words of summary
		const int32 NumWords = Align(FMath::Max(WordIndex + 1, BitWords.Num() + BitWords.Num() / 2), WordBits);
		BitWords.SetNumZeroed(NumWords);
		SummaryWords.SetNumZeroed(NumWords / WordBits);
	}

	void FWriterPageMask::ClearSetWords()
	{
		for (int32 SummaryIndex = 0; SummaryIndex < SummaryWords.Num(); ++SummaryIndex)
		{
			for (uint64 Summary = SummaryWords[SummaryIndex]; Summary; Summary &= Summary - 1)
			{
				BitWords[(SummaryIndex << WordShift) + static_cast<int32>(FMath::CountTrailingZeros64(Summary))] = 0;
			}
			SummaryWords[SummaryIndex] = 0;
		}
		bHoldsTakenWords = false;
	}

	namespace
	{
		/** A (proxy, tick) pair this thread wrote, with its writer for them */
		struct FCachedThreadWriter
		{
			/** See FindCachedWriter: 0 for none, as no proxy has writer key 0 */
			uint64 CacheKey = 0;

			/** The thread's writer for them */
			FTickThreadWriter* ThreadWriter = nullptr;
		};

		/** Shared by every entity type, so more than a single type needs */
		constexpr int32 NumCachedWriters = 8;

		/** The last pairs this thread wrote, newest first */
		thread_local FCachedThreadWriter CachedWriters[NumCachedWriters];
	}

	uint32 AllocateWriterKey()
	{
		static std::atomic<uint32> NextWriterKey = 1;
		return NextWriterKey.fetch_add(1, std::memory_order_relaxed);
	}

	FTickThreadWriter* FindCachedWriter(const uint64 CacheKey)
	{
		for (const FCachedThreadWriter& Cached : CachedWriters)
		{
			if (Cached.CacheKey == CacheKey)
			{
				return Cached.ThreadWriter;
			}
		}
		return nullptr;
	}

	void CacheThreadWriter(const uint64 CacheKey, FTickThreadWriter* const ThreadWriter)
	{
		for (int32 CacheIndex = NumCachedWriters - 1; CacheIndex > 0; --CacheIndex)
		{
			CachedWriters[CacheIndex] = CachedWriters[CacheIndex - 1];
		}
		CachedWriters[0] = FCachedThreadWriter{CacheKey, ThreadWriter};
	}
}
