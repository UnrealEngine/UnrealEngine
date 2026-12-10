// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// HEADER_UNIT_SKIP - Internal to EntityStateStream.h (include that header instead; these siblings rely on its include order)

#pragma once

// Internal to the entity state stream: include "EntityStateStream.h" rather than this header directly.
// What a writer thread writes in the open producer tick: per component the entities it wrote (FWriterPageMask) and its overflow
// values (TWriterPageValues).

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/ChunkedBitArray.h"
#include "Containers/ChunkedDataArray.h"
#include "Containers/PublishOncePtr.h"
#include "Containers/ValuePageView.h"
#include "CoreTypes.h"
#include "Entity/EntityStreamConstants.h"
#include "HAL/PlatformMisc.h"
#include "Misc/Optional.h"
#include "Templates/UniquePtr.h"
#include <atomic>

namespace UE::StateStream::Private
{

/** A writer thread's bit per entity of a component (written, or modified), a word per value page, with a summary bit per word
 *  holding a set bit, so a walk visits the set words only. Plain stores: the owner thread sets bits, the close takes them once
 *  the owner is done (TakeSetWords). */
class FWriterPageMask
{
public:
	/** Whether the bit is set */
	FORCEINLINE bool IsBitSet(const int32 Index) const
	{
		const int32 WordIndex = Index >> WordShift;
		return WordIndex < BitWords.Num() && (BitWords.GetData()[WordIndex] & (1ull << (Index & (WordBits - 1)))) != 0;
	}

	/** Cover a word, for GetCoveredWord without a check */
	FORCEINLINE void CoverBitWord(const int32 WordIndex)
	{
		if (WordIndex >= BitWords.Num())
		{
			GrowBitWords(WordIndex);
		}
	}

	/** The covered word of a bit */
	FORCEINLINE uint64& GetCoveredWord(const int32 Index)
	{
		return BitWords.GetData()[Index >> WordShift];
	}

	/** Set a bit of a covered word, Word being its GetCoveredWord */
	FORCEINLINE void SetCoveredBit(uint64& Word, const int32 Index)
	{
		if (Word == 0)
		{
			const int32 WordIndex = Index >> WordShift;
			SummaryWords.GetData()[WordIndex >> WordShift] |= 1ull << (WordIndex & (WordBits - 1));
		}
		Word |= 1ull << (Index & (WordBits - 1));
	}

	/** Fetch a word ahead, when covered */
	FORCEINLINE void PrefetchBitWord(const int32 WordIndex) const
	{
		if (WordIndex < BitWords.Num())
		{
			FPlatformMisc::Prefetch(BitWords.GetData() + WordIndex);
		}
	}

	/** The owner's first write since TakeSetWords left it its bits: they are cleared, on the core that wrote them */
	FORCEINLINE void ClearTakenWords()
	{
		if (bHoldsTakenWords)
		{
			ClearSetWords();
		}
	}

	/** The words and their memory let go of: a component the writer stopped writing. Producer thread, the writer done. */
	void EmptyBitWords()
	{
		BitWords.Empty();
		SummaryWords.Empty();
		bHoldsTakenWords = false;
	}

	/** Bytes of the words and their summary */
	uint64 GetAllocatedSize() const
	{
		return BitWords.GetAllocatedSize() + SummaryWords.GetAllocatedSize();
	}

	/** The set words of Arrays ORed in word order. One array's words are cleared at once; several arrays' are read only where
	 *  their summary says, on workers given enough of them, and left to their owner (ClearTakenWords): another core wrote each.
	 *  The owners are done. OutNumSharedWords, when given: the words several arrays set. OutSharedBits, when given: per word
	 *  of OutWords, its bits several arrays set. */
	STATESTREAM_API static void TakeSetWords(TConstArrayView<FWriterPageMask*> Arrays, TArray<FIndexedBitWord>& OutWords, int32* OutNumSharedWords = nullptr,
		TArray<uint64>* OutSharedBits = nullptr);

private:
	/** Cover the word WordIndex */
	STATESTREAM_API void GrowBitWords(const int32 WordIndex);

	/** Clear the set words and their summary */
	STATESTREAM_API void ClearSetWords();

	/** The bits, a whole word of summary at a time */
	TArray<uint64> BitWords;

	/** A bit per word of BitWords holding a set bit */
	TArray<uint64> SummaryWords;

	/** TakeSetWords read the bits and left them for ClearTakenWords */
	bool bHoldsTakenWords = false;
};

/** One writer thread's memory of one component in the open tick: its overflow values, and the pointer blocks it made
 *  (see TProducerComponentState::FPageOverflowValues), in chunks reused from tick to tick. A block made from the writer's own memory takes no lock
 *  and no shared allocator: a component-wide pool would serialize every page's first overflow write. Untyped:
 *  TWriterPageValues holds the values. */
class FWriterPageValues
{
public:
	virtual ~FWriterPageValues() = default;

	/** Bytes of the chunks */
	virtual uint64 GetAllocatedSize() const = 0;

	/** The thread wrote nothing in the tick, its places taken since the last close: their memory let go */
	virtual void TrimIdleValues() = 0;
};

/** FWriterPageValues of one value type */
template<typename ValueType>
class TWriterPageValues final : public FWriterPageValues
{
public:
	/** NumValues places for values, one after the other, until the close: holding what they last held */
	FORCEINLINE ValueType* TakeOverflowValues(const int32 NumValues)
	{
		return OverflowValues.TakeArrayPlaces(NumValues);
	}

	/** NumPointers pointers of a page's pointer block, until the close */
	FORCEINLINE ValueType** TakePointerBlock(const int32 NumPointers)
	{
		return PointerBlocks.TakeArrayPlaces(NumPointers);
	}

	/** Every place taken by the close: the chunks kept for the next tick */
	void ResetPageValues()
	{
		OverflowValues.ResetArrayPlaces();
		PointerBlocks.ResetArrayPlaces();
		DroppedValue.Reset();
	}

	/** Where a single write that must be dropped goes (an index naming no entity): the write returns a reference, so this one
	 *  returns a value nobody reads, constructed afresh, destroyed by the next drop or the close */
	FORCEINLINE ValueType& TakeDroppedValue()
	{
		return DroppedValue.Emplace();
	}

	virtual uint64 GetAllocatedSize() const override
	{
		return OverflowValues.GetAllocatedSize() + PointerBlocks.GetAllocatedSize();
	}

	virtual void TrimIdleValues() override
	{
		OverflowValues.EmptyArrayPlaces();
		PointerBlocks.EmptyArrayPlaces();
	}

private:
	/** Values per chunk: about 64 KB, at least a page's */
	static constexpr int32 ChunkValues = FMath::Max<int32>(ValuePageSize, static_cast<int32>(65536 / sizeof(ValueType)));

	/** Pointers per chunk: 16 KB, room for 32 pages' blocks at least */
	static constexpr int32 ChunkPointers = 2048;

	TChunkedDataArray<ValueType, ChunkValues> OverflowValues;
	TChunkedDataArray<ValueType*, ChunkPointers> PointerBlocks;

	/** See TakeDroppedValue */
	TOptional<ValueType> DroppedValue;
};

/** One writer thread's data of one component in the open tick, so its writes take no lock and no atomic: the entities it
 *  wrote, and the values it wrote outside the views the tick writes in place (see TProducerComponentState::FPageOverflowValues), which the
 *  tick
 *  closing takes */
struct FWriterTickData
{
	explicit FWriterTickData(TUniquePtr<FWriterPageValues>&& InWriterValues);

	/** One bit per entity the thread wrote, a word per value page */
	FWriterPageMask WrittenBits;

	/** The overflow values written: a TWriterPageValues of the component's type */
	TUniquePtr<FWriterPageValues> WriterValues;

#if DO_CHECK
	/** One bit per entity the thread modified: a modify starts from the newest value of the thread's own writes only, so the
	 *  close reports an entity another thread wrote too (see TProducerComponentState::CheckModifiedValues) */
	FWriterPageMask ModifiedBits;
#endif

	/** Listed in its writer's WrittenTypes for the open tick */
	bool bIsListed = false;
};

/** One writer thread's writes in the open producer tick */
struct FTickThreadWriter
{
	/** Per component type id, created on the thread's first write of it: read by the producer thread without a lock */
	TPublishOnceTable<FWriterTickData, MaxTickComponentTypes> ComponentData;

	/** A bit per type id of the components written in the open tick */
	uint64 WrittenTypes[MaxTickComponentTypes / WordBits] = {};

	/** WrittenTypes of the last closed tick: a component not written again gives its values' memory back */
	uint64 PreviousTypes[MaxTickComponentTypes / WordBits] = {};

	/** The thread writing with them in the tick of TickIndex. Another thread may take them over in a later tick. */
	uint32 ThreadId = 0;

	/** The tick the thread writes in: read without the proxy's lock (see TEntityProducerProxy::FindWriterData) */
	std::atomic<uint32> TickIndex = 0;
};

/** A key unique to each producer proxy of any entity type, never 0: the writer cache tells the proxies apart by it */
STATESTREAM_API uint32 AllocateWriterKey();

/** This thread's writer cached for CacheKey (a proxy's writer key and its open tick), else null: a write finds its writer
 *  without the proxy's lock. One cache per thread for every proxy, defined in the module: a thread_local in the proxy template
 *  would be instanced per entity type and per module it inlines into. */
STATESTREAM_API FTickThreadWriter* FindCachedWriter(uint64 CacheKey);

/** Cache ThreadWriter for CacheKey as this thread's newest, evicting its oldest */
STATESTREAM_API void CacheThreadWriter(uint64 CacheKey, FTickThreadWriter* ThreadWriter);

/** Where a producer write records itself */
struct FComponentWriteContext
{
	/** The writing thread's writes in the open tick */
	FTickThreadWriter& ThreadWriter;

	/** The stream's entities: a write growing the component's pages checks its entity, the close checks those given a
	 *  first value. A value stays with its entity until the tick deleting it retires and the entity's index is freed. */
	const FChunkedBitArray& ValidEntities;

	/** The open tick */
	uint32 TickIndex = 0;
};

//~ FWriterTickData

inline FWriterTickData::FWriterTickData(TUniquePtr<FWriterPageValues>&& InWriterValues)
	: WriterValues(MoveTemp(InWriterValues))
{
}

} // namespace UE::StateStream::Private
