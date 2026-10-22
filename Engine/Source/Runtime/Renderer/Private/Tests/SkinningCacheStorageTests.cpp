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
	UE::SkinningCache::FSlotTable Table(64);
	Table.SetNumSlots(40, Source, Releases);

	// Requested sets arrive as per-frame bits with a different allocator.
	Table.Apply(RHICmdList, MakeRequested(40, { 1, 5, 33 }), Source, Releases);
	TestTrue(TEXT("Requested slots activate"), Table[1].IsActive() && Table[5].IsActive() && Table[33].IsActive() && !Table[0].IsActive());
	TestTrue(TEXT("Activated slots own a block of the entry size"), Table[5].IsActive() && Table[5].Block.Size >= 64 && !Table[5].bWasSkinnedLastPlan);
	TestEqual(TEXT("Active count"), Table.GetNumActive(), 3u);

	Table[1].bWasSkinnedLastPlan = true;
	Table.Apply(RHICmdList, MakeRequested(40, { 1, 6 }), Source, Releases);
	TestTrue(TEXT("The new slot activates unskinned"), Table[6].IsActive() && !Table[6].bWasSkinnedLastPlan);
	TestTrue(TEXT("A slot that stays keeps its state"), Table[1].IsActive() && Table[1].bWasSkinnedLastPlan);
	TestTrue(TEXT("Unrequested slots deactivate"), !Table[5].IsActive() && !Table[33].IsActive());
	TestEqual(TEXT("Their blocks go to the release list"), Releases.Blocks.Num(), 2);
	TestEqual(TEXT("Released blocks stay allocated until the next plan returns them"), Source.NumBlocks, 4);

	Releases.ReleaseBlocks();
	TestEqual(TEXT("Returned blocks go back to the source"), Source.NumBlocks, 2);

	Table.SetNumSlots(4, Source, Releases);
	TestTrue(TEXT("Shrinking releases the slots past the end"), Table.GetNumSlots() == 4 && Table.GetNumActive() == 1 && Releases.Blocks.Num() == 1);
	Releases.ReleaseBlocks();

	TArray<FString> Errors;
	TestTrue(TEXT("The table validates"), Table.Validate(Errors));
	for (const FString& Error : Errors)
	{
		AddError(Error);
	}
	RHICmdList.FinishRecording();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningCacheSlotTableTest,
	"System.Renderer.SkinningCache.SlotTable",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningCacheSlotTableTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinningCacheStorageTests;

	FRHICommandList RHICmdList;
	FFakeBlockSource Source(2);
	UE::SkinningCache::FReleaseList Releases;
	UE::SkinningCache::FSlotTable Table(32);
	Table.SetNumSlots(8, Source, Releases);
	// Allocation failure: the slots that fit activate, the rest wait out a backoff counted in plans without allocating.
	Table.Apply(RHICmdList, MakeRequested(8, { 0, 1, 2, 3 }), Source, Releases);
	TestTrue(TEXT("Slots that fit activate"), Table.GetNumActive() == 2 && Table.HasMissingAllocations());
	const int32 CallsAfterFailure = Source.NumAllocateCalls;
	Table.Apply(RHICmdList, MakeRequested(8, { 0, 1, 2, 3 }), Source, Releases);
	TestTrue(TEXT("The backoff skips allocations for a plan"), Table.GetNumActive() == 2 && Table.HasMissingAllocations() && Source.NumAllocateCalls == CallsAfterFailure);
	TestTrue(TEXT("Allocation is blocked while slots are missing"), Table.IsAllocationBlocked());

	// Freed blocks come back with the next plan's reclaim; the waiting slots then activate.
	Table.Apply(RHICmdList, MakeRequested(8, { 2, 3 }), Source, Releases);
	TestEqual(TEXT("Deactivated slots wait in the release list"), Releases.Blocks.Num(), 2);
	Releases.ReleaseBlocks();
	for (int32 Plan = 0; Plan < int32(UE::SkinningCache::FSlotTable::MaxActivationBackoff) + 1 && Table.HasMissingAllocations(); ++Plan)
	{
		Table.Apply(RHICmdList, MakeRequested(8, { 2, 3 }), Source, Releases);
	}
	TestTrue(TEXT("Waiting slots activate once blocks are free"), Table[2].IsActive() && Table[3].IsActive() && !Table.HasMissingAllocations() && Table.GetNumActive() == 2);
	TestFalse(TEXT("Allocation is no longer blocked once every slot is active"), Table.IsAllocationBlocked());

	TArray<FString> Errors;
	TestTrue(TEXT("The table validates"), Table.Validate(Errors));
	for (const FString& Error : Errors)
	{
		AddError(Error);
	}
	Table.SetNumSlots(0, Source, Releases);
	Releases.ReleaseBlocks();
	TestEqual(TEXT("Everything returned"), Source.NumBlocks, 0);
	RHICmdList.FinishRecording();
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
