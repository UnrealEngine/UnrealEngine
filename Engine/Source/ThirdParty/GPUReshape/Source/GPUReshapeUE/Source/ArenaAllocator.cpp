// Copyright Epic Games, Inc. All Rights Reserved.

#include "GPUReshape/LibCommon/ArenaAllocator.h"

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
	for (const FBitcodeArenaBlock& Block : Blocks)
	{
		FMemory::Free(Block.Data);
	}
}

uint8* FBitcodeArena::AllocateSlow(SIZE_T Bytes, uint32 Alignment)
{
	check(MarkDepth > 0);

	constexpr SIZE_T BlockBytes = 64 * 1024;
	constexpr uint32 BlockAlignment = 16;
	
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

	// New block
	FBitcodeArenaBlock Block;
	Block.Bytes = FMath::Max(BlockBytes, Bytes + Alignment);
	Block.Data = static_cast<uint8*>(FMemory::Malloc(Block.Bytes, BlockAlignment));
	TotalBytes += Block.Bytes;
	Blocks.Insert(Block, BlockIndex + 1);

	return EnterBlock(BlockIndex + 1, Bytes, Alignment);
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

	// Nested mark
	if (MarkDepth > 0)
	{
		Rewind(Position);
		return;
	}

	// Outermost mark releases the whole scope and trims the retained blocks to the cap
	LastScopeBytes = GetUsedBytes();
	Rewind(FBitcodeArenaPosition());
	Trim();
}

void FBitcodeArena::Rewind(const FBitcodeArenaPosition& Position)
{
	BlockIndex = Position.BlockIndex;
	Top = Position.Top;
	BytesBeforeBlock = Position.BytesBeforeBlock;
	End = BlockIndex != INDEX_NONE ? Blocks[BlockIndex].Data + Blocks[BlockIndex].Bytes : nullptr;
}

void FBitcodeArena::Trim()
{
	constexpr SIZE_T RetainBytes = 1024 * 1024;

	while (TotalBytes > RetainBytes && Blocks.Num() > BlockIndex + 1)
	{
		const FBitcodeArenaBlock Block = Blocks.Pop(EAllowShrinking::No);
		FMemory::Free(Block.Data);
		TotalBytes -= Block.Bytes;
	}
}
