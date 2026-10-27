// Copyright Epic Games, Inc. All Rights Reserved.

#include "Skinning/SkinningCacheStorage.h"
#include "Algo/Sort.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphResources.h"
#include "RenderGraphUtils.h"
#include "RHICommandList.h"

namespace UE::SkinningCache
{
	template <typename BufferTraits>
	TStorage<BufferTraits>::TStorage(uint64 InReservedBytes, const TCHAR* InName, EBufferUsageFlags InAdditionalUsage)
		: Buffer(1, InName, bRoundsUpToPowerOfTwo)
		, ReservedBytes(FMath::Min(InReservedBytes, uint64(MAX_uint32) & ~uint64(Alignment - 1)))
	{
		Buffer.SetExtraUsage(InAdditionalUsage);
		Buffer.SetReservedSize(ReservedBytes);
	}

	template <typename BufferTraits>
	FBlock TStorage<BufferTraits>::AllocateBlock(FRHICommandListBase& RHICmdList, uint32 Size)
	{
		const int32 NumUnits = int32(FMath::DivideAndRoundUp(FMath::Max(Size, 1u), Alignment));
		const int32 FirstUnit = Allocator.Allocate(NumUnits);

		if ((uint64(FirstUnit) + uint64(NumUnits)) * Alignment > ReservedBytes)
		{
			// Consolidated so the freed tail span does not count as a hole for compaction.
			Allocator.Free(FirstUnit, NumUnits);
			Allocator.Consolidate();
			bAllocationFailed = true;
			return {};
		}

		return { .Offset = uint32(FirstUnit) * Alignment, .Size = uint32(NumUnits) * Alignment };
	}

	template <typename BufferTraits>
	void TStorage<BufferTraits>::FreeBlock(const FBlock& Block)
	{
		if (Block.IsValid())
		{
			Allocator.Free(int32(Block.Offset / Alignment), int32(Block.Size / Alignment));
		}
	}

	template <typename BufferTraits>
	bool TStorage<BufferTraits>::ShouldCompact()
	{
		constexpr double LowWatermark = 0.375;
		constexpr uint64 MinCommittedBytes = uint64(8) << 20;
		constexpr uint32 CompactionIntervalPlans = 60;

		Allocator.Consolidate();

		const uint64 CommittedBytes = uint64(Allocator.GetMaxSize()) * Alignment;
		const bool bMostlyHoles = CommittedBytes >= MinCommittedBytes && double(GetUsedBytes()) < double(CommittedBytes) * LowWatermark;
		const bool bFailedWithHoles = bAllocationFailed && Allocator.GetNumFreeSpans() > 0;

		NumPlansSinceCompaction += NumPlansSinceCompaction < CompactionIntervalPlans ? 1 : 0;
		if (NumPlansSinceCompaction < CompactionIntervalPlans)
		{
			return false;
		}

		// A failure counts until this decision point, whether or not it compacts.
		bAllocationFailed = false;
		if (bMostlyHoles || bFailedWithHoles)
		{
			NumPlansSinceCompaction = 0;
			return true;
		}
		return false;
	}

	template <typename BufferTraits>
	void TStorage<BufferTraits>::Update(FRDGBuilder& GraphBuilder, const TOptional<FRequiredSize>& RequiredSize)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(SkinningCache::UpdateStorage);

		const auto GetNeededWords = [this]()
		{
			Allocator.Consolidate();
			return GetNumNeededWords(GetAllocatedBytesEnd());
		};

		if (Buffer.IsReserved() && PooledBuffer)
		{
			Buffer.ResizeReservedBufferIfNeeded(GraphBuilder, GetNeededWords);
			return;
		}

		const int32 NumNeededWords = RequiredSize.IsSet() ? GetNumNeededWords(RequiredSize->GetNumBytes()) : GetNeededWords();
		Buffer.ResizeBufferIfNeeded(GraphBuilder, NumNeededWords);
		PooledBuffer = Buffer.GetPooledBuffer();
	}

	template <typename BufferTraits>
	TOptional<typename TStorage<BufferTraits>::FRequiredSize> TStorage<BufferTraits>::GetRequiredSize() const
	{
		if (Buffer.IsReserved())
		{
			return {};
		}

		ensureMsgf(!PooledBuffer || GetAllocatedBytesEnd() <= GetCommittedBytes(),
			TEXT("Skinning cache: %llu bytes are allocated in a %llu byte storage buffer."), GetAllocatedBytesEnd(), GetCommittedBytes());

		return FRequiredSize(GetAllocatedBytesEnd());
	}

	template <typename BufferTraits>
	int32 TStorage<BufferTraits>::GetNumNeededWords(uint64 NumAllocatedBytes) const
	{
		constexpr uint32 CommitGranularity = 1u << 20;
		constexpr uint64 ShrinkSlackBytes = uint64(4) << 20;

		uint64 NeededBytes = Align(FMath::Max(NumAllocatedBytes, uint64(CommitGranularity)), uint64(CommitGranularity));
		const uint64 CommittedBytes = GetCommittedBytes();
		if (NeededBytes < CommittedBytes && CommittedBytes - NeededBytes < ShrinkSlackBytes)
		{
			NeededBytes = CommittedBytes;
		}

		return int32(FMath::Min(NeededBytes, ReservedBytes) / sizeof(uint32));
	}

	template <typename BufferTraits>
	FRHIBuffer* TStorage<BufferTraits>::GetBuffer() const
	{
		return PooledBuffer ? PooledBuffer->GetRHI() : nullptr;
	}

	template <typename BufferTraits>
	FRDGBufferRef TStorage<BufferTraits>::Register(FRDGBuilder& GraphBuilder) const
	{
		return PooledBuffer ? GraphBuilder.RegisterExternalBuffer(PooledBuffer) : nullptr;
	}

	template <typename BufferTraits>
	uint64 TStorage<BufferTraits>::GetCommittedBytes() const
	{
		return PooledBuffer ? PooledBuffer->GetCommittedSize() : 0;
	}

	template class TStorage<UE::RendererPrivateUtils::Implementation::FByteAddressBufferTraits>;
	template class TStorage<FTypedWordBufferTraits>;

	void FSlotTable::SetNumSlots(uint32 NumSlots, IBlockSource& Source, FReleaseList& OutReleases)
	{
		for (uint32 Slot = NumSlots; Slot < GetNumSlots(); ++Slot)
		{
			if (Entries[Slot].IsActive())
			{
				OutReleases.AddBlock(Source, Entries[Slot].Block);
				--NumActive;
			}
		}

		Entries.SetNum(NumSlots);
	}

	void FSlotTable::ReleaseEntries(IBlockSource& Source, FReleaseList& OutReleases)
	{
		for (FEntry& Entry : Entries)
		{
			if (Entry.IsActive())
			{
				OutReleases.AddBlock(Source, Entry.Block);
				Entry = FEntry();
			}
		}

		NumActive = 0;
		ActivationBackoff = 0;
		NumPlansUntilActivation = 0;
	}

	bool FSlotTable::Validate(TArray<FString>& OutErrors) const
	{
		const int32 NumErrors = OutErrors.Num();
		TArray<FBlock> Blocks;
		for (int32 Slot = 0; Slot < Entries.Num(); ++Slot)
		{
			const FEntry& Entry = Entries[Slot];
			if (Entry.IsActive())
			{
				if (Entry.Block.Size < NumEntryBytes)
				{
					OutErrors.Add(FString::Printf(TEXT("slot %d has a block of %u bytes, entries need %u"), Slot, Entry.Block.Size, NumEntryBytes));
				}

				Blocks.Add(Entry.Block);
			}
		}

		if (uint32(Blocks.Num()) != NumActive)
		{
			OutErrors.Add(FString::Printf(TEXT("%d active slots, counter %u"), Blocks.Num(), NumActive));
		}

		Algo::SortBy(Blocks, &FBlock::Offset);
		for (int32 Index = 1; Index < Blocks.Num(); ++Index)
		{
			if (Blocks[Index - 1].Offset + Blocks[Index - 1].Size > Blocks[Index].Offset)
			{
				OutErrors.Add(FString::Printf(TEXT("blocks overlap at %u and %u"), Blocks[Index - 1].Offset, Blocks[Index].Offset));
			}
		}
		return OutErrors.Num() == NumErrors;
	}
}
