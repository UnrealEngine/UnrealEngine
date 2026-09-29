// Copyright Epic Games, Inc. All Rights Reserved.

#include "CoreTypes.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "RHICommandList.h"
#include "Skinning/SkinningCacheStorage.h"
#include "Skinning/SkinningTransformProvider.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningCacheBlockAllocatorTest,
	"System.Renderer.SkinningRayTracingCache.BlockAllocator",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningCacheBlockAllocatorTest::RunTest(const FString& Parameters)
{
	constexpr uint32 PageSize = 1024;
	constexpr uint32 IdleFrames = 2;
	TArray<FString> Errors;
	TArray<int32> Pages;

	{
		FSkinningCacheBlockAllocator Allocator(PageSize, IdleFrames);
		const FSkinningCacheBlock A = Allocator.Allocate(100);
		const FSkinningCacheBlock B = Allocator.Allocate(200);

		TestTrue(TEXT("Blocks share the first page"), A.PageIndex == B.PageIndex && A.IsValid());
		TestEqual(TEXT("Sizes are aligned"), A.Size, 112u);
		TestEqual(TEXT("Blocks are placed back to back"), B.Offset, A.Offset + A.Size);
		TestTrue(TEXT("Offsets are aligned"), A.Offset % FSkinningCacheBlockAllocator::Alignment == 0 && B.Offset % FSkinningCacheBlockAllocator::Alignment == 0);

		Allocator.GetNewPages(Pages);
		TestEqual(TEXT("One page was created"), Pages.Num(), 1);

		Allocator.Free(A);
		const FSkinningCacheBlock C = Allocator.Allocate(64);
		TestTrue(TEXT("First fit reuses the freed range"), C.PageIndex == A.PageIndex && C.Offset == A.Offset);
		TestTrue(TEXT("Allocator is consistent after reuse"), Allocator.Validate(Errors));
		TestEqual(TEXT("Used bytes"), Allocator.GetUsedBytes(), uint64(C.Size) + uint64(B.Size));

		Allocator.Free(B);
		Allocator.Free(C);
		TestTrue(TEXT("Freed neighbors coalesce"), Allocator.Validate(Errors));
		TestEqual(TEXT("No bytes in use"), Allocator.GetUsedBytes(), uint64(0));

		const FSkinningCacheBlock Whole = Allocator.Allocate(PageSize);
		TestTrue(TEXT("A coalesced page fits a full-page block"), Whole.PageIndex == A.PageIndex && Whole.Offset == 0);
		Allocator.Free(Whole);
	}

	{
		FSkinningCacheBlockAllocator Allocator(PageSize, IdleFrames);
		const FSkinningCacheBlock A = Allocator.Allocate(600);
		const FSkinningCacheBlock B = Allocator.Allocate(600);
		TestTrue(TEXT("A block that does not fit opens a new page"), A.PageIndex != B.PageIndex && B.Offset == 0);

		const FSkinningCacheBlock Large = Allocator.Allocate(PageSize * 3);
		TestTrue(TEXT("Oversized blocks get a dedicated page"), Large.IsValid() && Large.PageIndex != A.PageIndex && Large.PageIndex != B.PageIndex);
		TestEqual(TEXT("Dedicated page fits the block"), Allocator.GetPageSize(Large.PageIndex), Large.Size);

		const FSkinningCacheBlock Small = Allocator.Allocate(16);
		TestTrue(TEXT("Dedicated pages are not shared"), Small.PageIndex != Large.PageIndex);

		Allocator.Free(Large);
		Pages.Reset();
		Allocator.Tick(Pages);
		TestTrue(TEXT("Empty dedicated pages are released on the next tick"), Pages.Num() == 1 && Pages[0] == Large.PageIndex);

		Allocator.Free(B);
		Pages.Reset();
		for (uint32 Frame = 0; Frame < IdleFrames; ++Frame)
		{
			Allocator.Tick(Pages);
		}
		TestEqual(TEXT("Empty pages survive their idle frames"), Pages.Num(), 0);

		const FSkinningCacheBlock Reuse = Allocator.Allocate(PageSize);
		TestEqual(TEXT("An idle page is reused before it is released"), Reuse.PageIndex, B.PageIndex);
		Allocator.Free(Reuse);

		for (uint32 Frame = 0; Frame < IdleFrames; ++Frame)
		{
			Allocator.Tick(Pages);
		}
		TestEqual(TEXT("Reuse restarts the idle count"), Pages.Num(), 0);

		Allocator.Tick(Pages);
		TestTrue(TEXT("Pages idle for longer than the limit are released"), Pages.Num() == 1 && Pages[0] == B.PageIndex);

		Allocator.Free(A);
		Allocator.Free(Small);
		TestTrue(TEXT("Allocator is consistent after release"), Allocator.Validate(Errors));
	}

	{
		FSkinningCacheBlockAllocator Allocator(PageSize, IdleFrames);
		const FSkinningCacheBlock Failed = Allocator.Allocate(64);
		Allocator.Free(Failed);
		Allocator.ReleasePage(Failed.PageIndex);

		Pages.Reset();
		Allocator.GetNewPages(Pages);
		TestEqual(TEXT("A released page is no longer reported as new"), Pages.Num(), 0);
		TestEqual(TEXT("A released page frees its bytes"), Allocator.GetPageBytes(), uint64(0));

		const FSkinningCacheBlock Next = Allocator.Allocate(64);
		Allocator.GetNewPages(Pages);
		TestTrue(TEXT("The next block gets a fresh page"), Next.IsValid() && Pages.Num() == 1);
		Allocator.Free(Next);
		TestTrue(TEXT("Allocator is consistent after an early page release"), Allocator.Validate(Errors));
	}

	for (const FString& Error : Errors)
	{
		AddError(Error);
	}

	return true;
}

namespace UE::SkinningCacheStorageTests
{
	static void IgnoreSlot(uint32 Slot)
	{
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningActiveSlotsTest,
	"System.Renderer.SkinningRayTracingCache.ActiveSlots",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningActiveSlotsTest::RunTest(const FString& Parameters)
{
	// Requested sets arrive as per-frame bits with a different allocator.
	FSkinningCacheSlotTable Table(64);
	Table.SetNumSlots(40, 0, &UE::SkinningCacheStorageTests::IgnoreSlot);

	FSkinningActiveSlotBits Written(false, 40);
	Written[1] = true;
	Written[33] = true;
	Written[39] = true;
	Table.SetRequested(Written);
	TestTrue(TEXT("Written slots are requested"), Table.HasPendingSlotChanges());

	// A shorter array (capacity grew since the provider wrote) requests none of the missing slots.
	FSkinningActiveSlotBits Short(false, 8);
	Short[2] = true;
	Table.SetRequested(Short);

	// A longer array (capacity shrank) has its extra bits ignored.
	FSkinningActiveSlotBits Long(false, 64);
	Long[2] = true;
	Long[50] = true;
	FSkinningCacheSlotTable Other(64);
	Other.SetNumSlots(40, 0, &UE::SkinningCacheStorageTests::IgnoreSlot);
	Other.SetRequested(Long);

	// Both tables now request exactly slot 2, which their active sets do not match yet.
	TArray<FString> Errors;
	const bool bTableValid = Table.Validate(Errors);
	const bool bOtherValid = Other.Validate(Errors);
	TestTrue(TEXT("Tables stay consistent"), bTableValid && bOtherValid);
	TestTrue(TEXT("Shorter and longer requested sets both leave work"), Table.HasPendingSlotChanges() && Other.HasPendingSlotChanges());

	FSkinningActiveSlotBits Empty(false, 40);
	Table.SetRequested(Empty);
	TestFalse(TEXT("An empty requested set matches no active slots"), Table.HasPendingSlotChanges());

	for (const FString& Error : Errors)
	{
		AddError(Error);
	}

	return true;
}

namespace UE::SkinningCacheStorageTests
{
	/** A block source over a CPU allocator, optionally limited to a number of live blocks. */
	class FFakeBlockSource final : public ISkinningCacheBlockSource
	{
	public:
		explicit FFakeBlockSource(int32 InMaxBlocks)
			: Allocator(4096, 0)
			, MaxBlocks(InMaxBlocks)
		{
		}

		virtual FSkinningCacheBlock AllocateBlock(FRHICommandListBase& RHICmdList, uint32 Size) override
		{
			++NumAllocateCalls;

			if (NumBlocks >= MaxBlocks)
			{
				return {};
			}

			++NumBlocks;
			return Allocator.Allocate(Size);
		}

		virtual void FreeBlock(const FSkinningCacheBlock& Block) override
		{
			--NumBlocks;
			Allocator.Free(Block);
		}

		FSkinningCacheBlockAllocator Allocator;
		int32 MaxBlocks = 0;
		int32 NumBlocks = 0;
		int32 NumAllocateCalls = 0;
	};

	/** Payload bookkeeping standing in for the ray tracing BLAS pool. */
	struct FFakeConsumer
	{
		// Never records commands; the fake block source ignores it.
		FRHICommandList RHICmdList;
		int32 NextPayload = 0;
		TSet<int32> LivePayloads;
		TArray<uint32> Activated;
		TArray<uint32> Deactivated;
		TArray<int32> Released;
		int32 NumReused = 0;
		int32 NumUnknownReleases = 0;
		bool bFailCreation = false;

		~FFakeConsumer()
		{
			RHICmdList.FinishRecording();
		}

		template <typename TableType>
		void SetNumSlots(TableType& Table, uint32 NumSlots, uint32 Frame)
		{
			Table.SetNumSlots(NumSlots, Frame, [this](uint32 Slot)
			{
				Deactivated.Add(Slot);
			});
		}

		template <typename TableType>
		void ReleaseRetired(TableType& Table, ISkinningCacheBlockSource& Source, uint32 Frame, uint32 IdleFrames, bool bReleaseAll)
		{
			Table.ReleaseRetired(Source, Frame, IdleFrames, bReleaseAll, [this](int32 Payload)
			{
				NumUnknownReleases += LivePayloads.Remove(Payload) == 0 ? 1 : 0;
				Released.Add(Payload);
			});
		}

		/** True if the live payloads are exactly those of the table's active slots and retired pairs. */
		bool HoldsPayloadsOf(const FSkinningCacheSlotTable& Table) const
		{
			TSet<int32> TablePayloads;

			for (uint32 Slot = 0; Slot < Table.GetNumSlots(); ++Slot)
			{
				if (Table.IsActive(Slot))
				{
					TablePayloads.Add(Table.GetSlot(Slot).Payload);
				}
			}

			for (const FSkinningCacheSlotTable::FRetiredPair& Pair : Table.GetRetiredPairs())
			{
				TablePayloads.Add(Pair.Payload);
			}

			return NumUnknownReleases == 0 && TablePayloads.Num() == LivePayloads.Num() && TablePayloads.Includes(LivePayloads);
		}

		template <typename TableType>
		void ApplyRequested(TableType& Table, ISkinningCacheBlockSource& Source, uint32 Frame)
		{
			Table.ApplyRequested(RHICmdList, Source, Frame,
				[this](uint32 Slot, const FSkinningCacheBlock& Block)
				{
					if (bFailCreation)
					{
						return int32(INDEX_NONE);
					}
					LivePayloads.Add(NextPayload);
					return NextPayload++;
				},
				[this](uint32 Slot, bool bReused)
				{
					Activated.Add(Slot);
					NumReused += bReused ? 1 : 0;
				},
				[this](uint32 Slot)
				{
					Deactivated.Add(Slot);
				});
		}
	};

	static TBitArray<> MakeBits(std::initializer_list<int32> Slots, int32 NumSlots)
	{
		TBitArray<> Bits(false, NumSlots);
		for (int32 Slot : Slots)
		{
			Bits[Slot] = true;
		}
		return Bits;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkinningCacheSlotTableTest,
	"System.Renderer.SkinningRayTracingCache.SlotTable",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FSkinningCacheSlotTableTest::RunTest(const FString& Parameters)
{
	using namespace UE::SkinningCacheStorageTests;

	constexpr uint32 BlockSize = 64;
	TArray<FString> Errors;

	// Validate() is the oracle after every step; the fake allocator must also account for every live block.
	const auto Check = [&Errors](const FSkinningCacheSlotTable& Table, const FFakeBlockSource& Source, const FFakeConsumer& Consumer, const TCHAR* Step)
	{
		TArray<FString> StepErrors;
		Table.Validate(StepErrors);
		Source.Allocator.Validate(StepErrors);

		if (!Consumer.HoldsPayloadsOf(Table))
		{
			StepErrors.Add(TEXT("live payloads do not match the table's active slots and retired pairs"));
		}

		const uint64 TableBytes = (uint64(Table.GetNumActiveSlots()) + uint64(Table.GetRetiredPairs().Num())) * BlockSize;
		if (TableBytes != Source.Allocator.GetUsedBytes())
		{
			StepErrors.Add(FString::Printf(TEXT("table holds %llu bytes, allocator %llu"), TableBytes, Source.Allocator.GetUsedBytes()));
		}

		for (const FString& Error : StepErrors)
		{
			Errors.Add(FString::Printf(TEXT("%s: %s"), Step, *Error));
		}
	};

	{
		FFakeBlockSource Source(100);
		FFakeConsumer Consumer;
		FSkinningCacheSlotTable Table(BlockSize);
		Consumer.SetNumSlots(Table, 40, 0);
		TestFalse(TEXT("A new table needs nothing"), Table.HasPendingSlotChanges());

		Table.SetRequested(MakeBits({ 0, 5, 33 }, 40));
		TestTrue(TEXT("Requested slots need a reconcile"), Table.HasPendingSlotChanges());
		Consumer.ApplyRequested(Table, Source, 1);
		Check(Table, Source, Consumer, TEXT("activate"));
		TestTrue(TEXT("Requested slots are active"), Table.IsActive(0) && Table.IsActive(5) && Table.IsActive(33) && Table.GetNumActiveSlots() == 3);
		TestTrue(TEXT("Activations are reported in slot order"), Consumer.Activated == TArray<uint32>({ 0, 5, 33 }));
		TestFalse(TEXT("Matched tables need nothing"), Table.HasPendingSlotChanges());

		Consumer.Activated.Reset();
		Table.SetRequested(MakeBits({ 5, 33 }, 40));
		Consumer.ApplyRequested(Table, Source, 2);
		Check(Table, Source, Consumer, TEXT("deactivate"));
		TestTrue(TEXT("Unrequested slots are deactivated"), Consumer.Deactivated == TArray<uint32>({ 0 }));
		TestEqual(TEXT("A deactivated slot's pair is retired, not freed"), Table.GetRetiredPairs().Num(), 1);

		const int32 RetiredPayload = Table.GetRetiredPairs()[0].Payload;
		Table.SetRequested(MakeBits({ 5, 33, 7 }, 40));
		Consumer.ApplyRequested(Table, Source, 3);
		Check(Table, Source, Consumer, TEXT("reuse"));
		TestTrue(TEXT("An activation reuses the retired pair"), Consumer.NumReused == 1 && Table.GetSlot(7).Payload == RetiredPayload && Table.GetRetiredPairs().IsEmpty());

		// Deactivate and activate in one pass: the deactivated pair serves the activation.
		Table.SetRequested(MakeBits({ 33, 7, 9 }, 40));
		const int32 SwappedPayload = Table.GetSlot(5).Payload;
		Consumer.ApplyRequested(Table, Source, 4);
		Check(Table, Source, Consumer, TEXT("swap"));
		TestTrue(TEXT("A slot toggled off and another on in one pass swap the pair"), Table.GetSlot(9).Payload == SwappedPayload && Table.GetRetiredPairs().IsEmpty());

		// Shrinking retires active slots past the new count right away.
		Consumer.Deactivated.Reset();
		Consumer.SetNumSlots(Table, 8, 5);
		Check(Table, Source, Consumer, TEXT("shrink"));
		TestTrue(TEXT("Shrinking retires the tail"), Consumer.Deactivated == TArray<uint32>({ 9, 33 }));
		TestTrue(TEXT("Remaining slots keep their pairs"), Table.IsActive(7) && Table.GetNumActiveSlots() == 1);

		Consumer.SetNumSlots(Table, 40, 5);
		TestFalse(TEXT("Growing does not desire the new slots"), Table.HasPendingSlotChanges());
		Check(Table, Source, Consumer, TEXT("grow"));

		// Idle release: pairs retired at frame 5 survive until more than IdleFrames later, oldest first.
		Consumer.ReleaseRetired(Table, Source, 7, 2, false);
		TestEqual(TEXT("Recently retired pairs are kept"), Consumer.Released.Num(), 0);
		Consumer.ReleaseRetired(Table, Source, 8, 2, false);
		TestEqual(TEXT("Idle pairs are released"), Consumer.Released.Num(), 2);
		Check(Table, Source, Consumer, TEXT("idle release"));

		Table.SetRequested(MakeBits({}, 40));
		Consumer.ApplyRequested(Table, Source, 9);
		Consumer.ReleaseRetired(Table, Source, 9, 0, true);
		Check(Table, Source, Consumer, TEXT("release all"));
		TestEqual(TEXT("Releasing everything returns every block"), Source.NumBlocks, 0);
	}

	{
		// Capacity exhaustion and retry: only two blocks exist.
		FFakeBlockSource Source(2);
		FFakeConsumer Consumer;
		FSkinningCacheSlotTable Table(BlockSize);
		Consumer.SetNumSlots(Table, 8, 0);
		Table.SetAllRequested();
		Consumer.ApplyRequested(Table, Source, 1);
		Check(Table, Source, Consumer, TEXT("exhaustion"));
		TestTrue(TEXT("Activation stops when storage runs out"), Table.GetNumActiveSlots() == 2 && Table.IsActive(0) && Table.IsActive(1));
		TestTrue(TEXT("Slots that could not activate still need a reconcile"), Table.HasPendingSlotChanges());

		Consumer.ApplyRequested(Table, Source, 2);
		TestEqual(TEXT("Retrying without storage changes nothing"), Table.GetNumActiveSlots(), 2u);
		TestEqual(TEXT("Consecutive failures double the backoff"), Table.GetActivationBackoff(), 2u);

		// The frame 2 failure delays the next attempt to frame 4.
		Source.MaxBlocks = 8;
		Consumer.ApplyRequested(Table, Source, 3);
		TestEqual(TEXT("Activations wait for the backoff"), Table.GetNumActiveSlots(), 2u);
		Consumer.ApplyRequested(Table, Source, 4);
		Check(Table, Source, Consumer, TEXT("retry"));
		TestEqual(TEXT("A completed activation pass resets the backoff"), Table.GetActivationBackoff(), 0u);
		TestTrue(TEXT("Retrying after storage is available activates the rest"), Table.GetNumActiveSlots() == 8 && !Table.HasPendingSlotChanges());

		// Payload creation failure frees the block and leaves the slot inactive.
		Table.SetRequested(MakeBits({}, 8));
		Consumer.ApplyRequested(Table, Source, 4);
		Consumer.ReleaseRetired(Table, Source, 4, 0, true);
		Consumer.bFailCreation = true;
		Table.SetRequested(MakeBits({ 3 }, 8));
		Consumer.ApplyRequested(Table, Source, 5);
		Check(Table, Source, Consumer, TEXT("payload failure"));
		TestTrue(TEXT("A failed payload leaves the slot inactive and returns the block"), !Table.IsActive(3) && Source.NumBlocks == 0 && Table.HasPendingSlotChanges());

		Consumer.bFailCreation = false;
		Consumer.ApplyRequested(Table, Source, 6);
		TestTrue(TEXT("The slot activates once its payload can be created"), Table.IsActive(3));
		Check(Table, Source, Consumer, TEXT("payload retry"));

		// Requested bits past the slot count are ignored.
		Table.SetRequested(MakeBits({ 3, 20 }, 32));
		TestFalse(TEXT("Bits past the slot count are ignored"), Table.HasPendingSlotChanges());
	}

	{
		// Persistent failure: storage exists but the payload (BLAS) never can be created.
		FFakeBlockSource Source(8);
		FFakeConsumer Consumer;
		Consumer.bFailCreation = true;
		FSkinningCacheSlotTable Table(BlockSize);
		Consumer.SetNumSlots(Table, 4, 0);
		Table.SetRequested(MakeBits({ 0, 1 }, 4));

		for (uint32 Frame = 1; Frame <= 16; ++Frame)
		{
			Consumer.ApplyRequested(Table, Source, Frame);
		}

		Check(Table, Source, Consumer, TEXT("persistent failure"));
		TestEqual(TEXT("Persistent failures retry with exponential backoff (frames 1, 2, 4, 8, 16)"), Source.NumAllocateCalls, 5);
		TestEqual(TEXT("Every failed attempt returns its block"), Source.NumBlocks, 0);

		for (uint32 Frame = 17; Frame <= 400; ++Frame)
		{
			Consumer.ApplyRequested(Table, Source, Frame);
		}
		TestEqual(TEXT("The backoff is capped"), Table.GetActivationBackoff(), FSkinningCacheSlotTable::MaxActivationBackoff);

		// Deactivations are never delayed by the backoff.
		Consumer.bFailCreation = false;
		FFakeBlockSource OkSource(8);
		FSkinningCacheSlotTable Active(BlockSize);
		Consumer.SetNumSlots(Active, 4, 0);
		Active.SetRequested(MakeBits({ 0 }, 4));
		Consumer.ApplyRequested(Active, OkSource, 1);
		OkSource.MaxBlocks = 1;
		Active.SetRequested(MakeBits({ 1, 2 }, 4));
		Consumer.ApplyRequested(Active, OkSource, 2);
		// Same frame as the failure: slot 1 deactivates, slot 2 reuses its pair, slot 3 still needs a new block.
		Active.SetRequested(MakeBits({ 2, 3 }, 4));
		Consumer.ApplyRequested(Active, OkSource, 2);
		TestTrue(TEXT("Deactivations and pair reuse apply during a backoff"), !Active.IsActive(1) && Active.IsActive(2) && !Active.IsActive(3) && Active.GetActivationBackoff() > 0);
		Check(Active, OkSource, Consumer, TEXT("deactivate during backoff"));

		// Retired pairs need no allocation, so the backoff does not delay reusing them; nothing is missing afterwards.
		Active.SetRequested(MakeBits({ 3 }, 4));
		Consumer.ApplyRequested(Active, OkSource, 2);
		TestTrue(TEXT("Retired pairs are reused during a backoff"), Active.IsActive(3));
		TestEqual(TEXT("The backoff resets once no requested slot is missing"), Active.GetActivationBackoff(), 0u);

		// A failure, then a requested set the active slots already cover: no reconcile runs, the backoff still resets.
		OkSource.MaxBlocks = 0;
		Active.SetRequested(MakeBits({ 1, 3 }, 4));
		Consumer.ApplyRequested(Active, OkSource, 3);
		TestTrue(TEXT("The failed activation leaves a backoff"), Active.GetActivationBackoff() > 0);
		Active.SetRequested(MakeBits({ 3 }, 4));
		TestTrue(TEXT("A covered requested set needs no reconcile and clears the backoff"), !Active.HasPendingSlotChanges() && Active.GetActivationBackoff() == 0);
		Check(Active, OkSource, Consumer, TEXT("backoff reset"));
	}

	for (const FString& Error : Errors)
	{
		AddError(Error);
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
