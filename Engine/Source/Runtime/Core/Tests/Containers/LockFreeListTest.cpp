// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_TESTS

#include "Containers/LockFreeList.h"

#include "Containers/Array.h"
#include "CoreGlobals.h"
#include "HAL/PlatformProcess.h"
#include "HAL/Thread.h"
#include "HAL/UnrealMemory.h"
#include "Sanitizer/RaceDetector.h"
#include "Tests/TestHarnessAdapter.h"

#include <atomic>

namespace UE::LockFreeListTest
{

/** Counters owned by a test and observed through FCountingAllocator; must outlive any container using them. */
struct FAllocationCounters
{
	std::atomic<int32> LiveAllocations{ 0 };
	std::atomic<int32> TotalMallocs{ 0 };
};

/**
 * Instance-based allocator that counts outstanding allocations so tests can assert both that batches are allocated
 * only when expected and that all memory is freed when the container is destroyed. It forwards to FMemory and records
 * activity in an externally-owned FAllocationCounters. The container moves in a copy of the allocator, so the
 * referenced counters must outlive the container.
 */
class FCountingAllocator
{
public:
	explicit FCountingAllocator(FAllocationCounters& InCounters)
		: Counters(&InCounters)
	{
	}

	void* Malloc(SIZE_T Size, uint32 Alignment)
	{
		Counters->LiveAllocations.fetch_add(1, std::memory_order_relaxed);
		Counters->TotalMallocs.fetch_add(1, std::memory_order_relaxed);
		return FMemory::Malloc(Size, Alignment);
	}

	void Free(void* Ptr)
	{
		if (Ptr)
		{
			Counters->LiveAllocations.fetch_sub(1, std::memory_order_relaxed);
		}
		FMemory::Free(Ptr);
	}

private:
	FAllocationCounters* Counters = nullptr;
};

/** The payload type stored in the container under test. Its address is what we push and verify on pop. */
struct FTestItem
{
	int32 Value = 0;
};

} // namespace UE::LockFreeListTest

TEST_CASE_NAMED(FDynamicLockFreePointerListSingleThreadedTest, "System::Core::Containers::DynamicLockFreePointerList::SingleThreaded", "[Core][Containers][DynamicLockFreePointerList]")
{
	using namespace UE::LockFreeListTest;

	SECTION("PopEmptyReturnsNull")
	{
		TDynamicLockFreePointerListLIFO<FTestItem, UE::LockFreeList::FMemoryWrapper, 8, 0> List;
		CHECK(List.Pop() == nullptr);
		CHECK(List.Pop() == nullptr);
	}

	SECTION("PushPopLIFOOrder")
	{
		TDynamicLockFreePointerListLIFO<FTestItem, UE::LockFreeList::FMemoryWrapper, 8, 0> List;
		FTestItem A;
		FTestItem B;
		FTestItem C;

		List.Push(&A);
		List.Push(&B);
		List.Push(&C);

		// Last-In-First-Out.
		CHECK(List.Pop() == &C);
		CHECK(List.Pop() == &B);
		CHECK(List.Pop() == &A);
		CHECK(List.Pop() == nullptr);
	}

	SECTION("InterleavedPushPop")
	{
		TDynamicLockFreePointerListLIFO<FTestItem, UE::LockFreeList::FMemoryWrapper, 8, 0> List;
		FTestItem A;
		FTestItem B;
		FTestItem C;
		FTestItem D;

		List.Push(&A);
		List.Push(&B);
		CHECK(List.Pop() == &B);
		List.Push(&C);
		List.Push(&D);
		CHECK(List.Pop() == &D);
		CHECK(List.Pop() == &C);
		CHECK(List.Pop() == &A);
		CHECK(List.Pop() == nullptr);
	}

	SECTION("ZeroInitialElementCountAllocatesOnFirstPush")
	{
		FAllocationCounters Counters;
		{
			// No inline storage: construction must not allocate, but the first Push has to allocate a batch.
			TDynamicLockFreePointerListLIFO<FTestItem, FCountingAllocator, 0, 0> List(/*InBatchCount*/ 4, FCountingAllocator(Counters));
			CHECK(Counters.TotalMallocs.load() == 0);

			FTestItem A;
			List.Push(&A);
			CHECK(Counters.TotalMallocs.load() >= 1);
			CHECK(List.Pop() == &A);
			CHECK(List.Pop() == nullptr);
		}
		// Everything allocated must be freed when the container is destroyed.
		CHECK(Counters.LiveAllocations.load() == 0);
	}
}

TEST_CASE_NAMED(FDynamicLockFreePointerListAllocationTest, "System::Core::Containers::DynamicLockFreePointerList::AllocationBehavior", "[Core][Containers][DynamicLockFreePointerList]")
{
	using namespace UE::LockFreeListTest;

	constexpr int32 InitialElementCount = 8;

	FAllocationCounters Counters;
	{
		TDynamicLockFreePointerListLIFO<FTestItem, FCountingAllocator, InitialElementCount, 0> List(/*InBatchCount*/ 4, FCountingAllocator(Counters));

		// The inline initial batch means construction performs no heap allocation.
		CHECK(Counters.TotalMallocs.load() == 0);

		TArray<FTestItem> Items;
		Items.SetNum(InitialElementCount + 1);
		for (int32 Index = 0; Index < Items.Num(); ++Index)
		{
			Items[Index].Value = Index;
		}

		// The first InitialElementCount pushes are satisfied from the inline nodes, so still no allocation.
		for (int32 Index = 0; Index < InitialElementCount; ++Index)
		{
			List.Push(&Items[Index]);
		}
		CHECK(Counters.TotalMallocs.load() == 0);

		// One more push exhausts the inline nodes and must allocate a batch.
		List.Push(&Items[InitialElementCount]);
		CHECK(Counters.TotalMallocs.load() >= 1);

		// Drain the whole container and confirm we recover the items we pushed.
		TArray<int32> SeenCount;
		SeenCount.SetNumZeroed(Items.Num());
		int32 TotalPopped = 0;
		for (FTestItem* Item = List.Pop(); Item != nullptr; Item = List.Pop())
		{
			const int32 Index = static_cast<int32>(Item - Items.GetData());
			REQUIRE(Index >= 0);
			REQUIRE(Index < Items.Num());
			++SeenCount[Index];
			++TotalPopped;
		}
		CHECK(TotalPopped == Items.Num());

		bool bEachSeenExactlyOnce = true;
		for (int32 Count : SeenCount)
		{
			bEachSeenExactlyOnce &= (Count == 1);
		}
		CHECK(bEachSeenExactlyOnce);
	}
	// No leaks after destruction.
	CHECK(Counters.LiveAllocations.load() == 0);
}

TEST_CASE_NAMED(FDynamicLockFreePointerListCounterExhaustionTest, "System::Core::Containers::DynamicLockFreePointerList::CounterExhaustion", "[Core][Containers][DynamicLockFreePointerList]")
{
	using namespace UE::LockFreeListTest;

	// Each Pop increments the ABA counter carried by the reused link node. Since the counter is only a few bits
	// (MaxCounterValue == 15), a node is parked in the exhausted pool after 16 pops, and once all of the inline
	// nodes are parked the next Push must drain them back under the unique lock. With InitialElementCount >=
	// BatchCount, that drain refills the pool without ever allocating from the heap, so this repeated single-item
	// cycle exercises the exhaustion + drain paths while asserting no allocation occurs.
	constexpr int32 InitialElementCount = 8;

	FAllocationCounters Counters;
	{
		// BatchCount of 4 is <= InitialElementCount, so draining the exhausted pool always refills enough nodes
		// and no heap allocation is needed.
		TDynamicLockFreePointerListLIFO<FTestItem, FCountingAllocator, InitialElementCount, 0> List(/*InBatchCount*/ 4, FCountingAllocator(Counters));
		CHECK(Counters.TotalMallocs.load() == 0);

		FTestItem Item;
		// Enough cycles to exhaust and drain every inline node several times over.
		constexpr int32 NumCycles = InitialElementCount * 16 * 4;
		bool bAllRoundTripped = true;
		for (int32 Cycle = 0; Cycle < NumCycles; ++Cycle)
		{
			List.Push(&Item);
			bAllRoundTripped &= (List.Pop() == &Item);
		}
		CHECK(bAllRoundTripped);
		CHECK(List.Pop() == nullptr);

		// The exhausted nodes are recycled by the drain, so no heap allocation is ever required.
		CHECK(Counters.TotalMallocs.load() == 0);
	}
	CHECK(Counters.LiveAllocations.load() == 0);
}

TEST_CASE_NAMED(FDynamicLockFreePointerListConcurrentPushThenPopTest, "System::Core::Containers::DynamicLockFreePointerList::ConcurrentPushThenPop", "[Core][Containers][DynamicLockFreePointerList]")
{
	using namespace UE::LockFreeListTest;

	if (!FPlatformProcess::SupportsMultithreading())
	{
		return;
	}

	constexpr int32 NumThreads = 4;
	const int32 PerThread = GIsBuildMachine ? 1000 : 4000;
	const int32 TotalItems = NumThreads * PerThread;

	TDynamicLockFreePointerListLIFO<FTestItem, UE::LockFreeList::FMemoryWrapper, 128, PLATFORM_CACHE_LINE_SIZE> List;

	// Stable, contiguous backing storage; sized once so element addresses never move.
	TArray<FTestItem> Items;
	Items.SetNum(TotalItems);
	for (int32 Index = 0; Index < TotalItems; ++Index)
	{
		Items[Index].Value = Index;
	}

	// Watch the concurrent phases with the race detector when built with instrumentation; a no-op otherwise.
#if USING_INSTRUMENTATION
	UE::Sanitizer::RaceDetector::FRaceDetectorScope RaceDetectorScope;
#endif

	// Phase 1: every thread concurrently pushes its own disjoint range of items.
	{
		TArray<FThread> Threads;
		Threads.Reserve(NumThreads);
		for (int32 ThreadIndex = 0; ThreadIndex < NumThreads; ++ThreadIndex)
		{
			Threads.Emplace(TEXT("LockFreeListPush"), [&List, &Items, PerThread, ThreadIndex]
			{
				const int32 Begin = ThreadIndex * PerThread;
				for (int32 Index = 0; Index < PerThread; ++Index)
				{
					List.Push(&Items[Begin + Index]);
				}
			});
		}
		for (FThread& Thread : Threads)
		{
			Thread.Join();
		}
	}

	// Phase 2: every thread concurrently pops PerThread items into its own output array (no shared writes).
	// All items were pushed in Phase 1 and total pops == total pushes, so every Pop eventually succeeds.
	TArray<TArray<FTestItem*>> PoppedByThread;
	PoppedByThread.SetNum(NumThreads);
	{
		TArray<FThread> Threads;
		Threads.Reserve(NumThreads);
		for (int32 ThreadIndex = 0; ThreadIndex < NumThreads; ++ThreadIndex)
		{
			Threads.Emplace(TEXT("LockFreeListPop"), [&List, &PoppedByThread, PerThread, ThreadIndex]
			{
				TArray<FTestItem*>& Out = PoppedByThread[ThreadIndex];
				Out.Reserve(PerThread);
				for (int32 Index = 0; Index < PerThread; ++Index)
				{
					FTestItem* Item = List.Pop();
					while (Item == nullptr)
					{
						FPlatformProcess::YieldThread();
						Item = List.Pop();
					}
					Out.Add(Item);
				}
			});
		}
		for (FThread& Thread : Threads)
		{
			Thread.Join();
		}
	}

	CHECK(List.Pop() == nullptr);

	// Verify a bijection between pushed and popped: every item came back exactly once.
	TArray<int32> SeenCount;
	SeenCount.SetNumZeroed(TotalItems);
	int32 TotalPopped = 0;
	for (const TArray<FTestItem*>& Out : PoppedByThread)
	{
		for (FTestItem* Item : Out)
		{
			REQUIRE(Item != nullptr);
			const int32 Index = static_cast<int32>(Item - Items.GetData());
			REQUIRE(Index >= 0);
			REQUIRE(Index < TotalItems);
			++SeenCount[Index];
			++TotalPopped;
		}
	}
	CHECK(TotalPopped == TotalItems);

	bool bEachSeenExactlyOnce = true;
	for (int32 Count : SeenCount)
	{
		bEachSeenExactlyOnce &= (Count == 1);
	}
	CHECK(bEachSeenExactlyOnce);
}

TEST_CASE_NAMED(FDynamicLockFreePointerListConcurrentCirculationTest, "System::Core::Containers::DynamicLockFreePointerList::ConcurrentCirculation", "[Core][Containers][DynamicLockFreePointerList]")
{
	using namespace UE::LockFreeListTest;

	if (!FPlatformProcess::SupportsMultithreading())
	{
		return;
	}

	constexpr int32 NumThreads = 4;
	constexpr int32 PoolSize = 64;
	const int32 IterationsPerThread = GIsBuildMachine ? 20000 : 100000;

	// A small pool relative to the thread count forces heavy contention and drives the ABA counters through
	// exhaustion and draining repeatedly while Push and Pop run concurrently.
	TDynamicLockFreePointerListLIFO<FTestItem, UE::LockFreeList::FMemoryWrapper, 128, PLATFORM_CACHE_LINE_SIZE> List;

	TArray<FTestItem> Items;
	Items.SetNum(PoolSize);
	for (int32 Index = 0; Index < PoolSize; ++Index)
	{
		Items[Index].Value = Index;
		List.Push(&Items[Index]);
	}

	// Watch the concurrent circulation with the race detector when built with instrumentation; a no-op otherwise.
#if USING_INSTRUMENTATION
	UE::Sanitizer::RaceDetector::FRaceDetectorScope RaceDetectorScope;
#endif

	{
		TArray<FThread> Threads;
		Threads.Reserve(NumThreads);
		for (int32 ThreadIndex = 0; ThreadIndex < NumThreads; ++ThreadIndex)
		{
			Threads.Emplace(TEXT("LockFreeListCirculate"), [&List, IterationsPerThread]
			{
				for (int32 Index = 0; Index < IterationsPerThread; ++Index)
				{
					// Pop then immediately push back whatever we got. A null result just means another thread
					// won the race for the item; keep going.
					if (FTestItem* Item = List.Pop())
					{
						List.Push(Item);
					}
				}
			});
		}
		for (FThread& Thread : Threads)
		{
			Thread.Join();
		}
	}

	// Every thread pushed back any item it popped before finishing, so the full pool must be recoverable with no
	// items lost, duplicated, or corrupted.
	TArray<int32> SeenCount;
	SeenCount.SetNumZeroed(PoolSize);
	int32 TotalRecovered = 0;
	for (FTestItem* Item = List.Pop(); Item != nullptr; Item = List.Pop())
	{
		const int32 Index = static_cast<int32>(Item - Items.GetData());
		REQUIRE(Index >= 0);
		REQUIRE(Index < PoolSize);
		++SeenCount[Index];
		++TotalRecovered;
	}
	CHECK(TotalRecovered == PoolSize);

	bool bEachSeenExactlyOnce = true;
	for (int32 Count : SeenCount)
	{
		bEachSeenExactlyOnce &= (Count == 1);
	}
	CHECK(bEachSeenExactlyOnce);
}

#endif // WITH_TESTS
