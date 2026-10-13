// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Containers/BitArray.h"
#include "Containers/SparseArray.h"
#include "RHIFwd.h"
#include "Templates/RefCounting.h"

class FRDGPooledBuffer;

/** A byte range of a skinning cache page. Offsets and sizes are multiples of FSkinningCacheBlockAllocator::Alignment. */
struct FSkinningCacheBlock
{
	int32 PageIndex = INDEX_NONE;
	uint32 Offset = 0;
	uint32 Size = 0;

	bool IsValid() const
	{
		return PageIndex != INDEX_NONE;
	}
};

/**
 * Vertex written by the cache skinning shader: the layout local vertex factory hit groups read from the hit group vertex buffer
 * (ELocalVertexFactoryFlags::TangentsInHitGroupVertexBuffer); tangents are packed by PackTangent in SkinningCache.usf.
 */
struct FSkinningCacheVertex
{
	FVector3f Position;
	uint32 PackedTangentX = 0;
	uint32 PackedTangentZ = 0;
};
static_assert(sizeof(FSkinningCacheVertex) == 20, "SkinningCache.usf and ray tracing segments assume 20 byte vertices.");

/** Hands out blocks; implemented by FSkinningCachePagedStorage (GPU pages) and by fakes in tests. */
class ISkinningCacheBlockSource
{
public:
	virtual ~ISkinningCacheBlockSource() = default;

	/** Creates any new page resources on RHICmdList. Returns an invalid block when no storage is available. */
	virtual FSkinningCacheBlock AllocateBlock(FRHICommandListBase& RHICmdList, uint32 Size) = 0;
	virtual void FreeBlock(const FSkinningCacheBlock& Block) = 0;
};

/**
 * CPU sub-allocator for fixed-size pages. Blocks are placed first fit; a new page is added when none fits and a block larger
 * than a page gets a dedicated page. Shared pages are released once they stayed empty for more than PageIdleFrames ticks,
 * empty dedicated pages on the next tick. Knows nothing about GPU resources, so it can be unit tested.
 */
class FSkinningCacheBlockAllocator
{
public:
	static constexpr uint32 Alignment = 16;

	FSkinningCacheBlockAllocator(uint32 InPageSize, uint32 InPageIdleFrames);

	FSkinningCacheBlock Allocate(uint32 Size);

	/** Places the block in its own page, sized to fit it. */
	FSkinningCacheBlock AllocateDedicated(uint32 Size);

	void Free(const FSkinningCacheBlock& Block);

	/** Removes an empty page right away, e.g. when its GPU resource could not be created. */
	void ReleasePage(int32 PageIndex);

	/** Releases pages that stayed empty long enough. */
	void Tick(TArray<int32>& OutReleasedPages);

	/** Pages created since the last call. */
	void GetNewPages(TArray<int32>& OutNewPages);

	uint32 GetPageSize(int32 PageIndex) const
	{
		return Pages[PageIndex].Size;
	}

	int32 GetNumPages() const
	{
		return Pages.Num();
	}

	uint64 GetPageBytes() const
	{
		return PageBytes;
	}

	uint64 GetUsedBytes() const
	{
		return UsedBytes;
	}

	/** Checks the free lists and byte counts of every page. Returns false and appends messages on inconsistencies. */
	bool Validate(TArray<FString>& OutErrors) const;

private:
	struct FRange
	{
		uint32 Offset = 0;
		uint32 Size = 0;
	};

	struct FPage
	{
		/** Sorted by offset, never adjacent (coalesced on free). */
		TArray<FRange> FreeRanges;
		uint32 Size = 0;
		uint32 UsedBytes = 0;
		uint32 IdleFrames = 0;
		bool bDedicated = false;
	};

	int32 AddPage(uint32 Size, bool bDedicated);
	static bool AllocateFromPage(FPage& Page, uint32 Size, uint32& OutOffset);

	TSparseArray<FPage> Pages;
	TArray<int32> NewPages;
	uint32 PageSize = 0;
	uint32 PageIdleFrames = 0;
	uint64 PageBytes = 0;
	uint64 UsedBytes = 0;
};

/** GPU pages behind an FSkinningCacheBlockAllocator: one persistent pooled buffer per page, never resized. */
class FSkinningCachePagedStorage final : public ISkinningCacheBlockSource
{
public:
	FSkinningCachePagedStorage(const TCHAR* InName, uint32 PageSize, uint32 PageIdleFrames);
	virtual ~FSkinningCachePagedStorage();

	//~ Begin ISkinningCacheBlockSource Interface
	virtual FSkinningCacheBlock AllocateBlock(FRHICommandListBase& RHICmdList, uint32 Size) override;
	virtual void FreeBlock(const FSkinningCacheBlock& Block) override;
	//~ End ISkinningCacheBlockSource Interface

	/** [Scene update] Releases pages that stayed empty long enough. */
	void Tick();

	FRHIBuffer* GetBuffer(int32 PageIndex) const;
	FRHIUnorderedAccessView* GetUAV(int32 PageIndex) const;
	FRDGPooledBuffer* GetPooledBuffer(int32 PageIndex) const;

	const FSkinningCacheBlockAllocator& GetAllocator() const
	{
		return Allocator;
	}

private:
	struct FPageResources
	{
		TRefCountPtr<FRDGPooledBuffer> Buffer;
		TRefCountPtr<FRHIUnorderedAccessView> UAV;
	};

	void CreatePageResources(FRHICommandListBase& RHICmdList);

	FSkinningCacheBlockAllocator Allocator;
	TArray<FPageResources> PageResources;
	TArray<int32> ScratchPages;
	const TCHAR* Name = nullptr;
};

/**
 * The blocks of one cache entry's slots (animation indices). ApplyRequested activates and deactivates slots to match the requested
 * set. Each active slot holds a block and a consumer payload (e.g. its BLAS) as a pair for life: deactivation retires the
 * pair for reuse by the next activation, and idle retired pairs are released. Failed activations retry with an exponential
 * backoff (up to MaxActivationBackoff frames) that only delays new allocations. Independent of GPU resources.
 */
class FSkinningCacheSlotTable
{
public:
	struct FSlot
	{
		FSkinningCacheBlock Block;
		int32 Payload = INDEX_NONE;
	};

	struct FRetiredPair
	{
		FSkinningCacheBlock Block;
		int32 Payload = INDEX_NONE;
		uint32 RetiredFrame = 0;
	};

	struct FPageUse
	{
		int32 PageIndex = INDEX_NONE;
		uint32 NumBlocks = 0;
	};

	static constexpr uint32 MaxActivationBackoff = 64;

	explicit FSkinningCacheSlotTable(uint32 InBlockSize);

	uint32 GetNumSlots() const
	{
		return uint32(Slots.Num());
	}

	uint32 GetBlockSize() const
	{
		return BlockSize;
	}

	uint32 GetNumActiveSlots() const
	{
		return NumActiveSlots;
	}

	bool IsActive(uint32 Slot) const
	{
		return ActiveBits[Slot];
	}

	const FSlot& GetSlot(uint32 Slot) const
	{
		return Slots[Slot];
	}

	/** One bit per slot. */
	const TBitArray<>& GetActiveBits() const
	{
		return ActiveBits;
	}

	/** Pages holding the active slots' blocks. */
	TConstArrayView<FPageUse> GetPageUses() const
	{
		return PageUses;
	}

	TConstArrayView<FRetiredPair> GetRetiredPairs() const
	{
		return RetiredPairs;
	}

	/** Slots past the new count are retired right away (OnDeactivated(Slot) for each); new slots are not requested until SetRequested. */
	template <typename OnDeactivatedType>
	void SetNumSlots(uint32 NumSlots, uint32 FrameNumber, OnDeactivatedType&& OnDeactivated);

	/** Copies the requested bits, one per slot; bits past the slot count are ignored and missing bits are not requested. */
	template <typename AllocatorType>
	void SetRequested(const TBitArray<AllocatorType>& Requested)
	{
		RequestedBits.SetRange(0, RequestedBits.Num(), false);
		RequestedBits.SetRangeFromRange(0, FMath::Min(Requested.Num(), RequestedBits.Num()), Requested.GetData());
		ResetBackoffIfNothingMissing();
	}

	/** Requests every slot. */
	void SetAllRequested();

	/** True while some slot's active state differs from its requested state. */
	bool HasPendingSlotChanges() const;

	/** Frames to wait after the last activation failure; zero while no requested slot is missing. */
	uint32 GetActivationBackoff() const
	{
		return ActivationBackoff;
	}

	/**
	 * Deactivates unrequested slots, then activates requested ones. An activation takes the most recently retired pair (payload reused)
	 * or, unless an earlier failure's backoff has not elapsed, allocates a block on RHICmdList and calls CreatePayload(Slot, Block) -> payload,
	 * INDEX_NONE on failure. Stops activating on the first failure and doubles the backoff. OnActivated(Slot, bReusedPayload) and
	 * OnDeactivated(Slot) are called for every change.
	 */
	template <typename CreatePayloadType, typename OnActivatedType, typename OnDeactivatedType>
	void ApplyRequested(FRHICommandListBase& RHICmdList, ISkinningCacheBlockSource& Source, uint32 FrameNumber, CreatePayloadType&& CreatePayload, OnActivatedType&& OnActivated, OnDeactivatedType&& OnDeactivated);

	/** Releases retired pairs older than IdleFrames (all of them with bReleaseAll), calling ReleasePayload for each. */
	template <typename ReleasePayloadType>
	void ReleaseRetired(ISkinningCacheBlockSource& Source, uint32 FrameNumber, uint32 IdleFrames, bool bReleaseAll, ReleasePayloadType&& ReleasePayload);

	/** Checks slot, bit, page use and retired pair consistency. Returns false and appends messages on inconsistencies. */
	bool Validate(TArray<FString>& OutErrors) const;

private:
	void AddPageUse(int32 PageIndex);
	void RemovePageUse(int32 PageIndex);
	void Deactivate(uint32 Slot, uint32 FrameNumber);
	void ResizeArrays(uint32 NumSlots);
	void ResetBackoffIfNothingMissing();

	TArray<FSlot> Slots;
	TBitArray<> ActiveBits;
	TBitArray<> RequestedBits;
	TArray<FPageUse> PageUses;

	// Oldest first; activations reuse the most recent.
	TArray<FRetiredPair> RetiredPairs;

	uint32 BlockSize = 0;
	uint32 NumActiveSlots = 0;
	uint32 ActivationBackoff = 0;
	uint32 NextActivationFrame = 0;
};

template <typename OnDeactivatedType>
void FSkinningCacheSlotTable::SetNumSlots(uint32 NumSlots, uint32 FrameNumber, OnDeactivatedType&& OnDeactivated)
{
	for (uint32 Slot = NumSlots; Slot < GetNumSlots(); ++Slot)
	{
		if (IsActive(Slot))
		{
			Deactivate(Slot, FrameNumber);
			OnDeactivated(Slot);
		}
	}

	ResizeArrays(NumSlots);
}

template <typename CreatePayloadType, typename OnActivatedType, typename OnDeactivatedType>
void FSkinningCacheSlotTable::ApplyRequested(FRHICommandListBase& RHICmdList, ISkinningCacheBlockSource& Source, uint32 FrameNumber, CreatePayloadType&& CreatePayload, OnActivatedType&& OnActivated, OnDeactivatedType&& OnDeactivated)
{
	// Word-wise scans; each word is copied before its bits change. Bits past the slot count are zero in both arrays.
	const int32 NumWords = FBitSet::CalculateNumWords(ActiveBits.Num());

	// Deactivations first, so their pairs can serve this pass's activations.
	for (int32 WordIndex = 0; WordIndex < NumWords; ++WordIndex)
	{
		uint32 Unrequested = ActiveBits.GetData()[WordIndex] & ~RequestedBits.GetData()[WordIndex];

		while (Unrequested != 0)
		{
			const uint32 Slot = uint32(WordIndex) * 32 + FMath::CountTrailingZeros(Unrequested);
			Unrequested &= Unrequested - 1;
			Deactivate(Slot, FrameNumber);
			OnDeactivated(Slot);
		}
	}

	// Signed difference so the comparison survives frame counter wrap-around.
	const bool bAllocationsDelayed = ActivationBackoff > 0 && int32(FrameNumber - NextActivationFrame) < 0;

	const auto OnActivationFailed = [this, FrameNumber]()
	{
		ActivationBackoff = FMath::Min(FMath::Max(ActivationBackoff * 2, 1u), MaxActivationBackoff);
		NextActivationFrame = FrameNumber + ActivationBackoff;
	};

	for (int32 WordIndex = 0; WordIndex < NumWords; ++WordIndex)
	{
		uint32 Missing = RequestedBits.GetData()[WordIndex] & ~ActiveBits.GetData()[WordIndex];

		while (Missing != 0)
		{
			const uint32 Slot = uint32(WordIndex) * 32 + FMath::CountTrailingZeros(Missing);
			Missing &= Missing - 1;

			FSlot& SlotData = Slots[Slot];
			bool bReused = false;

			if (!RetiredPairs.IsEmpty())
			{
				const FRetiredPair Pair = RetiredPairs.Pop(EAllowShrinking::No);
				SlotData.Block = Pair.Block;
				SlotData.Payload = Pair.Payload;
				bReused = true;
			}
			else if (bAllocationsDelayed)
			{
				return;
			}
			else
			{
				const FSkinningCacheBlock Block = Source.AllocateBlock(RHICmdList, BlockSize);

				if (!Block.IsValid())
				{
					OnActivationFailed();
					return;
				}

				const int32 Payload = CreatePayload(Slot, Block);

				if (Payload == INDEX_NONE)
				{
					Source.FreeBlock(Block);
					OnActivationFailed();
					return;
				}

				SlotData.Block = Block;
				SlotData.Payload = Payload;
			}

			ActiveBits[Slot] = true;
			++NumActiveSlots;
			AddPageUse(SlotData.Block.PageIndex);
			OnActivated(Slot, bReused);
		}
	}

	// Every requested slot is active.
	ActivationBackoff = 0;
}

template <typename ReleasePayloadType>
void FSkinningCacheSlotTable::ReleaseRetired(ISkinningCacheBlockSource& Source, uint32 FrameNumber, uint32 IdleFrames, bool bReleaseAll, ReleasePayloadType&& ReleasePayload)
{
	int32 NumReleased = 0;

	for (; NumReleased < RetiredPairs.Num(); ++NumReleased)
	{
		const FRetiredPair& Pair = RetiredPairs[NumReleased];

		if (!bReleaseAll && FrameNumber - Pair.RetiredFrame <= IdleFrames)
		{
			break;
		}

		ReleasePayload(Pair.Payload);
		Source.FreeBlock(Pair.Block);
	}

	RetiredPairs.RemoveAt(0, NumReleased, EAllowShrinking::No);
}
