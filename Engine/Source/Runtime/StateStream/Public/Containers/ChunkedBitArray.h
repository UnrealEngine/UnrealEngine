// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "HAL/PlatformAtomics.h"
#include "HAL/PlatformMath.h"
#include "Pow2ChunkedArray.h"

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
	int32 GetNumWords() const { return FPlatformAtomics::AtomicRead(const_cast<volatile int32*>(&NumWords)); }

	/** Bit capacity (word-granular). */
	int32 Num() const { return GetNumWords() << BitsPerWordLog2; }

	/** Exact number of set bits. */
	int32 NumSetBits() const { return FPlatformAtomics::AtomicRead(const_cast<volatile int32*>(&SetCount)); }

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

	/** Lock-free read of word W (0 for an unpublished/out-of-range word). */
	uint64 WordAt(int32 WordIndex) const
	{
		return (WordIndex >= 0 && WordIndex < GetNumWords()) ? Words[static_cast<uint32>(WordIndex)] : 0ULL;
	}

	/** Lock-free read of summary word S. */
	uint64 SummaryAt(int32 SummaryIndex) const
	{
		const int32 Num = FPlatformAtomics::AtomicRead(const_cast<volatile int32*>(&NumSummaryWords));
		return (SummaryIndex >= 0 && SummaryIndex < Num) ? Summary[static_cast<uint32>(SummaryIndex)] : 0ULL;
	}

	FPow2ChunkedArray<uint64> Words;
	FPow2ChunkedArray<uint64> Summary; // 1 bit per word; conservative (set-only between ClearAllBits calls)
	volatile int32 NumWords = 0;
	volatile int32 NumSummaryWords = 0;
	volatile int32 SetCount = 0;
};

inline void FChunkedBitArray::PadToNum(int32 InNumBits)
{
	const int32 NeededWords = (InNumBits + BitsPerWord - 1) >> BitsPerWordLog2;
	if (NeededWords > NumWords)
	{
		// Construct the summary, then the words, before publishing NumWords: a writer that sees the new
		// NumWords may SetBit a fresh word, which also writes that word's summary bit.
		const int32 NeededSummaryWords = (NeededWords + BitsPerWord - 1) >> BitsPerWordLog2;
		Summary.GrowToNumConstructed(static_cast<uint32>(NeededSummaryWords), 0ULL);
		FPlatformAtomics::InterlockedExchange(&NumSummaryWords, NeededSummaryWords);

		Words.GrowToNumConstructed(static_cast<uint32>(NeededWords), 0ULL);
		FPlatformAtomics::InterlockedExchange(&NumWords, NeededWords);
	}
}

inline void FChunkedBitArray::SetBit(int32 Index)
{
	const int32 WordIndex = Index >> BitsPerWordLog2;
	checkSlow(WordIndex < NumWords);
	const uint64 BitMask = 1ULL << (Index & (BitsPerWord - 1));

	// Already-set fast path: a plain load instead of a locked RMW. Benign race - a concurrent
	// clearer/setter still resolves through the InterlockedOr below when the bit reads clear; a
	// stale "set" read means another thread's set is already published, which is the same outcome.
	// Steady-state tag writes (Valid re-published every SetComponentOffset, Dirty entity tags on
	// multi-component entities) hit this path constantly - profiled at ~40ns per avoided locked op.
	if ((Words[static_cast<uint32>(WordIndex)] & BitMask) != 0)
	{
		return;
	}

	const uint64 Prior = static_cast<uint64>(
		FPlatformAtomics::InterlockedOr(reinterpret_cast<volatile int64*>(&Words[static_cast<uint32>(WordIndex)]), static_cast<int64>(BitMask)));

	if ((Prior & BitMask) == 0)
	{
		FPlatformAtomics::InterlockedIncrement(&SetCount);
		if (Prior == 0)
		{
			// First bit set in this word - mark the word non-empty in the (conservative) summary.
			const int32 SummaryIndex = WordIndex >> BitsPerWordLog2;
			const uint64 SummaryMask = 1ULL << (WordIndex & (BitsPerWord - 1));
			FPlatformAtomics::InterlockedOr(reinterpret_cast<volatile int64*>(&Summary[static_cast<uint32>(SummaryIndex)]), static_cast<int64>(SummaryMask));
		}
	}
}

inline void FChunkedBitArray::ClearBit(int32 Index)
{
	const int32 WordIndex = Index >> BitsPerWordLog2;
	checkSlow(WordIndex < NumWords);
	const uint64 BitMask = 1ULL << (Index & (BitsPerWord - 1));

	const uint64 Prior = static_cast<uint64>(
		FPlatformAtomics::InterlockedAnd(reinterpret_cast<volatile int64*>(&Words[static_cast<uint32>(WordIndex)]), static_cast<int64>(~BitMask)));

	if ((Prior & BitMask) != 0)
	{
		FPlatformAtomics::InterlockedDecrement(&SetCount);
		// Summary is intentionally left set: clearing it here would race a concurrent SetBit to another
		// bit in the same word. A stale summary bit only costs a wasted word scan during iteration.
	}
}

inline void FChunkedBitArray::ClearAllBits()
{
	const int32 LocalNumWords = NumWords;
	for (int32 Word = 0; Word < LocalNumWords; ++Word)
	{
		Words[static_cast<uint32>(Word)] = 0ULL;
	}
	const int32 LocalNumSummaryWords = NumSummaryWords;
	for (int32 SummaryWord = 0; SummaryWord < LocalNumSummaryWords; ++SummaryWord)
	{
		Summary[static_cast<uint32>(SummaryWord)] = 0ULL;
	}
	FPlatformAtomics::InterlockedExchange(&SetCount, 0);
}

inline void FChunkedBitArray::RebuildSummary()
{
	int32 Count = 0;
	for (int32 SummaryWord = 0; SummaryWord < NumSummaryWords; ++SummaryWord)
	{
		uint64 SummaryBits = 0;
		const int32 Base = SummaryWord << BitsPerWordLog2;
		const int32 End = FPlatformMath::Min(Base + BitsPerWord, NumWords);
		for (int32 Word = Base; Word < End; ++Word)
		{
			const uint64 Bits = Words[static_cast<uint32>(Word)];
			if (Bits != 0)
			{
				SummaryBits |= 1ULL << (Word - Base);
				Count += static_cast<int32>(FPlatformMath::CountBits64(Bits));
			}
		}
		Summary[static_cast<uint32>(SummaryWord)] = SummaryBits;
	}
	FPlatformAtomics::InterlockedExchange(&SetCount, Count);
}

inline void FChunkedBitArray::CopyFrom(const FChunkedBitArray& Other)
{
	PadToNum(Other.Num());
	const int32 OtherNumWords = Other.GetNumWords();
	for (int32 Word = 0; Word < NumWords; ++Word)
	{
		Words[static_cast<uint32>(Word)] = (Word < OtherNumWords) ? Other.Words[static_cast<uint32>(Word)] : 0ULL;
	}
	RebuildSummary();
}

inline void FChunkedBitArray::CombineWithBitwiseAND(const FChunkedBitArray& Other)
{
	int32 Count = 0;
	for (int32 SummaryWord = 0; SummaryWord < NumSummaryWords; ++SummaryWord)
	{
		uint64 SummaryBits = Summary[static_cast<uint32>(SummaryWord)];
		uint64 NewSummaryBits = 0;
		while (SummaryBits != 0)
		{
			const int32 Bit = static_cast<int32>(FPlatformMath::CountTrailingZeros64(SummaryBits));
			SummaryBits &= SummaryBits - 1;

			const int32 Word = (SummaryWord << BitsPerWordLog2) + Bit;
			const uint64 Result = Words[static_cast<uint32>(Word)] & Other.WordAt(Word);
			Words[static_cast<uint32>(Word)] = Result;
			if (Result != 0)
			{
				NewSummaryBits |= 1ULL << Bit;
				Count += static_cast<int32>(FPlatformMath::CountBits64(Result));
			}
		}
		Summary[static_cast<uint32>(SummaryWord)] = NewSummaryBits;
	}
	FPlatformAtomics::InterlockedExchange(&SetCount, Count);
}

inline void FChunkedBitArray::SetWord(int32 WordIndex, uint64 Value)
{
	PadToNum((WordIndex + 1) << BitsPerWordLog2);
	uint64& Word = Words[static_cast<uint32>(WordIndex)];
	const uint64 Prior = Word;
	Word = Value;
	FPlatformAtomics::InterlockedAdd(&SetCount,
		static_cast<int32>(FPlatformMath::CountBits64(Value)) - static_cast<int32>(FPlatformMath::CountBits64(Prior)));
	if (Value != 0)
	{
		const int32 SummaryIndex = WordIndex >> BitsPerWordLog2;
		const uint64 SummaryTag = 1ULL << (WordIndex & (BitsPerWord - 1));
		Summary[static_cast<uint32>(SummaryIndex)] |= SummaryTag;
	}
	// Value == 0 leaves the summary conservatively set (same policy as ClearBit).
}

inline void FChunkedBitArray::CombineWithBitwiseOR(const FChunkedBitArray& Other)
{
	PadToNum(Other.Num());
	const int32 OtherNumWords = Other.GetNumWords();
	for (int32 Word = 0; Word < OtherNumWords; ++Word)
	{
		Words[static_cast<uint32>(Word)] |= Other.Words[static_cast<uint32>(Word)];
	}
	RebuildSummary();
}

}
