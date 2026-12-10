// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Skinning/SkinningCacheStorage.h"
#include "Algo/Sort.h"
#include "GpuTlsfAllocator.h"
#include "GpuTlsfCopyPass.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphResources.h"
#include "RenderGraphUtils.h"
#include "RHICommandList.h"
#include "RHIGlobals.h"
#include "SkinningCacheDefinitions.h"

namespace UE::SkinningCache
{
	template <typename BufferTraits>
	TStorage<BufferTraits>::TStorage(uint32 InAlignment, uint64 InReservedBytes, const TCHAR* InName, EBufferUsageFlags InAdditionalUsage)
		: Alignment(InAlignment)
		, Buffer(1, InName, bRoundsUpToPowerOfTwo)
	{
		check(FMath::IsPowerOfTwo(Alignment) && (Alignment % SKINNING_CACHE_ENTRY_ALIGNMENT_BYTES) == 0);
		Buffer.SetExtraUsage(InAdditionalUsage);

		// Pooled buffers round their size up to whole 64 KiB pages in 32 bits.
		constexpr uint64 MaxBufferBytes = uint64(MAX_uint32) & ~uint64((64 << 10) - 1);
		const uint64 RequestedBytes = FMath::Min(InReservedBytes, MaxBufferBytes);
		const uint64 BufferReservedBytes = Buffer.SetReservedSize(RequestedBytes);
		ReservedBytes = (BufferReservedBytes != 0) ? FMath::Min(RequestedBytes, BufferReservedBytes) : RequestedBytes;
	}

	template <typename BufferTraits>
	int32 TStorage<BufferTraits>::AllocateUnits(int32 NumUnits, uint64 MaxEndBytes)
	{
		const int32 FirstUnit = Allocator.Allocate(NumUnits);

		if ((uint64(FirstUnit) + uint64(NumUnits)) * Alignment <= MaxEndBytes)
		{
			return FirstUnit;
		}

		// Consolidated so the freed tail span does not count as a hole for compaction.
		Allocator.Free(FirstUnit, NumUnits);
		Allocator.Consolidate();
		return INDEX_NONE;
	}

	template <typename BufferTraits>
	FBlock TStorage<BufferTraits>::AllocateBlock(uint32 Size)
	{
		const int32 NumUnits = int32(FMath::DivideAndRoundUp(FMath::Max(Size, 1u), Alignment));
		const int32 FirstUnit = AllocateUnits(NumUnits, ReservedBytes);

		if (FirstUnit == INDEX_NONE)
		{
			bHasAllocationFailure = true;
			return {};
		}

		return { .Offset = uint32(FirstUnit) * Alignment, .Size = uint32(NumUnits) * Alignment };
	}

	template <typename BufferTraits>
	FBlock TStorage<BufferTraits>::AllocateCommittedBlock(uint32 Size, uint64 MaxEndBytes)
	{
		const int32 NumUnits = int32(FMath::DivideAndRoundUp(FMath::Max(Size, 1u), Alignment));
		const uint64 NumBytes = uint64(NumUnits) * Alignment;
		const uint64 MaxCommittedEndBytes = FMath::Min(MaxEndBytes, ReservedBytes);
		const int32 FirstUnit = (NumBytes <= MaxCommittedEndBytes) ? AllocateUnits(NumUnits, MaxCommittedEndBytes) : INDEX_NONE;

		if (FirstUnit == INDEX_NONE)
		{
			// Growing can't fit a block past the reservation, so it doesn't count toward the next required size.
			const bool bExceedsReservation = GetAllocatedBytesEnd() + NumBytes > ReservedBytes;
			NumOverflowBytes += bExceedsReservation ? 0 : NumBytes;
			bHasAllocationFailure |= bExceedsReservation;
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

		NumOverflowBytes = 0;
		Allocator.Consolidate();

		const uint64 CommittedBytes = uint64(Allocator.GetMaxSize()) * Alignment;
		const bool bMostlyHoles = CommittedBytes >= MinCommittedBytes && double(GetUsedBytes()) < double(CommittedBytes) * LowWatermark;
		const bool bFailedWithHoles = bHasAllocationFailure && Allocator.GetNumFreeSpans() > 0;

		NumPlansSinceCompaction += NumPlansSinceCompaction < CompactionIntervalPlans ? 1 : 0;
		if (NumPlansSinceCompaction < CompactionIntervalPlans)
		{
			return false;
		}

		// A failure counts until this decision point, whether or not it compacts.
		bHasAllocationFailure = false;
		if (bMostlyHoles || bFailedWithHoles)
		{
			NumPlansSinceCompaction = 0;
			return true;
		}
		return false;
	}

	template <typename BufferTraits>
	bool TStorage<BufferTraits>::ShouldRelocate()
	{
		return Buffer.IsReserved() && GetAllocatedBytesEnd() >= GetUsedBytes() + GetCommitGranularity();
	}

	template <typename BufferTraits>
	FBlock TStorage<BufferTraits>::AllocateBlockBelow(const FBlock& Block)
	{
		const int32 NumUnits = int32(Block.Size / Alignment);
		const int32 FirstUnit = Allocator.Allocate(NumUnits);
		const uint64 NewOffset = uint64(FirstUnit) * Alignment;

		// With consolidated free spans the allocator returns the lowest fitting one, and any free span below an allocated block ends at or before it.
		if (NewOffset >= Block.Offset)
		{
			Allocator.Free(FirstUnit, NumUnits);
			Allocator.Consolidate();
			return {};
		}

		return { .Offset = uint32(NewOffset), .Size = Block.Size };
	}

	template <typename BufferTraits>
	void TStorage<BufferTraits>::RelocateBlocksDown(TArrayView<FRelocatableBlock> Blocks, const FRelocationBudget& Budget, TArray<FBlockMove, SceneRenderingAllocator>& OutMoves, FReleaseList& OutReleases)
	{
		Allocator.Consolidate();

		Algo::Sort(Blocks, [](const FRelocatableBlock& A, const FRelocatableBlock& B)
		{
			return A.Block->Offset > B.Block->Offset;
		});

		uint32 NumAttempts = 0;
		uint64 NumCopiedBytes = 0;

		// No free span below fits a block this size, so larger blocks are skipped without an attempt.
		uint32 MinFailedSize = MAX_uint32;

		// A pass that runs out of attempts resumes below its last attempt, so blocks that cannot move never pin the ones below them.
		const uint32 ScanEndOffset = RelocationScanEndOffset;
		RelocationScanEndOffset = MAX_uint32;
		uint32 LastAttemptedOffset = MAX_uint32;

		for (const FRelocatableBlock& Item : Blocks)
		{
			if (NumAttempts >= Budget.MaxNumAttempts)
			{
				RelocationScanEndOffset = LastAttemptedOffset;
				break;
			}

			if (Item.Block->Offset >= ScanEndOffset)
			{
				continue;
			}

			if (Item.Block->Size >= MinFailedSize)
			{
				continue;
			}

			// A block larger than the byte budget can still be the first copy, so it is not pinned above the used bytes forever.
			const uint64 NumBlockCopyBytes = Item.bHasContents ? Item.Block->Size : 0;
			const bool bExceedsCopyBudget = (NumCopiedBytes > 0) && (NumCopiedBytes + NumBlockCopyBytes > Budget.MaxNumCopiedBytes);
			if (bExceedsCopyBudget)
			{
				continue;
			}

			++NumAttempts;
			LastAttemptedOffset = Item.Block->Offset;

			const FBlock NewBlock = AllocateBlockBelow(*Item.Block);
			if (!NewBlock.IsValid())
			{
				MinFailedSize = Item.Block->Size;
				continue;
			}

			if (Item.bHasContents)
			{
				OutMoves.Add({ .SourceOffset = Item.Block->Offset, .DestOffset = NewBlock.Offset, .NumBytes = NewBlock.Size });
				NumCopiedBytes += NumBlockCopyBytes;
			}

			OutReleases.AddBlock(*this, *Item.Block);
			*Item.Block = NewBlock;
		}
	}

	void AddBlockMovePass(FRDGBuilder& GraphBuilder, FRDGBufferRef Buffer, TConstArrayView<FBlockMove> Moves)
	{
		if (Moves.IsEmpty())
		{
			return;
		}

		TArray<FGpuTlsfCopyOp, SceneRenderingAllocator> CopyOps;
		CopyOps.Reserve(Moves.Num());

		for (const FBlockMove& Move : Moves)
		{
			CopyOps.Add({ .SrcOffset = Move.SourceOffset, .DstOffset = Move.DestOffset, .Size = Move.NumBytes });
		}

		AddGpuTlsfCopyPass(GraphBuilder, Buffer, CopyOps);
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

		if (Buffer.IsReserved())
		{
			if (!PooledBuffer)
			{
				Buffer.ResizeBufferIfNeeded(GraphBuilder, GetNeededWords());
				PooledBuffer = Buffer.GetPooledBuffer();
			}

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

		return FRequiredSize(GetAllocatedBytesEnd() + NumOverflowBytes, Alignment);
	}

	template <typename BufferTraits>
	int32 TStorage<BufferTraits>::GetNumNeededWords(uint64 NumAllocatedBytes) const
	{
		const bool bIsReserved = Buffer.IsReserved();
		const uint64 CommitGranularity = GetCommitGranularity();
		const uint64 ShrinkSlackBytes = bIsReserved ? 2 * CommitGranularity : (uint64(4) << 20);

		// Vertex views of the last entry may read less than one vertex past its end.
		constexpr uint64 TailBytes = SKINNING_CACHE_NUM_POSITION_BYTES;

		uint64 NeededBytes = Align(FMath::Max(NumAllocatedBytes + TailBytes, CommitGranularity), CommitGranularity);
		const uint64 CommittedBytes = GetCommittedBytes();
		if (NeededBytes < CommittedBytes && CommittedBytes - NeededBytes < ShrinkSlackBytes)
		{
			NeededBytes = CommittedBytes;
		}

		return int32(FMath::Min(NeededBytes, ReservedBytes) / sizeof(uint32));
	}

	template <typename BufferTraits>
	uint64 TStorage<BufferTraits>::GetCommitGranularity() const
	{
		return Buffer.IsReserved() ? 4 * uint64(GRHIGlobals.ReservedResources.TileSizeInBytes) : (uint64(1) << 20);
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

	template class TStorage<FRawWordBufferTraits>;

	void FSlotEntries::ReleaseEntry(FEntry& Entry, IBlockSource& Source, FReleaseList& OutReleases)
	{
		if (Entry.IsAllocated())
		{
			OutReleases.AddBlock(Source, Entry.Block);
			--NumAllocated;
			NumAllocatedWithPreviousPose -= Entry.HasPreviousPose() ? 1 : 0;
		}

		Entry = FEntry();
	}

	void FSlotEntries::AppendRelocatableBlocks(TArray<FRelocatableBlock, SceneRenderingAllocator>& OutBlocks)
	{
		for (FEntry& Entry : Entries)
		{
			if (Entry.IsAllocated())
			{
				OutBlocks.Add({ .Block = &Entry.Block, .bHasContents = Entry.bHasPose });
			}
		}
	}

	void FSlotEntries::SetNumSlots(uint32 NumSlots, IBlockSource& Source, FReleaseList& OutReleases)
	{
		for (uint32 Slot = NumSlots; Slot < GetNumSlots(); ++Slot)
		{
			ReleaseEntry(Entries[Slot], Source, OutReleases);
		}

		Entries.SetNum(NumSlots);
	}

	void FSlotEntries::ReleaseEntries(IBlockSource& Source, FReleaseList& OutReleases)
	{
		for (FEntry& Entry : Entries)
		{
			ReleaseEntry(Entry, Source, OutReleases);
		}

		NumBackoffPlans = 0;
		NumPlansUntilAllocation = 0;
	}

	bool FSlotEntries::Validate(TArray<FString>& OutErrors) const
	{
		const int32 NumErrors = OutErrors.Num();
		TArray<FBlock> Blocks;
		uint32 NumWithPreviousPose = 0;
		for (int32 Slot = 0; Slot < Entries.Num(); ++Slot)
		{
			const FEntry& Entry = Entries[Slot];
			if (Entry.IsAllocated() != (Entry.NumPoseHalves != 0))
			{
				OutErrors.Add(FString::Printf(TEXT("slot %d has %u pose halves and a block of %u bytes"), Slot, uint32(Entry.NumPoseHalves), Entry.Block.Size));
			}

			if (!Entry.IsAllocated())
			{
				continue;
			}

			const uint32 NumEntryBytes = Layout::GetNumEntryBytes(NumPoseBytes, Entry.NumPoseHalves);
			if (Entry.Block.Size < NumEntryBytes)
			{
				OutErrors.Add(FString::Printf(TEXT("slot %d has a block of %u bytes, its entry needs %u"), Slot, Entry.Block.Size, NumEntryBytes));
			}

			Blocks.Add(Entry.Block);
			NumWithPreviousPose += Entry.HasPreviousPose() ? 1 : 0;
		}

		if (uint32(Blocks.Num()) != NumAllocated || NumWithPreviousPose != NumAllocatedWithPreviousPose)
		{
			OutErrors.Add(FString::Printf(TEXT("%d allocated slots (%u with a previous pose), counters %u (%u)"), Blocks.Num(), NumWithPreviousPose, NumAllocated, NumAllocatedWithPreviousPose));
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
