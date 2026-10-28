// Copyright Epic Games, Inc. All Rights Reserved.

#include "GPUReshape/LibCommon/ArenaAllocator.h"
#include "Containers/Ticker.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CoreDelegates.h"

inline constexpr SIZE_T GBitcodeArenaPageBytes = GTransientPageBytes;
inline constexpr uint32 GBitcodeArenaBlockAlignment = 16;
inline constexpr int32 GTransientPagesPerMB = static_cast<int32>((1024 * 1024) / GTransientPageBytes);

static TAutoConsoleVariable<float> CVarTransientPagePoolTrimSeconds(
	TEXT("r.TransientPagePool.TrimSeconds"),
	0.25f,
	TEXT("Seconds between trims of the transient page pool"),
	ECVF_ReadOnly
);

static TAutoConsoleVariable<int32> CVarTransientPagePoolMaxMB(
	TEXT("r.TransientPagePool.MaxMB"),
	64,
	TEXT("Megabytes of free pages the transient page pool keeps at most"),
	ECVF_Default
);

static TAutoConsoleVariable<int32> CVarTransientPagePoolMinMB(
	TEXT("r.TransientPagePool.MinMB"),
	1,
	TEXT("Megabytes of free pages the transient page pool keeps when idle"),
	ECVF_Default
);

static std::atomic<FTransientPagePool*> GTransientPagePool{nullptr};

void FTransientPagePool::Startup()
{
	check(IsInGameThread() && !GTransientPagePool.load());
	GTransientPagePool.store(new FTransientPagePool());
}

void FTransientPagePool::Shutdown()
{
	check(IsInGameThread());

	// Pages handed out before this go straight back to the allocator
	delete GTransientPagePool.exchange(nullptr);
}

uint8* FTransientPagePool::Allocate()
{
	FTransientPagePool* Pool = GTransientPagePool.load(std::memory_order_acquire);
	return Pool ? Pool->AllocatePage() : static_cast<uint8*>(FMemory::Malloc(GTransientPageBytes, GBitcodeArenaBlockAlignment));
}

void FTransientPagePool::Free(uint8* Page)
{
	FTransientPagePool* Pool = GTransientPagePool.load(std::memory_order_acquire);
	if (Pool)
	{
		Pool->FreePage(Page);
	}
	else
	{
		FMemory::Free(Page);
	}
}

FTransientPagePool::FTransientPagePool()
{
	TickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FTransientPagePool::Tick), CVarTransientPagePoolTrimSeconds.GetValueOnAnyThread());
	TrimHandle = FCoreDelegates::GetMemoryTrimDelegate().AddRaw(this, &FTransientPagePool::TrimAll);
}

FTransientPagePool::~FTransientPagePool()
{
	FTSTicker::GetCoreTicker().RemoveTicker(TickHandle);
	FCoreDelegates::GetMemoryTrimDelegate().Remove(TrimHandle);
	TrimAll();
}

uint8* FTransientPagePool::AllocatePage()
{
	uint8* Page = static_cast<uint8*>(FreePages.Pop());
	if (Page)
	{
		FreeCount.fetch_sub(1, std::memory_order_relaxed);
	}
	else
	{
		Page = static_cast<uint8*>(FMemory::Malloc(GTransientPageBytes, GBitcodeArenaBlockAlignment));
	}

	// Track the interval peak
	const int32 Used = UsedCount.fetch_add(1, std::memory_order_relaxed) + 1;
	int32 Peak = PeakUsedCount.load(std::memory_order_relaxed);
	while (Used > Peak && !PeakUsedCount.compare_exchange_weak(Peak, Used, std::memory_order_relaxed))
	{
	}

	return Page;
}

void FTransientPagePool::FreePage(uint8* Page)
{
	UsedCount.fetch_sub(1, std::memory_order_relaxed);

	// Past the cap the page goes straight back
	if (FreeCount.load(std::memory_order_relaxed) >= CVarTransientPagePoolMaxMB.GetValueOnAnyThread() * GTransientPagesPerMB)
	{
		FMemory::Free(Page);
		return;
	}

	FreePages.Push(Page);
	FreeCount.fetch_add(1, std::memory_order_relaxed);
}

void FTransientPagePool::TrimAll()
{
	TrimTo(0);
}

bool FTransientPagePool::Tick(float DeltaTime)
{
	// Keep what the last interval needed, a finished burst goes back within a tick
	const int32 Used = UsedCount.load(std::memory_order_relaxed);
	const int32 Peak = PeakUsedCount.exchange(Used, std::memory_order_relaxed);
	const int32 Floor = CVarTransientPagePoolMinMB.GetValueOnAnyThread() * GTransientPagesPerMB;
	TrimTo(FMath::Max(FMath::Max(Peak, Floor) - Used, 0));

	return true;
}

void FTransientPagePool::TrimTo(int32 KeepPages)
{
	while (FreeCount.load(std::memory_order_relaxed) > KeepPages)
	{
		void* Page = FreePages.Pop();
		if (!Page)
		{
			break;
		}

		FreeCount.fetch_sub(1, std::memory_order_relaxed);
		FMemory::Free(Page);
	}
}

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

	// New block, a pooled page or a general allocation when larger than a page
	FBitcodeArenaBlock Block;
	if (Bytes + Alignment <= GBitcodeArenaPageBytes)
	{
		Block.Bytes = GBitcodeArenaPageBytes;
		Block.Data = FTransientPagePool::Allocate();
		Block.bPooled = true;
	}
	else
	{
		Block.Bytes = Bytes + Alignment;
		Block.Data = static_cast<uint8*>(FMemory::Malloc(Block.Bytes, GBitcodeArenaBlockAlignment));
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

	// Pooled pages for the whole scope, returned with it
	const int32 PageCount = static_cast<int32>(FMath::DivideAndRoundUp(Bytes, GBitcodeArenaPageBytes));
	Blocks.Reserve(Blocks.Num() + PageCount);
	for (int32 i = 0; i < PageCount; i++)
	{
		FBitcodeArenaBlock Block;
		Block.Bytes = GBitcodeArenaPageBytes;
		Block.Data = FTransientPagePool::Allocate();
		Block.bPooled = true;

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
	for (const FBitcodeArenaBlock& Block : Blocks)
	{
		if (Block.bPooled)
		{
			FTransientPagePool::Free(Block.Data);
		}
		else
		{
			FMemory::Free(Block.Data);
		}
	}

	Blocks.Reset();
	TotalBytes = 0;
}
