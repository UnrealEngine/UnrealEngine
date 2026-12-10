// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Math/RandomStream.h"
#include "Misc/AutomationTest.h"
#include "RenderUtils.h"
#include "SceneRenderingAllocator.h"
#include "Skinning/SkinningCacheStorage.h"
#include "SkinningCacheDefinitions.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningCacheStorageAllocationTest,
	"System.Renderer.SkinningCache.StorageAllocation",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningCacheStorageAllocationTest::RunTest(const FString& Parameters)
{
	UE::SkinningCache::FStorage Storage(SKINNING_CACHE_ENTRY_ALIGNMENT_BYTES, 1024);

	const uint32 Alignment = Storage.GetAlignment();

	const UE::SkinningCache::FBlock A = Storage.AllocateBlock(100);
	const UE::SkinningCache::FBlock B = Storage.AllocateBlock(20);
	TestTrue(TEXT("Blocks are aligned and rounded up"), A.IsValid() && B.IsValid() && A.Offset % Alignment == 0 && B.Offset % Alignment == 0 && A.Size == Align(100u, Alignment) && B.Size == Align(20u, Alignment));
	TestTrue(TEXT("Blocks do not overlap"), A.Offset + A.Size <= B.Offset || B.Offset + B.Size <= A.Offset);
	TestEqual(TEXT("Used bytes"), Storage.GetUsedBytes(), uint64(Align(100u, Alignment) + Align(20u, Alignment)));

	Storage.FreeBlock(A);
	const UE::SkinningCache::FBlock C = Storage.AllocateBlock(64);
	TestEqual(TEXT("A freed range is reused"), C.Offset, A.Offset);

	const UE::SkinningCache::FBlock TooLarge = Storage.AllocateBlock(1024);
	TestFalse(TEXT("Blocks beyond the reservation fail"), TooLarge.IsValid());
	TestEqual(TEXT("A failed allocation leaves the used bytes"), Storage.GetUsedBytes(), uint64(Align(20u, Alignment) + Align(64u, Alignment)));

	Storage.FreeBlock(B);
	Storage.FreeBlock(C);
	Storage.FreeBlock({});
	TestEqual(TEXT("Everything freed"), Storage.GetUsedBytes(), uint64(0));
	TestTrue(TEXT("The whole reservation fits once empty"), Storage.AllocateBlock(1024).IsValid());

	// Entries of two padded poses keep both halves on the storage alignment, including alignments raised to a device's view alignment.
	for (const uint32 EntryAlignment : { 32u, 64u, 256u })
	{
		UE::SkinningCache::FStorage AlignedStorage(EntryAlignment, 1 << 20);
		AlignedStorage.AllocateBlock(1);
		for (const uint32 NumVertices : { 1u, 101u })
		{
			const bool bHasHighPrecisionTangents = (NumVertices > 1);
			const uint32 NumPoseBytes = uint32(UE::SkinningCache::GetNumPoseBytes(uint64(NumVertices), bHasHighPrecisionTangents, EntryAlignment));
			const UE::SkinningCache::FBlock Entry = AlignedStorage.AllocateBlock(2 * NumPoseBytes);
			const FString Label = FString::Printf(TEXT("Alignment %u, %u vertices"), EntryAlignment, NumVertices);
			TestTrue(Label + TEXT(": the entry is allocated and holds both poses"), Entry.IsValid() && Entry.Size >= 2 * NumPoseBytes);
			TestEqual(Label + TEXT(": the current half is aligned"), Entry.Offset % EntryAlignment, 0u);
			TestEqual(Label + TEXT(": the previous half is aligned"), (Entry.Offset + NumPoseBytes) % EntryAlignment, 0u);
		}
	}

	{
		UE::SkinningCache::FStorage FullStorage(Alignment, UE::SkinningCache::FStorage::DefaultReservedBytes);
		const uint32 MaxBlockBytes = MAX_uint32 & ~(Alignment - 1);
		const UE::SkinningCache::FBlock LastPageBlock = FullStorage.AllocateBlock(MaxBlockBytes);
		TestFalse(TEXT("Storage only allocates within whole 64 KiB pages"), LastPageBlock.IsValid());

		const uint32 WholePagesBytes = uint32((uint64(1) << 32) - (64 << 10));
		TestTrue(TEXT("The whole pages fit"), FullStorage.AllocateBlock(WholePagesBytes).IsValid());
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningCacheStorageRequiredSizeTest,
	"System.Renderer.SkinningCache.StorageRequiredSize",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningCacheStorageRequiredSizeTest::RunTest(const FString& Parameters)
{
	UE::SkinningCache::FStorage Storage(SKINNING_CACHE_ENTRY_ALIGNMENT_BYTES, 64 << 20);
	TArray<UE::SkinningCache::FBlock> LiveBlocks;
	FRandomStream Random(1234);
	bool bEndHolds = true;
	bool bCommittedBlocksHold = true;
	bool bRequiredSizeCountsOverflow = true;
	uint64 NumOverflowBytes = 0;
	int32 NumCommittedFailures = 0;
	int32 NumCommittedBlocks = 0;

	for (int32 Round = 0; Round < 200; ++Round)
	{
		// Selection: the allocator end, plus the committed blocks that did not fit, before the plan releases, compacts and allocates.
		UE::SkinningCache::FStorage::FRequiredSize RequiredSize(Storage.GetAllocatedBytesEnd() + NumOverflowBytes, Storage.GetAlignment());

		const TOptional<UE::SkinningCache::FStorage::FRequiredSize> StorageRequiredSize = Storage.GetRequiredSize();
		bRequiredSizeCountsOverflow &= !StorageRequiredSize.IsSet() || (StorageRequiredSize->GetNumBaseBytes() == RequiredSize.GetNumBaseBytes());

		Storage.ShouldCompact();
		NumOverflowBytes = 0;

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
				LiveBlocks.Add(Storage.AllocateBlock(Size));
			}
		}

		// Blocks with room in the required size, interleaved with committed blocks that never grow it.
		const int32 NumNewBlocks = Random.RandRange(0, 8);

		for (int32 NewIndex = 0; NewIndex < NumNewBlocks; ++NewIndex)
		{
			const uint32 Size = uint32(Random.RandRange(1, 64 << 10));
			LiveBlocks.Add(Storage.AllocateBlock(Size));
			RequiredSize.AddBlocks(1, Size);

			const uint32 CommittedSize = uint32(Random.RandRange(1, 64 << 10));
			const UE::SkinningCache::FBlock CommittedBlock = Storage.AllocateCommittedBlock(CommittedSize, RequiredSize.GetNumBaseBytes());

			if (CommittedBlock.IsValid())
			{
				bCommittedBlocksHold &= (uint64(CommittedBlock.Offset) + CommittedBlock.Size <= RequiredSize.GetNumBaseBytes());
				LiveBlocks.Add(CommittedBlock);
				++NumCommittedBlocks;
			}
			else
			{
				NumOverflowBytes += Align(CommittedSize, Storage.GetAlignment());
				++NumCommittedFailures;
			}
		}

		bEndHolds &= (Storage.GetAllocatedBytesEnd() <= RequiredSize.GetNumBytes());
	}

	TestTrue(TEXT("The allocator end never passes the end before the plan plus the new blocks"), bEndHolds);
	TestTrue(TEXT("Committed blocks end within the base size"), bCommittedBlocksHold);
	TestTrue(TEXT("The storage's required size counts the committed blocks that did not fit"), bRequiredSizeCountsOverflow);
	TestTrue(TEXT("Some committed blocks wait for a later plan"), NumCommittedFailures > 0);
	TestTrue(TEXT("Some committed blocks fit"), NumCommittedBlocks > 0);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningCacheStorageCommittedOverflowTest,
	"System.Renderer.SkinningCache.StorageCommittedOverflow",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningCacheStorageCommittedOverflowTest::RunTest(const FString& Parameters)
{
	UE::SkinningCache::FStorage Storage(SKINNING_CACHE_ENTRY_ALIGNMENT_BYTES, 64 << 20);
	if (Storage.IsReserved())
	{
		AddInfo(TEXT("Reserved storage commits memory as blocks are allocated; nothing to test."));
		return true;
	}

	constexpr uint32 BlockSize = 4096;
	const UE::SkinningCache::FBlock RasterBlock = Storage.AllocateBlock(BlockSize);

	Storage.ShouldCompact();
	const uint64 FirstPlanEndBytes = Storage.GetRequiredSize()->GetNumBaseBytes();
	const UE::SkinningCache::FBlock Rejected = Storage.AllocateCommittedBlock(BlockSize, FirstPlanEndBytes);
	TestTrue(TEXT("A committed block past the required size fails"), RasterBlock.IsValid() && !Rejected.IsValid());

	const uint64 SecondPlanEndBytes = Storage.GetRequiredSize()->GetNumBaseBytes();
	TestEqual(TEXT("The next required size counts the failed block"), SecondPlanEndBytes, FirstPlanEndBytes + BlockSize);

	Storage.ShouldCompact();
	const UE::SkinningCache::FBlock Accepted = Storage.AllocateCommittedBlock(BlockSize, SecondPlanEndBytes);
	TestTrue(TEXT("The failed block fits the next plan"), Accepted.IsValid());

	return true;
}

namespace UE::SkinningCacheStorageTests
{
	/** A block source over a CPU allocator, optionally limited to a number of live blocks. */
	class FFakeBlockSource final : public UE::SkinningCache::IBlockSource
	{
	public:
		explicit FFakeBlockSource(int32 InMaxBlocks)
			: Storage(SKINNING_CACHE_ENTRY_ALIGNMENT_BYTES, 1 << 20)
			, MaxBlocks(InMaxBlocks)
		{
		}

		virtual UE::SkinningCache::FBlock AllocateBlock(uint32 Size) override
		{
			++NumAllocateCalls;
			if (NumBlocks >= MaxBlocks)
			{
				return {};
			}
			++NumBlocks;
			return Storage.AllocateBlock(Size);
		}

		virtual UE::SkinningCache::FBlock AllocateCommittedBlock(uint32 Size, uint64 MaxEndBytes) override
		{
			return AllocateBlock(Size);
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

	struct FResizeAllResult
	{
		bool bHasMissingRasterEntries = false;
		uint32 NumMissingRayTracingEntries = 0;
	};

	/** Runs both resize passes in order, as a plan does. */
	static FResizeAllResult ResizeAllPasses(
		UE::SkinningCache::FSlotEntries& Entries,
		const TBitArray<SceneRenderingBitArrayAllocator>& RasterSlots,
		const TBitArray<SceneRenderingBitArrayAllocator>& RayTraceSlots,
		UE::SkinningCache::IBlockSource& Source,
		UE::SkinningCache::FReleaseList& OutReleases,
		uint64 MaxEndBytes = MAX_uint64)
	{
		using namespace UE::SkinningCache;

		const uint32 NumMissingRasterEntries = Entries.ResizeEntries(EResizePass::Raster, RasterSlots, RayTraceSlots, Source, OutReleases, MaxEndBytes);
		const uint32 NumMissingRayTracingEntries = Entries.ResizeEntries(EResizePass::RayTracing, RasterSlots, RayTraceSlots, Source, OutReleases, MaxEndBytes);

		FResizeAllResult Result;
		Result.bHasMissingRasterEntries = (NumMissingRasterEntries > 0);
		Result.NumMissingRayTracingEntries = NumMissingRayTracingEntries;
		return Result;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningActiveSlotsTest,
	"System.Renderer.SkinningCache.ActiveSlots",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningActiveSlotsTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinningCacheStorageTests;

	FFakeBlockSource Source(64);
	UE::SkinningCache::FReleaseList Releases;
	UE::SkinningCache::FSlotEntries Entries(32);
	Entries.SetNumSlots(40, Source, Releases);
	const TBitArray<SceneRenderingBitArrayAllocator> NoRayTraceSlots;

	// Requested sets arrive as per-frame bits with a different allocator.
	ResizeAllPasses(Entries, MakeRequested(40, { 1, 5, 33 }), NoRayTraceSlots, Source, Releases);
	TestTrue(TEXT("Requested slots activate"), Entries[1].IsAllocated() && Entries[5].IsAllocated() && Entries[33].IsAllocated() && !Entries[0].IsAllocated());
	TestTrue(TEXT("Activated slots own a block of the entry size"), Entries[5].IsAllocated() && Entries[5].Block.Size >= 64 && !Entries[5].bWasSkinnedLastPlan);
	TestEqual(TEXT("Active count"), Entries.GetNumAllocated(), 3u);

	Entries[1].bWasSkinnedLastPlan = true;
	ResizeAllPasses(Entries, MakeRequested(40, { 1, 6 }), NoRayTraceSlots, Source, Releases);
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
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningCacheSlotEntriesTest,
	"System.Renderer.SkinningCache.SlotEntries",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningCacheSlotEntriesTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinningCacheStorageTests;

	FFakeBlockSource Source(2);
	UE::SkinningCache::FReleaseList Releases;
	UE::SkinningCache::FSlotEntries Entries(16);
	Entries.SetNumSlots(8, Source, Releases);
	const TBitArray<SceneRenderingBitArrayAllocator> NoRayTraceSlots;
	// Allocation failure: the slots that fit activate, the rest wait out a backoff counted in plans without allocating.
	FResizeAllResult Resize = ResizeAllPasses(Entries, MakeRequested(8, { 0, 1, 2, 3 }), NoRayTraceSlots, Source, Releases);
	TestTrue(TEXT("Slots that fit activate"), Entries.GetNumAllocated() == 2 && Resize.bHasMissingRasterEntries);
	const int32 CallsAfterFailure = Source.NumAllocateCalls;
	Resize = ResizeAllPasses(Entries, MakeRequested(8, { 0, 1, 2, 3 }), NoRayTraceSlots, Source, Releases);
	TestTrue(TEXT("The backoff skips allocations for a plan"), Entries.GetNumAllocated() == 2 && Resize.bHasMissingRasterEntries && Source.NumAllocateCalls == CallsAfterFailure);

	// Freed blocks come back with the next plan's reclaim; the waiting slots then activate.
	Resize = ResizeAllPasses(Entries, MakeRequested(8, { 2, 3 }), NoRayTraceSlots, Source, Releases);
	TestEqual(TEXT("Deactivated slots wait in the release list"), Releases.Blocks.Num(), 2);
	Releases.ReleaseBlocks();
	for (int32 Plan = 0; Plan < int32(UE::SkinningCache::FSlotEntries::MaxNumBackoffPlans) + 1 && Resize.bHasMissingRasterEntries; ++Plan)
	{
		Resize = ResizeAllPasses(Entries, MakeRequested(8, { 2, 3 }), NoRayTraceSlots, Source, Releases);
	}
	TestTrue(TEXT("Waiting slots activate once blocks are free"), Entries[2].IsAllocated() && Entries[3].IsAllocated() && !Resize.bHasMissingRasterEntries && Entries.GetNumAllocated() == 2);

	TArray<FString> Errors;
	TestTrue(TEXT("The entries validate"), Entries.Validate(Errors));
	for (const FString& Error : Errors)
	{
		AddError(Error);
	}
	Entries.SetNumSlots(0, Source, Releases);
	Releases.ReleaseBlocks();
	TestEqual(TEXT("Everything returned"), Source.NumBlocks, 0);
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

	FFakeBlockSource Source(3);
	FReleaseList Releases;
	FSlotEntries Entries(64);
	Entries.SetNumSlots(2, Source, Releases);

	ResizeAllPasses(Entries, MakeRequested(2, { 0 }), MakeRequested(2, { 0, 1 }), Source, Releases);
	TestTrue(TEXT("A raster slot holds two poses"), Entries[0].HasPreviousPose() && Entries[0].Block.Size >= 128);
	TestTrue(TEXT("A ray traced slot holds one pose"), Entries[1].IsAllocated() && !Entries[1].HasPreviousPose() && Entries[1].Block.Size >= 64 && Entries[1].Block.Size < 128);
	TestTrue(TEXT("Counters"), Entries.GetNumAllocated() == 2 && Entries.GetNumAllocatedWithPreviousPose() == 1);

	// Changing the halves moves the entry to a new block and restarts its history; the old block frees next plan.
	Entries[0].bHasPose = true;
	Entries[0].CurrentPoseHalf = 1;
	const FBlock RasterBlock = Entries[0].Block;
	ResizeAllPasses(Entries, MakeRequested(2, {}), MakeRequested(2, { 0, 1 }), Source, Releases);
	TestTrue(TEXT("Leaving raster shrinks right away"), Entries[0].IsAllocated() && !Entries[0].HasPreviousPose() && Entries[0].Block.Offset != RasterBlock.Offset);
	TestTrue(TEXT("The moved entry restarts"), !Entries[0].bHasPose && Entries[0].CurrentPoseHalf == 0);
	TestTrue(TEXT("The old block waits in the release list"), Releases.Blocks.Num() == 1 && Releases.Blocks[0].Block.Offset == RasterBlock.Offset);
	TestTrue(TEXT("Counters after the shrink"), Entries.GetNumAllocated() == 2 && Entries.GetNumAllocatedWithPreviousPose() == 0);

	// Three live blocks fill the source: a failed resize keeps the old entry.
	const FBlock RayTraceBlock = Entries[1].Block;
	FResizeAllResult Resize = ResizeAllPasses(Entries, MakeRequested(2, { 1 }), MakeRequested(2, { 0, 1 }), Source, Releases);
	TestTrue(TEXT("A failed resize keeps the old entry"), Entries[1].Block.Offset == RayTraceBlock.Offset && !Entries[1].HasPreviousPose() && Resize.bHasMissingRasterEntries);
	TestTrue(TEXT("A failed raster slot is a missing raster entry"), Resize.bHasMissingRasterEntries);

	Releases.ReleaseBlocks();
	for (int32 Plan = 0; Plan < int32(FSlotEntries::MaxNumBackoffPlans) + 1 && Resize.bHasMissingRasterEntries; ++Plan)
	{
		Resize = ResizeAllPasses(Entries, MakeRequested(2, { 1 }), MakeRequested(2, { 0, 1 }), Source, Releases);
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

	// A failed slot that is only ray traced is retried by a later plan without a backoff, and raster entries stay complete.
	{
		FFakeBlockSource OneBlock(1);
		FSlotEntries RayTraceFails(64);
		RayTraceFails.SetNumSlots(2, OneBlock, Releases);
		const FResizeAllResult RayTraceResize = ResizeAllPasses(RayTraceFails, MakeRequested(2, { 0 }), MakeRequested(2, { 1 }), OneBlock, Releases);
		TestEqual(TEXT("Failed ray traced slot: counted as missing"), RayTraceResize.NumMissingRayTracingEntries, 1u);
		TestFalse(TEXT("Failed ray traced slot: raster entries complete"), RayTraceResize.bHasMissingRasterEntries);
		TestTrue(TEXT("Failed ray traced slot: raster entry allocated"), RayTraceFails[0].HasPreviousPose() && !RayTraceFails[1].IsAllocated());
		RayTraceFails.SetNumSlots(0, OneBlock, Releases);
		Releases.ReleaseBlocks();

		FFakeBlockSource NoBlocks(0);
		FSlotEntries RasterAfterRayTrace(64);
		RasterAfterRayTrace.SetNumSlots(2, NoBlocks, Releases);
		const FResizeAllResult RasterResize = ResizeAllPasses(RasterAfterRayTrace, MakeRequested(2, { 1 }), MakeRequested(2, { 0, 1 }), NoBlocks, Releases);
		// The ray tracing pass still tries every ray traced slot, including the raster slot that got no raster entry.
		TestEqual(TEXT("Ray tracing pass after a failed raster entry: attempted"), NoBlocks.NumAllocateCalls, 3);
		TestTrue(TEXT("Ray tracing pass after a failed raster entry: raster entry missing"), RasterResize.bHasMissingRasterEntries);
		TestEqual(TEXT("Ray tracing pass after a failed raster entry: both ray traced slots missing"), RasterResize.NumMissingRayTracingEntries, 2u);
		RasterAfterRayTrace.SetNumSlots(0, NoBlocks, Releases);

		FFakeBlockSource NoRasterBlocks(0);
		FSlotEntries RasterSkipped(64);
		RasterSkipped.SetNumSlots(2, NoRasterBlocks, Releases);
		const FResizeAllResult SkippedResize = ResizeAllPasses(RasterSkipped, MakeRequested(2, { 0, 1 }), MakeRequested(2, {}), NoRasterBlocks, Releases);
		TestEqual(TEXT("Raster slot after a failed raster slot: not attempted"), NoRasterBlocks.NumAllocateCalls, 1);
		TestTrue(TEXT("Raster slot after a failed raster slot: raster entry missing"), SkippedResize.bHasMissingRasterEntries);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningCacheResizePassesTest,
	"System.Renderer.SkinningCache.ResizePasses",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningCacheResizePassesTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinningCacheStorageTests;
	using namespace UE::SkinningCache;

	FFakeBlockSource Source(8);
	FReleaseList Releases;
	FSlotEntries Entries(64);
	Entries.SetNumSlots(3, Source, Releases);

	ResizeAllPasses(Entries, MakeRequested(3, { 0, 2 }), MakeRequested(3, { 1 }), Source, Releases);
	const FBlock RasterBlock = Entries[0].Block;
	const FBlock RayTraceBlock = Entries[1].Block;
	const FBlock UnusedBlock = Entries[2].Block;

	// Slot 0 leaves raster but stays ray traced, slot 1 joins raster, slot 2 is no longer requested.
	const TBitArray<SceneRenderingBitArrayAllocator> RasterSlots = MakeRequested(3, { 1 });
	const TBitArray<SceneRenderingBitArrayAllocator> RayTraceSlots = MakeRequested(3, { 0 });

	Entries.ResizeEntries(EResizePass::Raster, RasterSlots, RayTraceSlots, Source, Releases);
	TestTrue(TEXT("Raster pass: the raster slot gets a raster entry"), Entries[1].HasPreviousPose() && Entries[1].Block.Offset != RayTraceBlock.Offset);
	TestTrue(TEXT("Raster pass: other slots keep their entries"), Entries[0].Block.Offset == RasterBlock.Offset && Entries[2].Block.Offset == UnusedBlock.Offset);

	Entries.ResizeEntries(EResizePass::RayTracing, RasterSlots, RayTraceSlots, Source, Releases);
	TestTrue(TEXT("Ray tracing pass: the slot only ray traced gets a current pose entry"), Entries[0].IsAllocated() && !Entries[0].HasPreviousPose() && Entries[0].Block.Offset != RasterBlock.Offset);
	TestTrue(TEXT("Ray tracing pass: only the unrequested slot is released"), !Entries[2].IsAllocated() && Entries[1].HasPreviousPose());
	TestEqual(TEXT("Replaced and released blocks wait in the release list"), Releases.Blocks.Num(), 3);

	// A failed raster entry starts a backoff for raster entries only. Slot 0 is drawn and ray traced, slot 1 only ray traced.
	FFakeBlockSource Blocks(0);
	FSlotEntries Delayed(64);
	Delayed.SetNumSlots(2, Blocks, Releases);
	const TBitArray<SceneRenderingBitArrayAllocator> DelayedRasterSlots = MakeRequested(2, { 0 });
	const TBitArray<SceneRenderingBitArrayAllocator> DelayedRayTraceSlots = MakeRequested(2, { 0, 1 });
	const uint32 NumFailedMissing = Delayed.ResizeEntries(EResizePass::Raster, DelayedRasterSlots, DelayedRayTraceSlots, Blocks, Releases);
	TestTrue(TEXT("Without blocks the raster entry is missing"), (NumFailedMissing > 0) && !Delayed[0].IsAllocated());

	// Raster draws read no entry without a previous pose, so the ray traced raster slot gets a current pose entry meanwhile.
	Blocks.MaxBlocks = 3;
	Delayed.ResizeEntries(EResizePass::RayTracing, DelayedRasterSlots, DelayedRayTraceSlots, Blocks, Releases);
	TestTrue(TEXT("The ray tracing pass doesn't wait out the raster backoff"), Delayed[1].IsAllocated());
	TestTrue(TEXT("A ray traced raster slot without a raster entry gets a current pose entry"), Delayed[0].IsAllocated() && !Delayed[0].HasPreviousPose());

	// The raster pass waits out the backoff, then replaces that entry with a raster entry.
	const uint32 NumDelayedMissing = Delayed.ResizeEntries(EResizePass::Raster, DelayedRasterSlots, DelayedRayTraceSlots, Blocks, Releases);
	TestTrue(TEXT("The raster pass is delayed for one plan and keeps the ray tracing entry"), (NumDelayedMissing > 0) && Delayed[0].IsAllocated() && !Delayed[0].HasPreviousPose());

	Delayed.ResizeEntries(EResizePass::Raster, DelayedRasterSlots, DelayedRayTraceSlots, Blocks, Releases);
	TestTrue(TEXT("After the backoff the raster slot gets a raster entry"), Delayed[0].HasPreviousPose());
	Delayed.SetNumSlots(0, Blocks, Releases);

	// A raster slot's current pose entry that ray tracing no longer needs is released: raster draws don't read it.
	FSlotEntries Unread(64);
	Unread.SetNumSlots(1, Blocks, Releases);
	Blocks.MaxBlocks = 4;
	Unread.ResizeEntries(EResizePass::RayTracing, MakeRequested(1, { 0 }), MakeRequested(1, { 0 }), Blocks, Releases);
	Unread.ResizeEntries(EResizePass::RayTracing, MakeRequested(1, { 0 }), MakeRequested(1, {}), Blocks, Releases);
	TestTrue(TEXT("An unread current pose entry of a raster slot is released"), !Unread[0].IsAllocated());
	Unread.SetNumSlots(0, Blocks, Releases);
	Releases.ReleaseBlocks();

	// Slot 0 is drawn, slot 1 left raster but is still ray traced; the source is full.
	FFakeBlockSource Full(2);
	FSlotEntries Kept(64);
	Kept.SetNumSlots(2, Full, Releases);
	ResizeAllPasses(Kept, MakeRequested(2, { 0, 1 }), MakeRequested(2, { 0 }), Full, Releases);
	const FBlock DrawnBlock = Kept[0].Block;
	const FBlock FormerRasterBlock = Kept[1].Block;
	const int32 CallsBeforeFull = Full.NumAllocateCalls;

	const TBitArray<SceneRenderingBitArrayAllocator> KeptRasterSlots = MakeRequested(2, { 0 });
	const TBitArray<SceneRenderingBitArrayAllocator> KeptRayTraceSlots = MakeRequested(2, { 0, 1 });
	const uint32 NumKeptMissing = Kept.ResizeEntries(EResizePass::RayTracing, KeptRasterSlots, KeptRayTraceSlots, Full, Releases);
	TestTrue(TEXT("The ray tracing pass leaves a raster entry alone"), Kept[0].Block.Offset == DrawnBlock.Offset);
	TestEqual(TEXT("The ray tracing pass tries only the slot it owns"), Full.NumAllocateCalls, CallsBeforeFull + 1);
	TestTrue(TEXT("A failed shrink keeps the entry"), Kept[1].Block.Offset == FormerRasterBlock.Offset && Kept[1].HasPreviousPose());
	TestEqual(TEXT("A slot that keeps an entry isn't missing"), NumKeptMissing, 0u);

	TArray<FString> KeptErrors;
	TestTrue(TEXT("Entries that keep their blocks validate"), Kept.Validate(KeptErrors));
	for (const FString& Error : KeptErrors)
	{
		AddError(Error);
	}

	// A missing ray tracing entry doesn't start the raster backoff.
	Kept.SetNumSlots(3, Full, Releases);
	const uint32 NumMissedMissing = Kept.ResizeEntries(EResizePass::RayTracing, MakeRequested(3, { 0 }), MakeRequested(3, { 2 }), Full, Releases);
	TestEqual(TEXT("A ray traced slot without an entry is missing"), NumMissedMissing, 1u);
	Releases.ReleaseBlocks();
	const uint32 NumMissingAfterMiss = Kept.ResizeEntries(EResizePass::Raster, MakeRequested(3, { 0, 2 }), MakeRequested(3, {}), Full, Releases);
	TestTrue(TEXT("The raster pass after a missing ray tracing entry isn't delayed"), NumMissingAfterMiss == 0 && Kept[2].HasPreviousPose());

	// Empty demand (a LOD nothing requests) releases raster entries too.
	const TBitArray<SceneRenderingBitArrayAllocator> NoSlots;
	Kept.ResizeEntries(EResizePass::RayTracing, NoSlots, NoSlots, Full, Releases);
	TestEqual(TEXT("Empty demand releases every entry"), Kept.GetNumAllocated(), 0u);
	Kept.SetNumSlots(0, Full, Releases);
	Releases.ReleaseBlocks();
	TestEqual(TEXT("Every block of the full source returned"), Full.NumBlocks, 0);

	TArray<FString> Errors;
	TestTrue(TEXT("The entries validate"), Entries.Validate(Errors));
	for (const FString& Error : Errors)
	{
		AddError(Error);
	}
	Entries.SetNumSlots(0, Source, Releases);
	Releases.ReleaseBlocks();
	TestEqual(TEXT("Everything returned"), Source.NumBlocks, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningCacheRasterEndLimitTest,
	"System.Renderer.SkinningCache.RasterEndLimit",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningCacheRasterEndLimitTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinningCache;
	using namespace UE::SkinningCacheStorageTests;

	FStorage Storage(SKINNING_CACHE_ENTRY_ALIGNMENT_BYTES, 64 << 20);
	if (Storage.IsReserved())
	{
		AddInfo(TEXT("Reserved storage commits memory as blocks are allocated; nothing to test."));
		return true;
	}

	constexpr uint32 NumPoseBytes = 64;
	const uint64 NumEntryBytes = Align(Layout::GetNumEntryBytes(NumPoseBytes, Layout::NumRasterPoseHalves), Storage.GetAlignment());
	const TBitArray<SceneRenderingBitArrayAllocator> NoRayTraceSlots;
	FReleaseList Releases;

	FSlotEntries Entries(NumPoseBytes);
	Entries.SetNumSlots(2, Storage, Releases);

	// The buffer holds one raster entry: the second one fails and counts toward the next plan's size.
	const uint64 MaxRasterEndBytes = Storage.GetRequiredSize()->GetNumBaseBytes() + NumEntryBytes;
	const FResizeAllResult Resize = ResizeAllPasses(Entries, MakeRequested(2, { 0, 1 }), NoRayTraceSlots, Storage, Releases, MaxRasterEndBytes);

	TestTrue(TEXT("The raster entry within the limit is allocated"), Entries[0].IsAllocated() && !Entries[1].IsAllocated());
	TestTrue(TEXT("The raster entry past the limit is missing"), Resize.bHasMissingRasterEntries);
	TestEqual(TEXT("The next required size counts the missing entry"), Storage.GetRequiredSize()->GetNumBaseBytes(), MaxRasterEndBytes + NumEntryBytes);

	Entries.SetNumSlots(0, Storage, Releases);
	Releases.ReleaseBlocks();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningCacheRelocationTest,
	"System.Renderer.SkinningCache.Relocation",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningCacheRelocationTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinningCache;

	struct FCase
	{
		const TCHAR* Name;
		TArray<uint32> BlockSizes;
		TArray<int32> FreedBlocks;
		TArray<int32> BlocksWithoutContents;
		FRelocationBudget Budget;
		int32 ExpectedNumRelocated = 0;
		int32 ExpectedNumMoves = 0;
	};

	const TArray<FCase> Cases =
	{
		{ .Name = TEXT("No holes"), .BlockSizes = { 64, 64, 64 } },
		{ .Name = TEXT("Hole below the top"), .BlockSizes = { 64, 64, 64 }, .FreedBlocks = { 0 }, .ExpectedNumRelocated = 1, .ExpectedNumMoves = 1 },
		{ .Name = TEXT("Hole too small"), .BlockSizes = { 32, 64, 64 }, .FreedBlocks = { 0 } },
		{ .Name = TEXT("Budget by attempts"), .BlockSizes = { 64, 64, 64, 64 }, .FreedBlocks = { 0, 1 }, .Budget = { .MaxNumAttempts = 1 }, .ExpectedNumRelocated = 1, .ExpectedNumMoves = 1 },
		{ .Name = TEXT("Budget by bytes"), .BlockSizes = { 64, 64, 64, 64 }, .FreedBlocks = { 0, 1 }, .Budget = { .MaxNumCopiedBytes = 64 }, .ExpectedNumRelocated = 1, .ExpectedNumMoves = 1 },
		{ .Name = TEXT("First copy larger than the byte budget"), .BlockSizes = { 64, 64, 128 }, .FreedBlocks = { 0, 1 }, .Budget = { .MaxNumCopiedBytes = 64 }, .ExpectedNumRelocated = 1, .ExpectedNumMoves = 1 },
		{ .Name = TEXT("Blocks the size of a failed one are skipped"), .BlockSizes = { 64, 64, 128, 128 }, .FreedBlocks = { 0 }, .Budget = { .MaxNumAttempts = 2 }, .ExpectedNumRelocated = 1, .ExpectedNumMoves = 1 },
		{ .Name = TEXT("Block without contents"), .BlockSizes = { 64, 64, 64, 64 }, .FreedBlocks = { 0, 1 }, .BlocksWithoutContents = { 3 }, .Budget = { .MaxNumCopiedBytes = 64 }, .ExpectedNumRelocated = 2, .ExpectedNumMoves = 1 },
	};

	for (const FCase& Case : Cases)
	{
		FStorage Storage(SKINNING_CACHE_ENTRY_ALIGNMENT_BYTES, 1 << 20);

		TArray<FBlock> Blocks;
		Blocks.Reserve(Case.BlockSizes.Num());

		for (const uint32 BlockSize : Case.BlockSizes)
		{
			Blocks.Add(Storage.AllocateBlock(BlockSize));
		}

		for (const int32 FreedBlock : Case.FreedBlocks)
		{
			Storage.FreeBlock(Blocks[FreedBlock]);
		}

		TArray<FBlock> OldBlocks;
		TArray<FRelocatableBlock> RelocatableBlocks;
		OldBlocks.Reserve(Blocks.Num());
		RelocatableBlocks.Reserve(Blocks.Num());

		for (int32 BlockIndex = 0; BlockIndex < Blocks.Num(); ++BlockIndex)
		{
			if (Case.FreedBlocks.Contains(BlockIndex))
			{
				continue;
			}

			OldBlocks.Add(Blocks[BlockIndex]);
			RelocatableBlocks.Add({ .Block = &Blocks[BlockIndex], .bHasContents = !Case.BlocksWithoutContents.Contains(BlockIndex) });
		}

		TArray<FBlockMove, SceneRenderingAllocator> Moves;
		FReleaseList Releases;
		Storage.RelocateBlocksDown(RelocatableBlocks, Case.Budget, Moves, Releases);

		TestEqual(FString::Printf(TEXT("%s: relocated blocks"), Case.Name), Releases.Blocks.Num(), Case.ExpectedNumRelocated);
		TestEqual(FString::Printf(TEXT("%s: copies"), Case.Name), Moves.Num(), Case.ExpectedNumMoves);

		for (const FBlockMove& Move : Moves)
		{
			TestTrue(FString::Printf(TEXT("%s: moves are disjoint and downward"), Case.Name), Move.DestOffset + Move.NumBytes <= Move.SourceOffset);
		}

		uint64 NumReleasedBytes = 0;
		for (const FReleaseList::FBlockRelease& Release : Releases.Blocks)
		{
			NumReleasedBytes += Release.Block.Size;
			TestTrue(FString::Printf(TEXT("%s: released blocks are old blocks"), Case.Name), OldBlocks.ContainsByPredicate([&Release](const FBlock& Block) { return Block.Offset == Release.Block.Offset; }));
		}

		const uint64 UsedBytesBeforeRelease = Storage.GetUsedBytes();
		Releases.ReleaseBlocks();
		TestEqual(FString::Printf(TEXT("%s: used bytes after the deferred release"), Case.Name), Storage.GetUsedBytes(), UsedBytesBeforeRelease - NumReleasedBytes);

		for (int32 Index = 0; Index < RelocatableBlocks.Num(); ++Index)
		{
			for (int32 OtherIndex = Index + 1; OtherIndex < RelocatableBlocks.Num(); ++OtherIndex)
			{
				const FBlock& A = *RelocatableBlocks[Index].Block;
				const FBlock& B = *RelocatableBlocks[OtherIndex].Block;
				TestTrue(FString::Printf(TEXT("%s: blocks stay disjoint"), Case.Name), A.Offset + A.Size <= B.Offset || B.Offset + B.Size <= A.Offset);
			}
		}
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningCacheRelocationProgressTest,
	"System.Renderer.SkinningCache.RelocationProgress",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningCacheRelocationProgressTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinningCache;

	// A 64-byte hole at the bottom; only the lowest block fits it. The two blocks above it fail with decreasing sizes.
	FStorage Storage(SKINNING_CACHE_ENTRY_ALIGNMENT_BYTES, 1 << 20);
	FBlock Hole = Storage.AllocateBlock(64);
	FBlock Movable = Storage.AllocateBlock(64);
	FBlock Large = Storage.AllocateBlock(192);
	FBlock Top = Storage.AllocateBlock(128);
	Storage.FreeBlock(Hole);

	TArray<FRelocatableBlock> RelocatableBlocks =
	{
		{ .Block = &Movable, .bHasContents = true },
		{ .Block = &Large, .bHasContents = true },
		{ .Block = &Top, .bHasContents = true }
	};

	const uint32 MovableOffset = Movable.Offset;
	const FRelocationBudget Budget = { .MaxNumAttempts = 1 };
	int32 NumPassesUntilMoved = 0;

	for (int32 Pass = 1; Pass <= 3; ++Pass)
	{
		TArray<FBlockMove, SceneRenderingAllocator> Moves;
		FReleaseList Releases;
		Storage.RelocateBlocksDown(RelocatableBlocks, Budget, Moves, Releases);
		Releases.ReleaseBlocks();

		if (Movable.Offset != MovableOffset)
		{
			NumPassesUntilMoved = Pass;
			break;
		}
	}

	TestEqual(TEXT("Passes out of attempts resume below their last attempt until the movable block moves"), NumPassesUntilMoved, 3);
	TestEqual(TEXT("The movable block fills the hole"), Movable.Offset, 0u);

	// The pass that moved it scanned to the bottom, so the next pass starts at the top again.
	Storage.FreeBlock(Large);
	RelocatableBlocks.RemoveAll([&Large](const FRelocatableBlock& Item) { return Item.Block == &Large; });

	const uint32 TopOffset = Top.Offset;
	TArray<FBlockMove, SceneRenderingAllocator> Moves;
	FReleaseList Releases;
	Storage.RelocateBlocksDown(RelocatableBlocks, Budget, Moves, Releases);
	Releases.ReleaseBlocks();
	TestTrue(TEXT("A full pass resets the scan to the top"), Top.Offset < TopOffset);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
