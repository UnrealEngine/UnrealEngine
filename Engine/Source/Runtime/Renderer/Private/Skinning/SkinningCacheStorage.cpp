// Copyright Epic Games, Inc. All Rights Reserved.

#include "Skinning/SkinningCacheStorage.h"
#include "Algo/Sort.h"
#include "RenderGraphResources.h"
#include "RenderGraphUtils.h"
#include "RHICommandList.h"

FSkinningCacheBlockAllocator::FSkinningCacheBlockAllocator(uint32 InPageSize, uint32 InPageIdleFrames)
	: PageSize(Align(FMath::Max(InPageSize, Alignment), Alignment))
	, PageIdleFrames(InPageIdleFrames)
{
}

int32 FSkinningCacheBlockAllocator::AddPage(uint32 Size, bool bDedicated)
{
	FPage Page;
	Page.Size = Size;
	Page.bDedicated = bDedicated;
	Page.FreeRanges.Add({ 0, Size });

	const int32 PageIndex = Pages.Add(MoveTemp(Page));
	NewPages.Add(PageIndex);
	PageBytes += Size;
	return PageIndex;
}

bool FSkinningCacheBlockAllocator::AllocateFromPage(FPage& Page, uint32 Size, uint32& OutOffset)
{
	for (int32 RangeIndex = 0; RangeIndex < Page.FreeRanges.Num(); ++RangeIndex)
	{
		FRange& Range = Page.FreeRanges[RangeIndex];

		if (Range.Size >= Size)
		{
			OutOffset = Range.Offset;
			Range.Offset += Size;
			Range.Size -= Size;

			if (Range.Size == 0)
			{
				Page.FreeRanges.RemoveAt(RangeIndex);
			}

			Page.UsedBytes += Size;
			Page.IdleFrames = 0;
			return true;
		}
	}

	return false;
}

FSkinningCacheBlock FSkinningCacheBlockAllocator::Allocate(uint32 Size)
{
	const uint32 AlignedSize = Align(FMath::Max(Size, 1u), Alignment);

	if (AlignedSize > PageSize)
	{
		return AllocateDedicated(Size);
	}

	FSkinningCacheBlock Block;
	Block.Size = AlignedSize;

	for (TSparseArray<FPage>::TIterator It(Pages); It; ++It)
	{
		if (!It->bDedicated && AllocateFromPage(*It, AlignedSize, Block.Offset))
		{
			Block.PageIndex = It.GetIndex();
			UsedBytes += AlignedSize;
			return Block;
		}
	}

	Block.PageIndex = AddPage(PageSize, false);
	verify(AllocateFromPage(Pages[Block.PageIndex], AlignedSize, Block.Offset));
	UsedBytes += AlignedSize;
	return Block;
}

FSkinningCacheBlock FSkinningCacheBlockAllocator::AllocateDedicated(uint32 Size)
{
	FSkinningCacheBlock Block;
	Block.Size = Align(FMath::Max(Size, 1u), Alignment);
	Block.PageIndex = AddPage(Block.Size, true);
	verify(AllocateFromPage(Pages[Block.PageIndex], Block.Size, Block.Offset));
	UsedBytes += Block.Size;
	return Block;
}

void FSkinningCacheBlockAllocator::Free(const FSkinningCacheBlock& Block)
{
	if (!Block.IsValid() || !ensure(Pages.IsValidIndex(Block.PageIndex)))
	{
		return;
	}

	FPage& Page = Pages[Block.PageIndex];
	check(Block.Offset + Block.Size <= Page.Size && Page.UsedBytes >= Block.Size);

	// Insert sorted, then merge with the neighbors.
	int32 InsertIndex = 0;
	while (InsertIndex < Page.FreeRanges.Num() && Page.FreeRanges[InsertIndex].Offset < Block.Offset)
	{
		++InsertIndex;
	}

	Page.FreeRanges.Insert({ Block.Offset, Block.Size }, InsertIndex);

	if (InsertIndex + 1 < Page.FreeRanges.Num() && Page.FreeRanges[InsertIndex].Offset + Page.FreeRanges[InsertIndex].Size == Page.FreeRanges[InsertIndex + 1].Offset)
	{
		Page.FreeRanges[InsertIndex].Size += Page.FreeRanges[InsertIndex + 1].Size;
		Page.FreeRanges.RemoveAt(InsertIndex + 1);
	}

	if (InsertIndex > 0 && Page.FreeRanges[InsertIndex - 1].Offset + Page.FreeRanges[InsertIndex - 1].Size == Page.FreeRanges[InsertIndex].Offset)
	{
		Page.FreeRanges[InsertIndex - 1].Size += Page.FreeRanges[InsertIndex].Size;
		Page.FreeRanges.RemoveAt(InsertIndex);
	}

	Page.UsedBytes -= Block.Size;
	UsedBytes -= Block.Size;
}

void FSkinningCacheBlockAllocator::ReleasePage(int32 PageIndex)
{
	check(Pages.IsValidIndex(PageIndex) && Pages[PageIndex].UsedBytes == 0);
	PageBytes -= Pages[PageIndex].Size;
	NewPages.Remove(PageIndex);
	Pages.RemoveAt(PageIndex);
}

void FSkinningCacheBlockAllocator::Tick(TArray<int32>& OutReleasedPages)
{
	for (TSparseArray<FPage>::TIterator It(Pages); It; ++It)
	{
		FPage& Page = *It;

		if (Page.UsedBytes > 0)
		{
			continue;
		}

		if (Page.bDedicated || ++Page.IdleFrames > PageIdleFrames)
		{
			OutReleasedPages.Add(It.GetIndex());
			NewPages.Remove(It.GetIndex());
			PageBytes -= Page.Size;
			It.RemoveCurrent();
		}
	}
}

void FSkinningCacheBlockAllocator::GetNewPages(TArray<int32>& OutNewPages)
{
	OutNewPages.Append(NewPages);
	NewPages.Reset();
}

bool FSkinningCacheBlockAllocator::Validate(TArray<FString>& OutErrors) const
{
	const int32 NumErrors = OutErrors.Num();
	uint64 TotalUsedBytes = 0;
	uint64 TotalPageBytes = 0;

	for (TSparseArray<FPage>::TConstIterator It(Pages); It; ++It)
	{
		const FPage& Page = *It;
		uint64 FreeBytes = 0;
		uint32 End = 0;

		for (int32 RangeIndex = 0; RangeIndex < Page.FreeRanges.Num(); ++RangeIndex)
		{
			const FRange& Range = Page.FreeRanges[RangeIndex];

			if (Range.Size == 0 || Range.Offset % Alignment != 0 || Range.Size % Alignment != 0 || uint64(Range.Offset) + Range.Size > Page.Size)
			{
				OutErrors.Add(FString::Printf(TEXT("page %d: invalid free range [%u, +%u)"), It.GetIndex(), Range.Offset, Range.Size));
			}

			if (RangeIndex > 0 && Range.Offset <= End)
			{
				OutErrors.Add(FString::Printf(TEXT("page %d: free range at %u overlaps or touches the previous one ending at %u"), It.GetIndex(), Range.Offset, End));
			}

			End = Range.Offset + Range.Size;
			FreeBytes += Range.Size;
		}

		if (FreeBytes + Page.UsedBytes != Page.Size)
		{
			OutErrors.Add(FString::Printf(TEXT("page %d: %llu free + %u used bytes != page size %u"), It.GetIndex(), FreeBytes, Page.UsedBytes, Page.Size));
		}

		TotalUsedBytes += Page.UsedBytes;
		TotalPageBytes += Page.Size;
	}

	if (TotalUsedBytes != UsedBytes || TotalPageBytes != PageBytes)
	{
		OutErrors.Add(FString::Printf(TEXT("byte totals: used %llu (pages %llu), page bytes %llu (pages %llu)"), UsedBytes, TotalUsedBytes, PageBytes, TotalPageBytes));
	}

	return OutErrors.Num() == NumErrors;
}

FSkinningCachePagedStorage::FSkinningCachePagedStorage(const TCHAR* InName, uint32 PageSize, uint32 PageIdleFrames)
	: Allocator(PageSize, PageIdleFrames)
	, Name(InName)
{
}

FSkinningCachePagedStorage::~FSkinningCachePagedStorage() = default;

FSkinningCacheBlock FSkinningCachePagedStorage::AllocateBlock(FRHICommandListBase& RHICmdList, uint32 Size)
{
	FSkinningCacheBlock Block = Allocator.Allocate(Size);
	CreatePageResources(RHICmdList);

	if (Block.IsValid() && !PageResources[Block.PageIndex].Buffer)
	{
		// Only a new page can lack its buffer; drop it so later blocks don't land in it.
		Allocator.Free(Block);
		Allocator.ReleasePage(Block.PageIndex);
		return {};
	}

	return Block;
}

void FSkinningCachePagedStorage::CreatePageResources(FRHICommandListBase& RHICmdList)
{
	ScratchPages.Reset();
	Allocator.GetNewPages(ScratchPages);

	for (int32 PageIndex : ScratchPages)
	{
		if (PageIndex >= PageResources.Num())
		{
			PageResources.SetNum(PageIndex + 1);
		}

		// Typed uint UAV for skinning; the buffer is also bound through raw views.
		FPageResources& Resources = PageResources[PageIndex];
		const uint32 NumWords = Allocator.GetPageSize(PageIndex) / sizeof(uint32);
		Resources.Buffer = AllocatePooledBuffer(FRDGBufferDesc::CreateBufferDesc(sizeof(uint32), NumWords), Name);

		if (Resources.Buffer)
		{
			Resources.UAV = RHICmdList.CreateUnorderedAccessView(Resources.Buffer->GetRHI(), FRHIViewDesc::CreateBufferUAV().SetType(FRHIViewDesc::EBufferType::Typed).SetFormat(PF_R32_UINT));
		}
	}
}

void FSkinningCachePagedStorage::FreeBlock(const FSkinningCacheBlock& Block)
{
	Allocator.Free(Block);
}

void FSkinningCachePagedStorage::Tick()
{
	ScratchPages.Reset();
	Allocator.Tick(ScratchPages);

	for (int32 PageIndex : ScratchPages)
	{
		PageResources[PageIndex] = {};
	}
}

FRHIBuffer* FSkinningCachePagedStorage::GetBuffer(int32 PageIndex) const
{
	return PageResources[PageIndex].Buffer->GetRHI();
}

FRHIUnorderedAccessView* FSkinningCachePagedStorage::GetUAV(int32 PageIndex) const
{
	return PageResources[PageIndex].UAV;
}

FRDGPooledBuffer* FSkinningCachePagedStorage::GetPooledBuffer(int32 PageIndex) const
{
	return PageResources[PageIndex].Buffer;
}

FSkinningCacheSlotTable::FSkinningCacheSlotTable(uint32 InBlockSize)
	: BlockSize(InBlockSize)
{
}

void FSkinningCacheSlotTable::ResizeArrays(uint32 NumSlots)
{
	Slots.SetNum(NumSlots);
	ActiveBits.SetNum(NumSlots, false);
	RequestedBits.SetNum(NumSlots, false);
}

void FSkinningCacheSlotTable::SetAllRequested()
{
	RequestedBits.SetRange(0, RequestedBits.Num(), true);
	ResetBackoffIfNothingMissing();
}

void FSkinningCacheSlotTable::ResetBackoffIfNothingMissing()
{
	const int32 NumWords = FBitSet::CalculateNumWords(RequestedBits.Num());

	for (int32 WordIndex = 0; WordIndex < NumWords; ++WordIndex)
	{
		if ((RequestedBits.GetData()[WordIndex] & ~ActiveBits.GetData()[WordIndex]) != 0)
		{
			return;
		}
	}

	ActivationBackoff = 0;
}

bool FSkinningCacheSlotTable::HasPendingSlotChanges() const
{
	return ActiveBits != RequestedBits;
}

void FSkinningCacheSlotTable::Deactivate(uint32 Slot, uint32 FrameNumber)
{
	FSlot& SlotData = Slots[Slot];
	RetiredPairs.Add({ SlotData.Block, SlotData.Payload, FrameNumber });
	RemovePageUse(SlotData.Block.PageIndex);
	ActiveBits[Slot] = false;
	--NumActiveSlots;
	SlotData = {};
}

void FSkinningCacheSlotTable::AddPageUse(int32 PageIndex)
{
	for (FPageUse& PageUse : PageUses)
	{
		if (PageUse.PageIndex == PageIndex)
		{
			++PageUse.NumBlocks;
			return;
		}
	}

	PageUses.Add({ PageIndex, 1 });
}

void FSkinningCacheSlotTable::RemovePageUse(int32 PageIndex)
{
	for (int32 UseIndex = 0; UseIndex < PageUses.Num(); ++UseIndex)
	{
		if (PageUses[UseIndex].PageIndex == PageIndex)
		{
			if (--PageUses[UseIndex].NumBlocks == 0)
			{
				PageUses.RemoveAtSwap(UseIndex);
			}
			return;
		}
	}

	checkNoEntry();
}

bool FSkinningCacheSlotTable::Validate(TArray<FString>& OutErrors) const
{
	if (ActiveBits.Num() != Slots.Num() || RequestedBits.Num() != Slots.Num())
	{
		OutErrors.Add(FString::Printf(TEXT("%d active / %d requested bits for %d slots"), ActiveBits.Num(), RequestedBits.Num(), Slots.Num()));
		return false;
	}

	const int32 NumErrors = OutErrors.Num();
	TMap<int32, uint32> PageBlocks;
	TArray<FSkinningCacheBlock> Blocks;
	uint32 NumActive = 0;

	for (int32 Slot = 0; Slot < Slots.Num(); ++Slot)
	{
		const FSlot& SlotData = Slots[Slot];

		if (!IsActive(uint32(Slot)))
		{
			if (SlotData.Block.IsValid() || SlotData.Payload != INDEX_NONE)
			{
				OutErrors.Add(FString::Printf(TEXT("inactive slot %d holds a block or payload"), Slot));
			}
			continue;
		}

		++NumActive;

		if (!SlotData.Block.IsValid() || SlotData.Block.Size < BlockSize || SlotData.Payload == INDEX_NONE)
		{
			OutErrors.Add(FString::Printf(TEXT("active slot %d has block (page %d, size %u of %u) and payload %d"), Slot, SlotData.Block.PageIndex, SlotData.Block.Size, BlockSize, SlotData.Payload));
			continue;
		}

		++PageBlocks.FindOrAdd(SlotData.Block.PageIndex);
		Blocks.Add(SlotData.Block);
	}

	for (const FRetiredPair& Pair : RetiredPairs)
	{
		if (!Pair.Block.IsValid() || Pair.Block.Size < BlockSize || Pair.Payload == INDEX_NONE)
		{
			OutErrors.Add(FString::Printf(TEXT("retired pair has block (page %d, size %u of %u) and payload %d"), Pair.Block.PageIndex, Pair.Block.Size, BlockSize, Pair.Payload));
		}
		Blocks.Add(Pair.Block);
	}

	if (NumActive != NumActiveSlots)
	{
		OutErrors.Add(FString::Printf(TEXT("%u active slots, counter %u"), NumActive, NumActiveSlots));
	}

	if (PageUses.Num() != PageBlocks.Num())
	{
		OutErrors.Add(FString::Printf(TEXT("%d page uses, blocks in %d pages"), PageUses.Num(), PageBlocks.Num()));
	}

	for (const FPageUse& PageUse : PageUses)
	{
		const uint32* NumBlocks = PageBlocks.Find(PageUse.PageIndex);

		if (!NumBlocks || *NumBlocks != PageUse.NumBlocks)
		{
			OutErrors.Add(FString::Printf(TEXT("page %d use count %u does not match its blocks"), PageUse.PageIndex, PageUse.NumBlocks));
		}
	}

	Algo::Sort(Blocks, [](const FSkinningCacheBlock& A, const FSkinningCacheBlock& B)
	{
		return A.PageIndex != B.PageIndex ? A.PageIndex < B.PageIndex : A.Offset < B.Offset;
	});

	for (int32 Index = 1; Index < Blocks.Num(); ++Index)
	{
		if (Blocks[Index - 1].PageIndex == Blocks[Index].PageIndex && Blocks[Index - 1].Offset + Blocks[Index - 1].Size > Blocks[Index].Offset)
		{
			OutErrors.Add(FString::Printf(TEXT("blocks overlap in page %d at %u and %u"), Blocks[Index].PageIndex, Blocks[Index - 1].Offset, Blocks[Index].Offset));
		}
	}

	return OutErrors.Num() == NumErrors;
}
