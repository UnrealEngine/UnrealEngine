// Copyright Epic Games, Inc. All Rights Reserved.

#include "GPUReshape/LibCommon/ArenaAllocator.h"
#include "Misc/MemStack.h"

inline constexpr SIZE_T GBitcodeArenaPageBytes = FPageAllocator::PageSize;
inline constexpr uint32 GBitcodeArenaBlockAlignment = 16;

static bool BlockFits(const FBitcodeArenaBlock& Block, SIZE_T Bytes, uint32 Alignment)
{
	const uint8* Aligned = Align(Block.Data, Alignment);
	return Bytes <= static_cast<SIZE_T>(Block.Data + Block.Bytes - Aligned);
}

FBitcodeArena& FBitcodeArena::Get()
{
	static thread_local FBitcodeArena Arena;
	return Arena;
}

FBitcodeArena::~FBitcodeArena()
{
	ReleaseBlocks();
}

uint8* FBitcodeArena::AllocateSlow(SIZE_T Bytes, uint32 Alignment)
{
	check(MarkDepth > 0);

	// A later block of the scope may already fit
	for (int32 i = BlockIndex + 1; i < Blocks.Num(); i++)
	{
		if (BlockFits(Blocks[i], Bytes, Alignment))
		{
			if (i != BlockIndex + 1)
			{
				const FBitcodeArenaBlock Block = Blocks[i];
				Blocks.RemoveAt(i, EAllowShrinking::No);
				Blocks.Insert(Block, BlockIndex + 1);
			}

			return EnterBlock(BlockIndex + 1, Bytes, Alignment);
		}
	}

	// New block, a page from the engine pool or a general allocation when larger than a page
	FBitcodeArenaBlock Block;
	if (Bytes + Alignment <= GBitcodeArenaPageBytes)
	{
		Block.Bytes = GBitcodeArenaPageBytes;
		Block.Data = static_cast<uint8*>(FPageAllocator::Get().Alloc(GBitcodeArenaBlockAlignment));
		Block.bPage = true;
	}
	else
	{
		Block.Bytes = Bytes + Alignment;
		Block.Data = static_cast<uint8*>(FMemory::Malloc(Block.Bytes, GBitcodeArenaBlockAlignment));
		Block.bPage = false;
	}

	TotalBytes += Block.Bytes;
	Blocks.Insert(Block, BlockIndex + 1);

	return EnterBlock(BlockIndex + 1, Bytes, Alignment);
}

void FBitcodeArena::Reserve(SIZE_T Bytes)
{
	check(MarkDepth > 0);

	// A page covers it anyway
	if (Bytes <= GBitcodeArenaPageBytes)
	{
		return;
	}

	// Pool pages for the whole scope, they stay committed between uses
	const int32 PageCount = static_cast<int32>(FMath::DivideAndRoundUp(Bytes, GBitcodeArenaPageBytes));
	Blocks.Reserve(Blocks.Num() + PageCount);
	for (int32 i = 0; i < PageCount; i++)
	{
		FBitcodeArenaBlock Block;
		Block.Bytes = GBitcodeArenaPageBytes;
		Block.Data = static_cast<uint8*>(FPageAllocator::Get().Alloc(GBitcodeArenaBlockAlignment));
		Block.bPage = true;

		TotalBytes += Block.Bytes;
		Blocks.Insert(Block, BlockIndex + 1 + i);
	}

	EnterBlock(BlockIndex + 1, 0, GBitcodeArenaBlockAlignment);
}

uint8* FBitcodeArena::EnterBlock(int32 Index, SIZE_T Bytes, uint32 Alignment)
{
	if (BlockIndex != INDEX_NONE)
	{
		BytesBeforeBlock += Blocks[BlockIndex].Bytes;
	}

	const FBitcodeArenaBlock& Block = Blocks[Index];
	uint8* Aligned = Align(Block.Data, Alignment);
	BlockIndex = Index;
	Top = Aligned + Bytes;
	End = Block.Data + Block.Bytes;
	return Aligned;
}

void FBitcodeArena::Pop(const FBitcodeArenaPosition& Position)
{
	check(MarkDepth > 0);
	MarkDepth--;

	// Usage only drops at a pop, so the scope peak is the highest value seen at its pops
	const SIZE_T ScopePeak = FMath::Max(PeakUsedBytes, GetUsedBytes());
	LastScopePeakBytes = ScopePeak - Position.UsedBytes;
	PeakUsedBytes = FMath::Max(Position.PeakUsedBytes, ScopePeak);

	// Nested mark
	if (MarkDepth > 0)
	{
		Rewind(Position);
		return;
	}

	// Outermost mark returns every block, nothing stays on the thread
	checkSlow(Position.BlockIndex == INDEX_NONE && Position.Top == nullptr);
	LastScopeBytes = GetUsedBytes();
	Rewind(FBitcodeArenaPosition());
	ReleaseBlocks();
	PeakUsedBytes = 0;
	checkSlow(TotalBytes == 0 && GetUsedBytes() == 0);
}

void FBitcodeArena::Rewind(const FBitcodeArenaPosition& Position)
{
	BlockIndex = Position.BlockIndex;
	Top = Position.Top;
	BytesBeforeBlock = Position.BytesBeforeBlock;
	End = BlockIndex != INDEX_NONE ? Blocks[BlockIndex].Data + Blocks[BlockIndex].Bytes : nullptr;
}

void FBitcodeArena::ReleaseBlocks()
{
	// Pages go back to the pool, the rest to the allocator
	for (const FBitcodeArenaBlock& Block : Blocks)
	{
		if (Block.bPage)
		{
			FPageAllocator::Get().Free(Block.Data);
		}
		else
		{
			FMemory::Free(Block.Data);
		}
	}

	Blocks.Reset();
	TotalBytes = 0;
}
