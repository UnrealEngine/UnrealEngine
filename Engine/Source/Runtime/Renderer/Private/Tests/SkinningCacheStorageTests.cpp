// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Math/RandomStream.h"
#include "Misc/AutomationTest.h"
#include "RHICommandList.h"
#include "SceneRenderingAllocator.h"
#include "Skinning/SkinningCacheStorage.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningCacheStorageAllocationTest,
	"System.Renderer.SkinningCache.StorageAllocation",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningCacheStorageAllocationTest::RunTest(const FString& Parameters)
{
	// Never records commands; allocation is CPU only.
	FRHICommandList RHICmdList;
	UE::SkinningCache::FStorage Storage(1024);

	constexpr uint32 Alignment = UE::SkinningCache::FStorage::Alignment;

	const UE::SkinningCache::FBlock A = Storage.AllocateBlock(RHICmdList, 100);
	const UE::SkinningCache::FBlock B = Storage.AllocateBlock(RHICmdList, 20);
	TestTrue(TEXT("Blocks are aligned and rounded up"), A.IsValid() && B.IsValid() && A.Offset % Alignment == 0 && B.Offset % Alignment == 0 && A.Size == Align(100u, Alignment) && B.Size == Align(20u, Alignment));
	TestTrue(TEXT("Blocks do not overlap"), A.Offset + A.Size <= B.Offset || B.Offset + B.Size <= A.Offset);
	TestEqual(TEXT("Used bytes"), Storage.GetUsedBytes(), uint64(Align(100u, Alignment) + Align(20u, Alignment)));

	Storage.FreeBlock(A);
	const UE::SkinningCache::FBlock C = Storage.AllocateBlock(RHICmdList, 64);
	TestEqual(TEXT("A freed range is reused"), C.Offset, A.Offset);

	const UE::SkinningCache::FBlock TooLarge = Storage.AllocateBlock(RHICmdList, 1024);
	TestFalse(TEXT("Blocks beyond the reservation fail"), TooLarge.IsValid());
	TestEqual(TEXT("A failed allocation leaves the used bytes"), Storage.GetUsedBytes(), uint64(Align(20u, Alignment) + Align(64u, Alignment)));

	Storage.FreeBlock(B);
	Storage.FreeBlock(C);
	Storage.FreeBlock({});
	TestEqual(TEXT("Everything freed"), Storage.GetUsedBytes(), uint64(0));
	TestTrue(TEXT("The whole reservation fits once empty"), Storage.AllocateBlock(RHICmdList, 1024).IsValid());

	{
		UE::SkinningCache::FStorage FullStorage;
		const uint32 MaxBlockBytes = MAX_uint32 & ~(Alignment - 1);
		const UE::SkinningCache::FBlock LastPageBlock = FullStorage.AllocateBlock(RHICmdList, MaxBlockBytes);
		TestEqual(TEXT("A stable buffer only allocates within its whole reserved pages"), LastPageBlock.IsValid(), !FullStorage.HasStableBuffer());

		FullStorage.FreeBlock(LastPageBlock);
		const uint32 WholePagesBytes = uint32((uint64(1) << 32) - (64 << 10));
		TestTrue(TEXT("The whole reserved pages fit"), FullStorage.AllocateBlock(RHICmdList, WholePagesBytes).IsValid());
	}

	RHICmdList.FinishRecording();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningCacheStorageRequiredSizeTest,
	"System.Renderer.SkinningCache.StorageRequiredSize",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningCacheStorageRequiredSizeTest::RunTest(const FString& Parameters)
{
	FRHICommandList RHICmdList;
	UE::SkinningCache::FStorage Storage(64 << 20);
	TArray<UE::SkinningCache::FBlock> LiveBlocks;
	FRandomStream Random(1234);
	bool bEndHolds = true;

	for (int32 Round = 0; Round < 200; ++Round)
	{
		// Selection: the allocator end before the plan releases, compacts and allocates.
		UE::SkinningCache::FStorage::FRequiredSize RequiredSize(Storage.GetAllocatedBytesEnd());

		for (int32 BlockIndex = LiveBlocks.Num() - 1; BlockIndex >= 0; --BlockIndex)
		{
			if (Random.FRand() < 0.3f)
			{
				Storage.FreeBlock(LiveBlocks[BlockIndex]);
				LiveBlocks.RemoveAtSwap(BlockIndex);
			}
		}

		const bool bCompacts = (Random.FRand() < 0.1f);
		if (bCompacts)
		{
			TArray<uint32> Sizes;
			for (const UE::SkinningCache::FBlock& Block : LiveBlocks)
			{
				Sizes.Add(Block.Size);
				Storage.FreeBlock(Block);
			}

			LiveBlocks.Reset();
			for (const uint32 Size : Sizes)
			{
				LiveBlocks.Add(Storage.AllocateBlock(RHICmdList, Size));
			}
		}

		const int32 NumNewBlocks = Random.RandRange(0, 8);

		for (int32 NewIndex = 0; NewIndex < NumNewBlocks; ++NewIndex)
		{
			const uint32 Size = uint32(Random.RandRange(1, 64 << 10));
			LiveBlocks.Add(Storage.AllocateBlock(RHICmdList, Size));
			RequiredSize.AddBlocks(1, Size);
		}

		bEndHolds &= (Storage.GetAllocatedBytesEnd() <= RequiredSize.GetNumBytes());
	}

	TestTrue(TEXT("The allocator end never passes the end before the plan plus the new blocks"), bEndHolds);

	RHICmdList.FinishRecording();
	return true;
}

namespace UE::SkinningCacheStorageTests
{
	/** A block source over a CPU allocator, optionally limited to a number of live blocks. */
	class FFakeBlockSource final : public UE::SkinningCache::IBlockSource
	{
	public:
		explicit FFakeBlockSource(int32 InMaxBlocks)
			: Storage(1 << 20)
			, MaxBlocks(InMaxBlocks)
		{
		}

		virtual UE::SkinningCache::FBlock AllocateBlock(FRHICommandListBase& RHICmdList, uint32 Size) override
		{
			++NumAllocateCalls;
			if (NumBlocks >= MaxBlocks)
			{
				return {};
			}
			++NumBlocks;
			return Storage.AllocateBlock(RHICmdList, Size);
		}

		virtual void FreeBlock(const UE::SkinningCache::FBlock& Block) override
		{
			--NumBlocks;
			Storage.FreeBlock(Block);
		}

		UE::SkinningCache::FStorage Storage;
		int32 MaxBlocks = 0;
		int32 NumBlocks = 0;
		int32 NumAllocateCalls = 0;
	};

	static TBitArray<SceneRenderingBitArrayAllocator> MakeRequested(uint32 NumSlots, std::initializer_list<uint32> Slots)
	{
		TBitArray<SceneRenderingBitArrayAllocator> Requested(false, int32(NumSlots));
		for (uint32 Slot : Slots)
		{
			Requested[Slot] = true;
		}
		return Requested;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningActiveSlotsTest,
	"System.Renderer.SkinningCache.ActiveSlots",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningActiveSlotsTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinningCacheStorageTests;

	// Never records commands; the fake block source ignores it.
	FRHICommandList RHICmdList;
	FFakeBlockSource Source(64);
	UE::SkinningCache::FReleaseList Releases;
	UE::SkinningCache::FSlotEntries Entries(32);
	Entries.SetNumSlots(40, Source, Releases);
	const TBitArray<SceneRenderingBitArrayAllocator> NoRayTraceSlots;

	// Requested sets arrive as per-frame bits with a different allocator.
	Entries.ResizeEntries(RHICmdList, MakeRequested(40, { 1, 5, 33 }), NoRayTraceSlots, Source, Releases);
	TestTrue(TEXT("Requested slots activate"), Entries[1].IsAllocated() && Entries[5].IsAllocated() && Entries[33].IsAllocated() && !Entries[0].IsAllocated());
	TestTrue(TEXT("Activated slots own a block of the entry size"), Entries[5].IsAllocated() && Entries[5].Block.Size >= 64 && !Entries[5].bWasSkinnedLastPlan);
	TestEqual(TEXT("Active count"), Entries.GetNumAllocated(), 3u);

	Entries[1].bWasSkinnedLastPlan = true;
	Entries.ResizeEntries(RHICmdList, MakeRequested(40, { 1, 6 }), NoRayTraceSlots, Source, Releases);
	TestTrue(TEXT("The new slot activates unskinned"), Entries[6].IsAllocated() && !Entries[6].bWasSkinnedLastPlan);
	TestTrue(TEXT("A slot that stays keeps its state"), Entries[1].IsAllocated() && Entries[1].bWasSkinnedLastPlan);
	TestTrue(TEXT("Unrequested slots deactivate"), !Entries[5].IsAllocated() && !Entries[33].IsAllocated());
	TestEqual(TEXT("Their blocks go to the release list"), Releases.Blocks.Num(), 2);
	TestEqual(TEXT("Released blocks stay allocated until the next plan returns them"), Source.NumBlocks, 4);

	Releases.ReleaseBlocks();
	TestEqual(TEXT("Returned blocks go back to the source"), Source.NumBlocks, 2);

	Entries.SetNumSlots(4, Source, Releases);
	TestTrue(TEXT("Shrinking releases the slots past the end"), Entries.GetNumSlots() == 4 && Entries.GetNumAllocated() == 1 && Releases.Blocks.Num() == 1);
	Releases.ReleaseBlocks();

	TArray<FString> Errors;
	TestTrue(TEXT("The entries validate"), Entries.Validate(Errors));
	for (const FString& Error : Errors)
	{
		AddError(Error);
	}
	RHICmdList.FinishRecording();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningCacheSlotEntriesTest,
	"System.Renderer.SkinningCache.SlotEntries",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningCacheSlotEntriesTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinningCacheStorageTests;

	FRHICommandList RHICmdList;
	FFakeBlockSource Source(2);
	UE::SkinningCache::FReleaseList Releases;
	UE::SkinningCache::FSlotEntries Entries(16);
	Entries.SetNumSlots(8, Source, Releases);
	const TBitArray<SceneRenderingBitArrayAllocator> NoRayTraceSlots;
	// Allocation failure: the slots that fit activate, the rest wait out a backoff counted in plans without allocating.
	UE::SkinningCache::FSlotEntries::FResizeResult Resize = Entries.ResizeEntries(RHICmdList, MakeRequested(8, { 0, 1, 2, 3 }), NoRayTraceSlots, Source, Releases);
	TestTrue(TEXT("Slots that fit activate"), Entries.GetNumAllocated() == 2 && Resize.bHasMissingAllocations);
	const int32 CallsAfterFailure = Source.NumAllocateCalls;
	Resize = Entries.ResizeEntries(RHICmdList, MakeRequested(8, { 0, 1, 2, 3 }), NoRayTraceSlots, Source, Releases);
	TestTrue(TEXT("The backoff skips allocations for a plan"), Entries.GetNumAllocated() == 2 && Resize.bHasMissingAllocations && Source.NumAllocateCalls == CallsAfterFailure);

	// Freed blocks come back with the next plan's reclaim; the waiting slots then activate.
	Resize = Entries.ResizeEntries(RHICmdList, MakeRequested(8, { 2, 3 }), NoRayTraceSlots, Source, Releases);
	TestEqual(TEXT("Deactivated slots wait in the release list"), Releases.Blocks.Num(), 2);
	Releases.ReleaseBlocks();
	for (int32 Plan = 0; Plan < int32(UE::SkinningCache::FSlotEntries::MaxNumBackoffPlans) + 1 && Resize.bHasMissingAllocations; ++Plan)
	{
		Resize = Entries.ResizeEntries(RHICmdList, MakeRequested(8, { 2, 3 }), NoRayTraceSlots, Source, Releases);
	}
	TestTrue(TEXT("Waiting slots activate once blocks are free"), Entries[2].IsAllocated() && Entries[3].IsAllocated() && !Resize.bHasMissingAllocations && Entries.GetNumAllocated() == 2);

	TArray<FString> Errors;
	TestTrue(TEXT("The entries validate"), Entries.Validate(Errors));
	for (const FString& Error : Errors)
	{
		AddError(Error);
	}
	Entries.SetNumSlots(0, Source, Releases);
	Releases.ReleaseBlocks();
	TestEqual(TEXT("Everything returned"), Source.NumBlocks, 0);
	RHICmdList.FinishRecording();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningCacheEntryHalvesTest,
	"System.Renderer.SkinningCache.EntryHalves",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningCacheEntryHalvesTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinningCacheStorageTests;
	using namespace UE::SkinningCache;

	// Raster slot x ray trace slot: raster entries keep the previous pose, entries only ray traced hold the current pose.
	for (uint32 Cell = 0; Cell < 4; ++Cell)
	{
		const bool bIsRasterSlot = (Cell & 1) != 0;
		const bool bIsRayTraceSlot = (Cell & 2) != 0;
		const uint8 Expected = bIsRasterSlot ? Layout::NumRasterPoseHalves : (bIsRayTraceSlot ? Layout::NumRayTracingPoseHalves : 0);
		TestEqual(FString::Printf(TEXT("Halves (raster %d, ray traced %d)"), bIsRasterSlot, bIsRayTraceSlot), Layout::SelectNumPoseHalves(bIsRasterSlot, bIsRayTraceSlot), Expected);
	}

	FRHICommandList RHICmdList;
	FFakeBlockSource Source(3);
	FReleaseList Releases;
	FSlotEntries Entries(64);
	Entries.SetNumSlots(2, Source, Releases);

	Entries.ResizeEntries(RHICmdList, MakeRequested(2, { 0 }), MakeRequested(2, { 0, 1 }), Source, Releases);
	TestTrue(TEXT("A raster slot holds two poses"), Entries[0].HasPreviousPose() && Entries[0].Block.Size >= 128);
	TestTrue(TEXT("A ray traced slot holds one pose"), Entries[1].IsAllocated() && !Entries[1].HasPreviousPose() && Entries[1].Block.Size >= 64 && Entries[1].Block.Size < 128);
	TestTrue(TEXT("Counters"), Entries.GetNumAllocated() == 2 && Entries.GetNumAllocatedWithPreviousPose() == 1);

	// Changing the halves moves the entry to a new block and restarts its history; the old block frees next plan.
	Entries[0].bHasPose = true;
	Entries[0].CurrentPoseHalf = 1;
	const FBlock RasterBlock = Entries[0].Block;
	Entries.ResizeEntries(RHICmdList, MakeRequested(2, {}), MakeRequested(2, { 0, 1 }), Source, Releases);
	TestTrue(TEXT("Leaving raster shrinks right away"), Entries[0].IsAllocated() && !Entries[0].HasPreviousPose() && Entries[0].Block.Offset != RasterBlock.Offset);
	TestTrue(TEXT("The moved entry restarts"), !Entries[0].bHasPose && Entries[0].CurrentPoseHalf == 0);
	TestTrue(TEXT("The old block waits in the release list"), Releases.Blocks.Num() == 1 && Releases.Blocks[0].Block.Offset == RasterBlock.Offset);
	TestTrue(TEXT("Counters after the shrink"), Entries.GetNumAllocated() == 2 && Entries.GetNumAllocatedWithPreviousPose() == 0);

	// Three live blocks fill the source: a failed resize keeps the old entry.
	const FBlock RayTraceBlock = Entries[1].Block;
	FSlotEntries::FResizeResult Resize = Entries.ResizeEntries(RHICmdList, MakeRequested(2, { 1 }), MakeRequested(2, { 0, 1 }), Source, Releases);
	TestTrue(TEXT("A failed resize keeps the old entry"), Entries[1].Block.Offset == RayTraceBlock.Offset && !Entries[1].HasPreviousPose() && Resize.bHasMissingAllocations);
	TestTrue(TEXT("A failed raster slot is a missing raster entry"), Resize.bHasMissingRasterEntries);

	Releases.ReleaseBlocks();
	for (int32 Plan = 0; Plan < int32(FSlotEntries::MaxNumBackoffPlans) + 1 && Resize.bHasMissingAllocations; ++Plan)
	{
		Resize = Entries.ResizeEntries(RHICmdList, MakeRequested(2, { 1 }), MakeRequested(2, { 0, 1 }), Source, Releases);
	}
	TestTrue(TEXT("Joining raster grows once blocks are free"), Entries[1].HasPreviousPose() && Entries[1].Block.Offset != RayTraceBlock.Offset);

	TArray<FString> Errors;
	TestTrue(TEXT("The entries validate"), Entries.Validate(Errors));
	for (const FString& Error : Errors)
	{
		AddError(Error);
	}
	Entries.SetNumSlots(0, Source, Releases);
	Releases.ReleaseBlocks();
	TestEqual(TEXT("Everything returned"), Source.NumBlocks, 0);

	// A failed ray traced slot leaves the raster entries complete; a raster slot skipped after a failure is missing.
	{
		FFakeBlockSource OneBlock(1);
		FSlotEntries RayTraceFails(64);
		RayTraceFails.SetNumSlots(2, OneBlock, Releases);
		const FSlotEntries::FResizeResult RayTraceResize = RayTraceFails.ResizeEntries(RHICmdList, MakeRequested(2, { 0 }), MakeRequested(2, { 1 }), OneBlock, Releases);
		TestTrue(TEXT("Failed ray traced slot: allocation missing"), RayTraceResize.bHasMissingAllocations);
		TestFalse(TEXT("Failed ray traced slot: raster entries complete"), RayTraceResize.bHasMissingRasterEntries);
		RayTraceFails.SetNumSlots(0, OneBlock, Releases);
		Releases.ReleaseBlocks();

		FFakeBlockSource NoBlocks(0);
		FSlotEntries RasterSkipped(64);
		RasterSkipped.SetNumSlots(2, NoBlocks, Releases);
		const FSlotEntries::FResizeResult RasterResize = RasterSkipped.ResizeEntries(RHICmdList, MakeRequested(2, { 1 }), MakeRequested(2, { 0, 1 }), NoBlocks, Releases);
		TestEqual(TEXT("Raster slot after a failure: not attempted"), NoBlocks.NumAllocateCalls, 1);
		TestTrue(TEXT("Raster slot after a failure: raster entry missing"), RasterResize.bHasMissingRasterEntries);
	}

	RHICmdList.FinishRecording();
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
