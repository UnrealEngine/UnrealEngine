// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "HAL/PlatformMath.h"
#include "Misc/AssertionMacros.h"
#include "Pow2ChunkedArray.h"

#include <atomic>

namespace UE::StateStream::Private
{

/** Grow-safe, pointer-stable bitset. Words never move, so lock-free readers stay valid while the owner grows
 *  it; the caller serializes growth (PadToNum, ClearAllBits). SetBit and ClearBit are atomic per word. A
 *  per-word summary lets iteration skip empty words. ClearBit leaves it set to avoid a set/clear race, so it
 *  can over-report but never skips a set bit; ClearAllBits resets it. */
class FChunkedBitArray
{
public:
	static constexpr int32 BitsPerWordLog2 = 6;
	static constexpr int32 BitsPerWord = 1 << BitsPerWordLog2; // 64

	FChunkedBitArray() = default;

	// Deep copy (FPow2ChunkedArray owns heap and is not shallow-copyable). Copy is used to relocate in
	// TArray<FChunkedBitArray> and to snapshot masks (FEntityAccessor copy / CombineEntityMasks Equal).
	FChunkedBitArray(const FChunkedBitArray& Other) { CopyFrom(Other); }
	FChunkedBitArray& operator=(const FChunkedBitArray& Other)
	{
		if (this != &Other)
		{
			CopyFrom(Other);
		}
		return *this;
	}

	/** Number of published words. */
	int32 GetNumWords() const
	{
		return NumWords.load();
	}

	/** Bit capacity (word-granular). */
	int32 Num() const { return GetNumWords() << BitsPerWordLog2; }

	/** Exact number of set bits. */
	int32 NumSetBits() const
	{
		return SetCount.load();
	}

	bool IsEmpty() const { return NumSetBits() == 0; }
	bool IsValidIndex(int32 Index) const { return Index >= 0 && Index < Num(); }

	/** Grow so bit InNumBits-1 is addressable. Single-threaded; caller serializes growth. */
	void PadToNum(int32 InNumBits);

	/** Atomically set a bit. The word must already be allocated (call PadToNum first). */
	void SetBit(int32 Index);

	/** Atomically clear a bit. The word must already be allocated. */
	void ClearBit(int32 Index);

	/** Lock-free membership read. Index must be < Num(). */
	bool operator[](int32 Index) const
	{
		const int32 WordIndex = Index >> BitsPerWordLog2;
		const uint64 BitMask = 1ULL << (Index & (BitsPerWord - 1));
		return (WordAt(WordIndex) & BitMask) != 0;
	}

	/** Bounds-checked lock-free membership read. */
	bool IsSet(int32 Index) const { return IsValidIndex(Index) && (*this)[Index]; }

	/** Zero every bit but keep the allocated capacity (single-threaded - for per-frame reuse). */
	void ClearAllBits();

	// The combine ops below are single-threaded scratch operations: they mutate *this word-by-word
	// (non-atomic) and are meant for a thread-local accumulator. Reading a shared operand (Other) is
	// safe while its owner is excluded from growth (e.g. under the caller's read lock).

	/** Copy Other's contents into *this (grows to Other's size, zeroes any tail). */
	void CopyFrom(const FChunkedBitArray& Other);

	/** In-place this &= Other. Word-wise; skips empty summary blocks in *this (AND only clears bits). */
	void CombineWithBitwiseAND(const FChunkedBitArray& Other);

	/** In-place this |= Other (grows *this to cover Other). */
	void CombineWithBitwiseOR(const FChunkedBitArray& Other);

	/** Overwrite one whole 64-bit word - single-threaded scratch op (like the combines). Grows to cover
	 *  the word; maintains Summary and the exact SetCount. */
	void SetWord(int32 WordIndex, uint64 Value);

	// The intersections below never write, so any number of threads, or a callback re-entering them, may run
	// them on the same operands, as long as no operand grows meanwhile.

	/** Number of bits set in both *this and Other */
	int32 NumSetBitsInAnd(const FChunkedBitArray& Other) const;

	/** Call Function(int32 Index), in index order, for every bit set in *this, in First and, unless null, in Second */
	template<typename FunctionType>
	void ForEachSetBitInAnd(const FChunkedBitArray& First, const FChunkedBitArray* Second, const FunctionType& Function) const;

	/** Forward iterator over set bits that skips empty words, used like TConstSetBitIterator:
	 *  for (FChunkedBitArray::FSetBitIterator It = Bits.IterateSetBits(); It; ++It) { It.GetIndex(); } */
	class FSetBitIterator
	{
	public:
		explicit FSetBitIterator(const FChunkedBitArray& InOwner)
			: Owner(InOwner)
			, WordCount(InOwner.GetNumWords())
			, WordIndex(0)
			, CurrentWordBits(0)
		{
			LocateFrom(0);
		}

		explicit operator bool() const
		{
			return WordIndex < WordCount;
		}

		int32 GetIndex() const
		{
			return (WordIndex << BitsPerWordLog2) + static_cast<int32>(FPlatformMath::CountTrailingZeros64(CurrentWordBits));
		}

		void operator++()
		{
			CurrentWordBits &= (CurrentWordBits - 1); // clear the lowest set bit
			if (CurrentWordBits == 0)
			{
				LocateFrom(WordIndex + 1);
			}
		}

	private:
		/** Find the next non-empty word at or after StartWord, using the summary to skip empty runs. */
		void LocateFrom(int32 StartWord)
		{
			int32 Word = StartWord;
			while (Word < WordCount)
			{
				const int32 SummaryIndex = Word >> BitsPerWordLog2;
				const uint64 SummaryBits = Owner.SummaryAt(SummaryIndex) & (~0ULL << (Word & (BitsPerWord - 1)));
				if (SummaryBits == 0)
				{
					Word = (SummaryIndex + 1) << BitsPerWordLog2; // whole summary block empty - skip 64 words
					continue;
				}

				const int32 Candidate = (SummaryIndex << BitsPerWordLog2) + static_cast<int32>(FPlatformMath::CountTrailingZeros64(SummaryBits));
				const uint64 WordBits = Owner.WordAt(Candidate);
				if (WordBits != 0)
				{
					WordIndex = Candidate;
					CurrentWordBits = WordBits;
					return;
				}
				Word = Candidate + 1; // conservative summary false positive - keep scanning
			}
			WordIndex = WordCount;
			CurrentWordBits = 0;
		}

		const FChunkedBitArray& Owner;

		/** Word count when iteration began. Fixed so the end state stays the end if the owner grows. */
		const int32 WordCount;
		int32 WordIndex;
		uint64 CurrentWordBits;
	};

	FSetBitIterator IterateSetBits() const { return FSetBitIterator(*this); }

private:
	friend class FSetBitIterator;

	/** Recompute Summary + SetCount from Words (single-threaded). */
	void RebuildSummary();

	/** Call Function(int32 WordIndex, uint64 Bits) for every non-zero word of the intersection. Read-only. */
	template<typename FunctionType>
	void ForEachSetWordInAnd(const FChunkedBitArray& First, const FChunkedBitArray* Second, const FunctionType& Function) const;

	/** Lock-free read of word W (0 for an unpublished/out-of-range word). */
	uint64 WordAt(int32 WordIndex) const
	{
		return (WordIndex >= 0 && WordIndex < GetNumWords()) ? Words[static_cast<uint32>(WordIndex)].load(std::memory_order_relaxed) : 0ULL;
	}

	/** Lock-free read of summary word S. */
	uint64 SummaryAt(int32 SummaryIndex) const
	{
		const int32 Num = NumSummaryWords.load();
		return (SummaryIndex >= 0 && SummaryIndex < Num) ? Summary[static_cast<uint32>(SummaryIndex)].load(std::memory_order_relaxed) : 0ULL;
	}

	FPow2ChunkedArray<std::atomic<uint64>> Words;
	FPow2ChunkedArray<std::atomic<uint64>> Summary; // 1 bit per word; conservative (set-only between ClearAllBits calls)
	std::atomic<int32> NumWords = 0;
	std::atomic<int32> NumSummaryWords = 0;
	std::atomic<int32> SetCount = 0;
};

inline void FChunkedBitArray::PadToNum(int32 InNumBits)
{
	const int32 NeededWords = (InNumBits + BitsPerWord - 1) >> BitsPerWordLog2;
	if (NeededWords > NumWords.load(std::memory_order_relaxed))
	{
		// Construct the summary, then the words, before publishing NumWords: a writer that sees the new
		// NumWords may SetBit a fresh word, which also writes that word's summary bit.
		const int32 NeededSummaryWords = (NeededWords + BitsPerWord - 1) >> BitsPerWordLog2;
		Summary.GrowToNumConstructed(static_cast<uint32>(NeededSummaryWords), 0ULL);
		NumSummaryWords.store(NeededSummaryWords);

		Words.GrowToNumConstructed(static_cast<uint32>(NeededWords), 0ULL);
		NumWords.store(NeededWords);
	}
}

inline void FChunkedBitArray::SetBit(int32 Index)
{
	const int32 WordIndex = Index >> BitsPerWordLog2;
	checkSlow(WordIndex < NumWords.load(std::memory_order_relaxed));
	const uint64 BitMask = 1ULL << (Index & (BitsPerWord - 1));

	// Already-set fast path: a plain load instead of a locked RMW. Benign race - a concurrent
	// clearer/setter still resolves through the fetch_or below when the bit reads clear; a
	// stale "set" read means another thread's set is already published, which is the same outcome.
	// Steady-state tag writes (Valid re-published every SetComponentOffset, Dirty entity tags on
	// multi-component entities) hit this path constantly - profiled at ~40ns per avoided locked op.
	std::atomic<uint64>& Word = Words[static_cast<uint32>(WordIndex)];
	if ((Word.load(std::memory_order_relaxed) & BitMask) != 0)
	{
		return;
	}

	const uint64 Prior = Word.fetch_or(BitMask);

	if ((Prior & BitMask) == 0)
	{
		SetCount.fetch_add(1);
		if (Prior == 0)
		{
			// First bit set in this word - mark the word non-empty in the (conservative) summary.
			const int32 SummaryIndex = WordIndex >> BitsPerWordLog2;
			const uint64 SummaryMask = 1ULL << (WordIndex & (BitsPerWord - 1));
			Summary[static_cast<uint32>(SummaryIndex)].fetch_or(SummaryMask);
		}
	}
}

inline void FChunkedBitArray::ClearBit(int32 Index)
{
	const int32 WordIndex = Index >> BitsPerWordLog2;
	checkSlow(WordIndex < NumWords.load(std::memory_order_relaxed));
	const uint64 BitMask = 1ULL << (Index & (BitsPerWord - 1));

	const uint64 Prior = Words[static_cast<uint32>(WordIndex)].fetch_and(~BitMask);

	if ((Prior & BitMask) != 0)
	{
		SetCount.fetch_sub(1);
		// Summary is intentionally left set: clearing it here would race a concurrent SetBit to another
		// bit in the same word. A stale summary bit only costs a wasted word scan during iteration.
	}
}

inline void FChunkedBitArray::ClearAllBits()
{
	const int32 LocalNumWords = NumWords.load(std::memory_order_relaxed);
	for (int32 Word = 0; Word < LocalNumWords; ++Word)
	{
		Words[static_cast<uint32>(Word)].store(0ULL, std::memory_order_relaxed);
	}
	const int32 LocalNumSummaryWords = NumSummaryWords.load(std::memory_order_relaxed);
	for (int32 SummaryWord = 0; SummaryWord < LocalNumSummaryWords; ++SummaryWord)
	{
		Summary[static_cast<uint32>(SummaryWord)].store(0ULL, std::memory_order_relaxed);
	}
	SetCount.store(0);
}

inline void FChunkedBitArray::RebuildSummary()
{
	int32 Count = 0;
	const int32 LocalNumWords = NumWords.load(std::memory_order_relaxed);
	const int32 LocalNumSummaryWords = NumSummaryWords.load(std::memory_order_relaxed);
	for (int32 SummaryWord = 0; SummaryWord < LocalNumSummaryWords; ++SummaryWord)
	{
		uint64 SummaryBits = 0;
		const int32 Base = SummaryWord << BitsPerWordLog2;
		const int32 End = FPlatformMath::Min(Base + BitsPerWord, LocalNumWords);
		for (int32 Word = Base; Word < End; ++Word)
		{
			const uint64 Bits = Words[static_cast<uint32>(Word)].load(std::memory_order_relaxed);
			if (Bits != 0)
			{
				SummaryBits |= 1ULL << (Word - Base);
				Count += static_cast<int32>(FPlatformMath::CountBits64(Bits));
			}
		}
		Summary[static_cast<uint32>(SummaryWord)].store(SummaryBits, std::memory_order_relaxed);
	}
	SetCount.store(Count);
}

inline void FChunkedBitArray::CopyFrom(const FChunkedBitArray& Other)
{
	PadToNum(Other.Num());
	const int32 OtherNumWords = Other.GetNumWords();
	const int32 LocalNumWords = NumWords.load(std::memory_order_relaxed);
	for (int32 Word = 0; Word < LocalNumWords; ++Word)
	{
		const uint64 Bits = (Word < OtherNumWords) ? Other.Words[static_cast<uint32>(Word)].load(std::memory_order_relaxed) : 0ULL;
		Words[static_cast<uint32>(Word)].store(Bits, std::memory_order_relaxed);
	}
	RebuildSummary();
}

inline void FChunkedBitArray::CombineWithBitwiseAND(const FChunkedBitArray& Other)
{
	int32 Count = 0;
	const int32 LocalNumSummaryWords = NumSummaryWords.load(std::memory_order_relaxed);
	for (int32 SummaryWord = 0; SummaryWord < LocalNumSummaryWords; ++SummaryWord)
	{
		uint64 SummaryBits = Summary[static_cast<uint32>(SummaryWord)].load(std::memory_order_relaxed);
		uint64 NewSummaryBits = 0;
		while (SummaryBits != 0)
		{
			const int32 Bit = static_cast<int32>(FPlatformMath::CountTrailingZeros64(SummaryBits));
			SummaryBits &= SummaryBits - 1;

			const int32 Word = (SummaryWord << BitsPerWordLog2) + Bit;
			std::atomic<uint64>& WordBits = Words[static_cast<uint32>(Word)];
			const uint64 Result = WordBits.load(std::memory_order_relaxed) & Other.WordAt(Word);
			WordBits.store(Result, std::memory_order_relaxed);
			if (Result != 0)
			{
				NewSummaryBits |= 1ULL << Bit;
				Count += static_cast<int32>(FPlatformMath::CountBits64(Result));
			}
		}
		Summary[static_cast<uint32>(SummaryWord)].store(NewSummaryBits, std::memory_order_relaxed);
	}
	SetCount.store(Count);
}

inline int32 FChunkedBitArray::NumSetBitsInAnd(const FChunkedBitArray& Other) const
{
	int32 Count = 0;
	ForEachSetWordInAnd(Other, nullptr, [&Count](int32, uint64 Bits)
	{
		Count += static_cast<int32>(FPlatformMath::CountBits64(Bits));
	});
	return Count;
}

template<typename FunctionType>
void FChunkedBitArray::ForEachSetBitInAnd(const FChunkedBitArray& First, const FChunkedBitArray* Second, const FunctionType& Function) const
{
	ForEachSetWordInAnd(First, Second, [&Function](int32 WordIndex, uint64 Bits)
	{
		while (Bits != 0)
		{
			Function((WordIndex << BitsPerWordLog2) + static_cast<int32>(FPlatformMath::CountTrailingZeros64(Bits)));
			Bits &= Bits - 1;
		}
	});
}

template<typename FunctionType>
void FChunkedBitArray::ForEachSetWordInAnd(const FChunkedBitArray& First, const FChunkedBitArray* Second, const FunctionType& Function) const
{
	int32 NumCommonWords = FPlatformMath::Min(GetNumWords(), First.GetNumWords());
	if (Second)
	{
		NumCommonWords = FPlatformMath::Min(NumCommonWords, Second->GetNumWords());
	}

	// Only this side's summary is walked: it is conservative, so it may visit an empty word but never skips a set one
	for (int32 SummaryIndex = 0; (SummaryIndex << BitsPerWordLog2) < NumCommonWords; ++SummaryIndex)
	{
		uint64 SummaryBits = SummaryAt(SummaryIndex);
		while (SummaryBits != 0)
		{
			const int32 WordIndex = (SummaryIndex << BitsPerWordLog2) + static_cast<int32>(FPlatformMath::CountTrailingZeros64(SummaryBits));
			SummaryBits &= SummaryBits - 1;
			if (WordIndex >= NumCommonWords)
			{
				break;
			}

			uint64 Bits = WordAt(WordIndex) & First.WordAt(WordIndex);
			if (Second)
			{
				Bits &= Second->WordAt(WordIndex);
			}
			if (Bits != 0)
			{
				Function(WordIndex, Bits);
			}
		}
	}
}

inline void FChunkedBitArray::SetWord(int32 WordIndex, uint64 Value)
{
	PadToNum((WordIndex + 1) << BitsPerWordLog2);
	std::atomic<uint64>& Word = Words[static_cast<uint32>(WordIndex)];
	const uint64 Prior = Word.load(std::memory_order_relaxed);
	Word.store(Value, std::memory_order_relaxed);
	SetCount.fetch_add(static_cast<int32>(FPlatformMath::CountBits64(Value)) - static_cast<int32>(FPlatformMath::CountBits64(Prior)));
	if (Value != 0)
	{
		const int32 SummaryIndex = WordIndex >> BitsPerWordLog2;
		const uint64 SummaryTag = 1ULL << (WordIndex & (BitsPerWord - 1));
		std::atomic<uint64>& SummaryBits = Summary[static_cast<uint32>(SummaryIndex)];
		SummaryBits.store(SummaryBits.load(std::memory_order_relaxed) | SummaryTag, std::memory_order_relaxed);
	}
	// Value == 0 leaves the summary conservatively set (same policy as ClearBit).
}

inline void FChunkedBitArray::CombineWithBitwiseOR(const FChunkedBitArray& Other)
{
	PadToNum(Other.Num());
	const int32 OtherNumWords = Other.GetNumWords();
	for (int32 Word = 0; Word < OtherNumWords; ++Word)
	{
		std::atomic<uint64>& WordBits = Words[static_cast<uint32>(Word)];
		WordBits.store(WordBits.load(std::memory_order_relaxed) | Other.Words[static_cast<uint32>(Word)].load(std::memory_order_relaxed), std::memory_order_relaxed);
	}
	RebuildSummary();
}

}
