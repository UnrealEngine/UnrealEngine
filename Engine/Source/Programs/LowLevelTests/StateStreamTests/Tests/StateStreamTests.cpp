// Copyright Epic Games, Inc. All Rights Reserved.
#include "TestCommon/Initialization.h"
#include "StateStreamCreator.h"
#include "TestHarness.h"
#include "StateStreamConsumer.h"
#include "StateStreamManager.h"
#include "StateStreamProducer.h"
#include "EntityStateStream.h"
#include "StateStreamProxyAccess.h"
#include "StateStreamTestLane.h"
#include "Containers/ConcurrentPagedArray.h"
#include "HAL/IConsoleManager.h"
#include "HAL/Thread.h"
#include "Misc/ScopeExit.h"
#include "StateStreamDebugRenderer.h"

TEST_CASE("FPow2ChunkedArray", "[StateStream]")
{
	using namespace UE::StateStream::Private;

	//   0 -  15 Bucket 0  (16 entries)
	//  16 -  47 Bucket 1  (32 entries)
	//  48 - 111 Bucket 2  (64 entries)
	// 112 - 239 Bucket 3  (128 entries)
	// 240 - 495 Bucket 4  (256 entries)

	FPow2ChunkedArray<int32> Store;
	CHECK_EQUAL(Store.SkipCount, 4);
	CHECK_EQUAL(Store.BucketCount, 21);
	CHECK_EQUAL(Store.GetBucketIndex(0), 0);
	CHECK_EQUAL(Store.GetBucketIndex(15), 0);
	CHECK_EQUAL(Store.GetBucketIndex(16), 1);
	CHECK_EQUAL(Store.GetBucketIndex(47), 1);
	CHECK_EQUAL(Store.GetBucketIndex(48), 2);
	CHECK_EQUAL(Store.GetBucketIndex(111), 2);
	CHECK_EQUAL(Store.GetBucketIndex(112), 3);
	CHECK_EQUAL(Store.GetBucketIndex(16777215), Store.BucketCount - 1);

	CHECK_EQUAL(Store.GetBucketSize(0), 16);
	CHECK_EQUAL(Store.GetBucketSize(1), 32);
	CHECK_EQUAL(Store.GetBucketSize(2), 64);
	CHECK_EQUAL(Store.GetBucketSize(3), 128);

	CHECK_EQUAL(Store.GetBucketStart(0), 0);
	CHECK_EQUAL(Store.GetBucketStart(1), 16);
	CHECK_EQUAL(Store.GetBucketStart(2), 48);
	CHECK_EQUAL(Store.GetBucketStart(3), 112);
	CHECK_EQUAL(Store.GetBucketStart(4), 240);

	for (int32 Index = 0; Index != 1000; ++Index)
	{
		Store.Add(Index);
	}

	for (int32 Index = 0; Index != 1000; ++Index)
	{
		CHECK_EQUAL(Store[Index], Index);
	}

	// Bounds/publish-tolerant accessors
	CHECK_EQUAL(Store.IsValidIndex(999), true);
	CHECK_EQUAL(Store.IsValidIndex(1000), false);
	CHECK_EQUAL(Store.GetOr(500, -1), 500);
	CHECK_EQUAL(Store.GetOr(1000, -1), -1);
	CHECK_EQUAL(Store.GetPtr(1000), nullptr);

	// Deep copy: independent storage, same contents
	FPow2ChunkedArray<int32> Copy(Store);
	CHECK_EQUAL(Copy.Num(), 1000);
	CHECK_EQUAL(Copy[999], 999);
	Copy[0] = 42;
	CHECK_EQUAL(Store[0], 0);

	// Copy assign over existing contents (in-place CopyFrom path: reuses the existing buckets)
	FPow2ChunkedArray<int32> Assigned;
	Assigned.Add(7);
	const int32* AssignedBucket0 = &Assigned[0];
	Assigned = Store;
	CHECK_EQUAL(Assigned.Num(), 1000);
	CHECK_EQUAL(Assigned[123], 123);
	CHECK(&Assigned[0] == AssignedBucket0);

	// Shrinking copy assign keeps the surplus buckets, which Reset (the destructor) must still free
	FPow2ChunkedArray<int32> Small;
	Small.Add(1);
	FPow2ChunkedArray<int32> Shrunk(Store);
	Shrunk = Small;
	CHECK_EQUAL(Shrunk.Num(), 1);
	CHECK_EQUAL(Shrunk[0], 1);

	// Move: source emptied (its destructor must be a no-op: the double-free guard)
	FPow2ChunkedArray<int32> Moved(MoveTemp(Copy));
	CHECK_EQUAL(Moved.Num(), 1000);
	CHECK_EQUAL(Moved[0], 42);
	CHECK_EQUAL(Copy.Num(), 0);
	Assigned = MoveTemp(Moved);
	CHECK_EQUAL(Assigned.Num(), 1000);
	CHECK_EQUAL(Moved.Num(), 0);

	// Nested container deep copy (the FEntityAccessor::ComponentOffsets shape)
	FPow2ChunkedArray<FPow2ChunkedArray<int32>> Nested;
	FPow2ChunkedArray<int32>& Inner = Nested.AddDefaulted();
	for (int32 Index = 0; Index != 100; ++Index)
	{
		Inner.Add(Index);
	}
	FPow2ChunkedArray<FPow2ChunkedArray<int32>> NestedCopy(Nested);
	CHECK_EQUAL(NestedCopy.Num(), 1);
	CHECK_EQUAL(NestedCopy[0].Num(), 100);
	CHECK_EQUAL(NestedCopy[0][99], 99);
	NestedCopy[0][0] = 42;
	CHECK_EQUAL(Nested[0][0], 0);
}

TEST_CASE("FChunkedBitArray::ReadOnlyIntersections", "[StateStream]")
{
	using namespace UE::StateStream::Private;

	// Spans several summary words, so the walk crosses summary blocks
	constexpr int32 NumBits = 10000;
	FChunkedBitArray Multiples2;
	FChunkedBitArray Multiples3;
	FChunkedBitArray Multiples5;
	Multiples2.PadToNum(NumBits);
	Multiples3.PadToNum(NumBits);
	Multiples5.PadToNum(NumBits);
	for (int32 Index = 0; Index < NumBits; ++Index)
	{
		if (Index % 2 == 0)
		{
			Multiples2.SetBit(Index);
		}
		if (Index % 3 == 0)
		{
			Multiples3.SetBit(Index);
		}
		if (Index % 5 == 0)
		{
			Multiples5.SetBit(Index);
		}
	}
	// Emptying a word leaves its summary bit set, which the walk must step over
	for (int32 Index = 64; Index < 128; Index += 2)
	{
		Multiples2.ClearBit(Index);
	}

	int32 ExpectedNumIn23 = 0;
	TArray<int32> ExpectedIn235;
	for (int32 Index = 0; Index < NumBits; ++Index)
	{
		if (Multiples2[Index] && Multiples3[Index])
		{
			++ExpectedNumIn23;
			if (Multiples5[Index])
			{
				ExpectedIn235.Add(Index);
			}
		}
	}

	CHECK_EQUAL(Multiples2.NumSetBitsInAnd(Multiples3), ExpectedNumIn23);
	CHECK_EQUAL(Multiples3.NumSetBitsInAnd(Multiples2), ExpectedNumIn23);

	TArray<int32> VisitedIn235;
	Multiples2.ForEachSetBitInAnd(Multiples3, &Multiples5, [&VisitedIn235](int32 Index)
	{
		VisitedIn235.Add(Index);
	});
	CHECK(VisitedIn235 == ExpectedIn235);

	// Counting inside the walk's callback must not disturb the walk
	int32 NumVisited = 0;
	bool bNestedCountsMatch = true;
	Multiples2.ForEachSetBitInAnd(Multiples3, nullptr, [&Multiples2, &Multiples5, &NumVisited, &bNestedCountsMatch](int32)
	{
		++NumVisited;
		int32 NumNestedVisited = 0;
		Multiples2.ForEachSetBitInAnd(Multiples5, nullptr, [&NumNestedVisited](int32)
		{
			++NumNestedVisited;
		});
		if (NumNestedVisited != Multiples2.NumSetBitsInAnd(Multiples5) || Multiples5.NumSetBitsInAnd(Multiples2) != NumNestedVisited)
		{
			bNestedCountsMatch = false;
		}
	});
	CHECK_EQUAL(NumVisited, ExpectedNumIn23);
	CHECK(bNestedCountsMatch);
}

TEST_CASE("TConcurrentPagedArray", "[StateStream]")
{
	using namespace UE::StateStream::Private;
	using FPagedArray = TConcurrentPagedArray<int32>;
	constexpr int32 PageSize = FPagedArray::PageSize;

	FPagedArray Array;
	CHECK_EQUAL(Array.GetMaxSize(), 0);
	CHECK_EQUAL(Array[5], 0);
	CHECK_EQUAL(Array[INDEX_NONE], 0);
	CHECK_EQUAL(Array[PageSize * 4], 0);

	Array.EnsureCapacity(PageSize * 2 - 1);
	Array.SetDataValue(5, 7);
	CHECK_EQUAL(Array[5], 7);
	CHECK_EQUAL(Array.GetMaxSize(), 6);
	CHECK_EQUAL(Array.GetNumAllocatedPages(), 1);

	// Overwrites and default-valued writes count a slot at most once, so removing its value empties the page.
	Array.SetDataValue(5, 8);
	Array.SetDataValue(5, 9);
	Array.SetDataValue(PageSize + 3, 0);
	CHECK_EQUAL(Array.GetNumAllocatedPages(), 2);
	Array.RemoveAt(5);
	Array.RemoveAt(5);
	CHECK_EQUAL(Array[5], 0);
	Array.TrimEmptyPages();
	CHECK_EQUAL(Array.GetNumAllocatedPages(), 0);
	CHECK_EQUAL(Array[PageSize + 3], 0);

	Array.SetDataValue(10, 1);
	FPagedArray Copy(Array);
	Copy.SetDataValue(10, 2);
	CHECK_EQUAL(Array[10], 1);
	CHECK_EQUAL(Copy[10], 2);
	Copy = Array;
	CHECK_EQUAL(Copy[10], 1);
	CHECK_EQUAL(Copy.GetMaxSize(), Array.GetMaxSize());

	// A non-zero default is what empty slots read as, and what a page counts its values against
	FPagedArray WithDefault(INDEX_NONE);
	CHECK_EQUAL(WithDefault.GetDefaultValue(), INDEX_NONE);
	CHECK_EQUAL(WithDefault[3], INDEX_NONE);
	WithDefault.EnsureCapacity(3);
	WithDefault.SetDataValue(3, 0);
	CHECK_EQUAL(WithDefault[3], 0);
	WithDefault.RemoveAt(3);
	CHECK_EQUAL(WithDefault[3], INDEX_NONE);
	WithDefault.TrimEmptyPages();
	CHECK_EQUAL(WithDefault.GetNumAllocatedPages(), 0);
	FPagedArray DefaultCopy(WithDefault);
	CHECK_EQUAL(DefaultCopy[3], INDEX_NONE);
}

TEST_CASE("TConcurrentPagedArray::ConcurrentAccess", "[StateStream]")
{
	using namespace UE::StateStream::Private;
	constexpr int32 PageSize = TConcurrentPagedArray<int32>::PageSize;
	constexpr int32 NumPages = 64;
	constexpr int32 NumWriters = 4;

	// Page 0 is filled up front for the reader; the others are grown one at a time while writers fill disjoint
	// indices of the same pages, so the table grows under both readers and writers.
	TConcurrentPagedArray<int32> Array;
	Array.EnsureCapacity(PageSize - 1);
	for (int32 Index = 0; Index < PageSize; ++Index)
	{
		Array.SetDataValue(Index, Index + 1);
	}

	std::atomic<int32> NumCoveredPages{1};
	std::atomic<int32> NumWritersDone{0};
	std::atomic<int32> NumReadMismatches{0};

	FThread GrowerThread(TEXT("PagedArrayGrower"), [&Array, &NumCoveredPages]()
	{
		for (int32 PageIndex = 1; PageIndex < NumPages; ++PageIndex)
		{
			Array.EnsureCapacity(PageIndex * PageSize + PageSize - 1);
			NumCoveredPages.store(PageIndex + 1, std::memory_order_release);
		}
	});

	TArray<TUniquePtr<FThread>> WriterThreads;
	for (int32 WriterIndex = 0; WriterIndex < NumWriters; ++WriterIndex)
	{
		WriterThreads.Add(MakeUnique<FThread>(TEXT("PagedArrayWriter"), [&Array, &NumCoveredPages, &NumWritersDone, WriterIndex]()
		{
			for (int32 Index = PageSize + WriterIndex; Index < NumPages * PageSize; Index += NumWriters)
			{
				while (NumCoveredPages.load(std::memory_order_acquire) <= Index / PageSize)
				{
					FPlatformProcess::SleepNoStats(0.0f);
				}
				Array.SetDataValue(Index, Index + 1);
			}
			NumWritersDone.fetch_add(1, std::memory_order_release);
		}));
	}

	FThread ReaderThread(TEXT("PagedArrayReader"), [&Array, &NumWritersDone, &NumReadMismatches]()
	{
		while (NumWritersDone.load(std::memory_order_acquire) < NumWriters)
		{
			for (int32 Index = 0; Index < PageSize; ++Index)
			{
				if (Array[Index] != Index + 1)
				{
					NumReadMismatches.fetch_add(1, std::memory_order_relaxed);
				}
			}
		}
	});

	GrowerThread.Join();
	for (TUniquePtr<FThread>& WriterThread : WriterThreads)
	{
		WriterThread->Join();
	}
	ReaderThread.Join();

	CHECK_EQUAL(NumReadMismatches.load(), 0);
	CHECK_EQUAL(Array.GetNumAllocatedPages(), NumPages);
	CHECK_EQUAL(Array.GetMaxSize(), NumPages * PageSize);
	int32 NumValueMismatches = 0;
	for (int32 Index = 0; Index < NumPages * PageSize; ++Index)
	{
		if (Array[Index] != Index + 1)
		{
			++NumValueMismatches;
		}
	}
	CHECK_EQUAL(NumValueMismatches, 0);
}

TEST_CASE("TPartitionedSparseArray", "[StateStream]")
{
	using namespace UE::StateStream::Private;

	TPartitionedSparseArray<int32> Store;

	// Partition clustering: first allocation of each partition binds a fresh chunk
	const uint32 A0 = Store.Add(100, 1);
	const uint32 B0 = Store.Add(200, 2);
	CHECK_EQUAL(A0, 0u);
	CHECK_EQUAL(B0, 64u);
	CHECK_EQUAL(Store.GetPartition(A0), 1);
	CHECK_EQUAL(Store.GetPartition(B0), 2);
	CHECK_EQUAL(Store[A0], 100);
	CHECK_EQUAL(Store[B0], 200);

	// Fill partition 1's chunk; the 65th allocation carves a new chunk for the same partition
	for (int32 Index = 1; Index < 64; ++Index)
	{
		Store.Add(100 + Index, 1);
	}
	const uint32 A64 = Store.Add(999, 1);
	CHECK_EQUAL(A64, 128u);
	CHECK_EQUAL(Store.GetPartition(A64), 1);
	CHECK_EQUAL(Store.GetUsedCount(), 66u);

	// Free-slot reuse within a partition's chunk
	Store.RemoveAt(5);
	CHECK_EQUAL(Store.IsValidIndex(5), false);
	const uint32 Reused = Store.Add(555, 1);
	CHECK_EQUAL(Reused, 5u);
	CHECK_EQUAL(Store.IsValidIndex(5), true);

	// Empty-chunk recycling: partition 2's chunk fully freed, unbound, then re-bound to partition 3
	Store.RemoveAt(B0);
	CHECK_EQUAL(Store.GetPartition(B0), static_cast<int32>(INDEX_NONE));
	const uint32 C0 = Store.Add(300, 3);
	CHECK_EQUAL(C0 >> 6, 1u);
	CHECK_EQUAL(Store.GetPartition(C0), 3);

	// Default partition (id 0)
	const uint32 D0 = Store.Add(7);
	CHECK_EQUAL(Store.GetPartition(D0), 0);
}

TEST_CASE("StateStream::Store", "[StateStream]")
{
	using namespace UE::StateStream::Private;

	TStableSparseArray<int32> Store;

	for (int32 Index = 0; Index != 1000; ++Index)
	{
		Store.Add(Index);
	}
	CHECK_EQUAL(Store.GetUsedCount(), 1000);

	for (int32 Index = 0; Index != 1000; ++Index)
	{
		CHECK_EQUAL(Store[Index], Index);
	}

	Store.RemoveAt(100);
	Store.RemoveAt(101);

	CHECK_EQUAL(Store.GetUsedCount(), 998);
	CHECK_EQUAL(Store.Add(1234), 101);
	CHECK_EQUAL(Store.Add(1235), 100);
	CHECK_EQUAL(Store.GetUsedCount(), 1000);
	CHECK_EQUAL(Store[100], 1235);
	CHECK_EQUAL(Store[101], 1234);
	CHECK_EQUAL(Store.Add(1235), 1000);
	CHECK_EQUAL(Store.GetUsedCount(), 1001);
	CHECK_EQUAL(Store[1000], 1235);
}

TEST_CASE("StateStream::StoreRecycle", "[StateStream]")
{
	using namespace UE::StateStream::Private;

	// Recycle mode: freed slots keep their elements constructed so re-adding assigns into the parked
	// payload's heap capacity. This is what makes the ComponentState store allocation-free in steady
	// state; the capacity-reuse assertion below is the load-bearing one.
	TStableSparseArray<TPair<TArray<int32>, int32>, true /*bRecycleElements*/> Store;

	// Fill a slot with a payload that owns heap memory
	const uint32 Index = Store.EmplaceAndInit([](TPair<TArray<int32>, int32>& Slot)
	{
		Slot.Key.SetNum(100);
		Slot.Key[0] = 42;
		Slot.Value = 7;
	});
	CHECK_EQUAL(Store.GetUsedCount(), 1);
	CHECK_EQUAL(Store[Index].Key[0], 42);
	const int32* OriginalData = Store[Index].Key.GetData();

	// Free it: the element must stay constructed (index parked, not destructed)
	Store.RemoveAt(Index);
	CHECK_EQUAL(Store.GetUsedCount(), 0);
	CHECK_EQUAL(Store.IsValidIndex(Index), false);

	// Re-emplace with a SMALLER payload via copy-assign: the slot index comes back AND the parked
	// heap block is reused (same data pointer, so no allocation happened).
	TArray<int32> Smaller;
	Smaller.SetNum(50);
	Smaller[0] = 43;
	const uint32 ReusedIndex = Store.EmplaceAndInit([&Smaller](TPair<TArray<int32>, int32>& Slot)
	{
		Slot.Key = Smaller;
		Slot.Value = 8;
	});
	CHECK_EQUAL(ReusedIndex, Index);
	CHECK_EQUAL(Store.GetUsedCount(), 1);
	CHECK_EQUAL(Store.IsValidIndex(Index), true);
	CHECK_EQUAL(Store[Index].Key.Num(), 50);
	CHECK_EQUAL(Store[Index].Key[0], 43);
	CHECK_EQUAL(Store[Index].Value, 8);
	CHECK(Store[Index].Key.GetData() == OriginalData);

	// Move-assign path (Emplace with a temp): correct values; the slot adopts the source allocation
	TArray<int32> Moved;
	Moved.SetNum(10);
	Moved[0] = 44;
	Store.RemoveAt(Index);
	const uint32 MovedIndex = Store.Emplace(MakeTuple(MoveTemp(Moved), 9));
	CHECK_EQUAL(MovedIndex, Index);
	CHECK_EQUAL(Store[Index].Key[0], 44);
	CHECK_EQUAL(Store[Index].Value, 9);

	// LIFO reuse across several slots + fresh growth beyond the free stack
	const uint32 IndexA = Store.EmplaceAndInit([](TPair<TArray<int32>, int32>& Slot) { Slot.Key.SetNum(1); Slot.Value = 1; });
	const uint32 IndexB = Store.EmplaceAndInit([](TPair<TArray<int32>, int32>& Slot) { Slot.Key.SetNum(1); Slot.Value = 2; });
	Store.RemoveAt(IndexA);
	Store.RemoveAt(IndexB);
	CHECK_EQUAL(Store.EmplaceAndInit([](TPair<TArray<int32>, int32>& Slot) { Slot.Value = 3; }), IndexB);
	CHECK_EQUAL(Store.EmplaceAndInit([](TPair<TArray<int32>, int32>& Slot) { Slot.Value = 4; }), IndexA);
	CHECK_EQUAL(Store.GetUsedCount(), 3);
}

/** Second producer type used to check that a lane lists only the creators declaring it. Any empty struct works
 *  as a producer type. */
struct FOtherTestProducerType {};

TEST_CASE("StateStreamCreator", "[StateStream]")
{
	using namespace UE::StateStream;
	using namespace UE::StateStream::Private;

	TArray<uint32> CreatedIds;

	// Captureless: converts to the FGetProducerTypeIdFunction function pointer the creator stores.
	auto TestLane = []() -> uint32 { return GetProducerTypeId<FTestProducerType>(); };
	auto OtherLane = []() -> uint32 { return GetProducerTypeId<FOtherTestProducerType>(); };

	// Declared out of id order, to check the list sorts them whatever the static init order.
	FStateStreamCreator Creator1(1, TestLane, [&CreatedIds]() -> IStateStream* { CreatedIds.Add(1); return nullptr; });
	FStateStreamCreator Creator2(3, TestLane, [&CreatedIds]() -> IStateStream* { CreatedIds.Add(3); return nullptr; });
	FStateStreamCreator Creator3(2, TestLane, [&CreatedIds]() -> IStateStream* { CreatedIds.Add(2); return nullptr; });
	FStateStreamCreator Creator4(0, TestLane, [&CreatedIds]() -> IStateStream* { CreatedIds.Add(0); return nullptr; });
	FStateStreamCreator Creator5(4, TestLane, [&CreatedIds]() -> IStateStream* { CreatedIds.Add(4); return nullptr; });
	FStateStreamCreator Creator6(5, OtherLane, [&CreatedIds]() -> IStateStream* { CreatedIds.Add(5); return nullptr; });

	// Each lane lists its own declarations in id order, and declaring creates nothing.
	TArray<uint32> TestLaneIds;
	FStateStreamCreator::GetDeclaredStreamIds(TestLane(), TestLaneIds);
	CHECK(TestLaneIds == TArray<uint32>({0, 1, 2, 3, 4}));

	TArray<uint32> OtherLaneIds;
	FStateStreamCreator::GetDeclaredStreamIds(OtherLane(), OtherLaneIds);
	CHECK(OtherLaneIds == TArray<uint32>({5}));
	CHECK(CreatedIds.IsEmpty());

	uint32 LaneId = 0;
	CHECK(FStateStreamCreator::FindDeclaredLaneId(5, LaneId));
	CHECK_EQUAL(LaneId, OtherLane());
	CHECK_FALSE(FStateStreamCreator::FindDeclaredLaneId(6, LaneId));

	// Creating runs only the matching declaration; an undeclared id creates nothing.
	CHECK(FStateStreamCreator::CreateStateStream(3) == nullptr);
	CHECK(CreatedIds == TArray<uint32>({3}));
	CHECK(FStateStreamCreator::CreateStateStream(6) == nullptr);
	CHECK(CreatedIds == TArray<uint32>({3}));
}
namespace UE::StateStream
{
	/** State stream base entity */
	struct FStateStreamBaseEntity
	{
		FStateStreamBaseEntity() {}
		static inline constexpr const TCHAR* DebugName = TEXT("StateStreamBaseEntity");

		uint32 EntityIndex = 0;
	};

	/** A second entity type, so two streams can be registered at once: a stream is looked up by its
	 *  entity type's id, so two streams of the SAME entity type would collide. */
	struct FStateStreamSecondEntity
	{
		FStateStreamSecondEntity() {}
		static inline constexpr const TCHAR* DebugName = TEXT("StateStreamSecondEntity");

		uint32 EntityIndex = 0;
	};

	/** State stream base component */
	template<typename ComponentType, int32 Id>
	struct TStateStreamBaseComponent
	{
		TStateStreamBaseComponent() : ComponentData(0) {}
		TStateStreamBaseComponent(const ComponentType& InComponentData) : ComponentData(InComponentData)
		{}
		
		static inline constexpr const TCHAR* DebugName = TEXT("FStateStreamBaseComponent");
		
		ComponentType ComponentData;
	};
	
	template<typename ComponentType, int32 Id>
	FORCEINLINE void StateStreamInterpolate(const FStateStreamInterpolateContext& Context, TStateStreamBaseComponent<ComponentType, Id>& Out, 
		const TStateStreamBaseComponent<ComponentType, Id>& From, const TStateStreamBaseComponent<ComponentType, Id>& To)
	{
		StateStreamInterpolate(Context, Out.ComponentData, From.ComponentData, To.ComponentData);
	}
}

TEST_CASE("StateStream::EntitySetup", "[StateStream]")
{
	UE::StateStream::TEntityStateStream<UE::StateStream::FStateStreamBaseEntity>* StateStreamPtr = new UE::StateStream::TEntityStateStream<UE::StateStream::FStateStreamBaseEntity>();
	UE::StateStream::TEntityStateStream<UE::StateStream::FStateStreamBaseEntity>& StateStream = *StateStreamPtr;
	TSharedPtr<UE::StateStream::FStateStreamManager, ESPMode::ThreadSafe> ManagerPtr = MakeShared<UE::StateStream::FStateStreamManager>();
	UE::StateStream::FStateStreamManager& ManagerImpl = *ManagerPtr;

	ManagerImpl.RegisterStateStream<FTestProducerType>(StateStreamPtr);
	UE::StateStream::FStateStreamProducer Producer(ManagerPtr, FTestProducerType());
	// Single-threaded test: the consumer takes delivery of published ticks at BeginFrame, which on one
	// thread is the same instant the producer closed them.
	UE::StateStream::FStateStreamConsumer Consumer(ManagerPtr, UE::StateStream::GetConsumerTypeId<FTestConsumerType>());
	Consumer.AddStateStream(StateStreamPtr);
	
	using FComponentTypeA = UE::StateStream::TStateStreamBaseComponent<float,3>;
	using FComponentTypeB = UE::StateStream::TStateStreamBaseComponent<float,6>;
	using FComponentTypeC = UE::StateStream::TStateStreamBaseComponent<float,12>;
	using FComponentTypeD = UE::StateStream::TStateStreamBaseComponent<float,34>;
	
	auto CheckComponentMask = [](const UE::StateStream::TStateStreamHandle<UE::StateStream::FStateStreamBaseEntity>& EntityHandle, 
		const bool bModifiedA, const bool bModifiedB, const bool bModifiedC, const bool bModifiedD, 
		const bool bValidA, const bool bValidB, const bool bValidC, const bool bValidD)
		{
			CHECK_EQUAL((EntityHandle.IsComponentDirty<FComponentTypeA, UE::StateStream::EComponentTickType::Newest>()), bModifiedA);
			CHECK_EQUAL((EntityHandle.IsComponentDirty<FComponentTypeB, UE::StateStream::EComponentTickType::Newest>()), bModifiedB);
			CHECK_EQUAL((EntityHandle.IsComponentDirty<FComponentTypeC, UE::StateStream::EComponentTickType::Newest>()), bModifiedC);
			CHECK_EQUAL((EntityHandle.IsComponentDirty<FComponentTypeD, UE::StateStream::EComponentTickType::Newest>()), bModifiedD);
	
			CHECK_EQUAL((EntityHandle.IsComponentValid<FComponentTypeA, UE::StateStream::EComponentTickType::Newest>()), bValidA);
			CHECK_EQUAL((EntityHandle.IsComponentValid<FComponentTypeB, UE::StateStream::EComponentTickType::Newest>()), bValidB);
			CHECK_EQUAL((EntityHandle.IsComponentValid<FComponentTypeC, UE::StateStream::EComponentTickType::Newest>()), bValidC);
			CHECK_EQUAL((EntityHandle.IsComponentValid<FComponentTypeD, UE::StateStream::EComponentTickType::Newest>()), bValidD);
		};
	
	// Tick 1
	
	Producer.BeginProducerTick();
	auto EntityHandleA = GetProducerProxy(StateStream).AddEntityData(UE::StateStream::FStateStreamBaseEntity());
	EntityHandleA.SetComponentData(FComponentTypeA(1.0f));
	EntityHandleA.SetComponentData(FComponentTypeB(2.0f));
	Producer.EndProducerTick(10);
	
	CHECK_EQUAL(GetProducerProxy(StateStream).NumStoredEntities(), 1);
	CHECK(EntityHandleA.IsEntityValid());
	
	CHECK_EQUAL((GetProducerProxy(StateStream).NumStoredComponents<FComponentTypeA>()), 1);
	CHECK_EQUAL((GetProducerProxy(StateStream).NumStoredComponents<FComponentTypeB>()), 1);
	
	CHECK(!GetProducerProxy(StateStream).GetProducerTick<UE::StateStream::EComponentTickType::Newest>()->PrevTick);

	CHECK_EQUAL(GetProducerProxy(StateStream).GetProducerTick<UE::StateStream::EComponentTickType::Newest>()->TickIndex, 1);
	CHECK_EQUAL(GetProducerProxy(StateStream).GetProducerTick<UE::StateStream::EComponentTickType::Newest>()->TickTime, 10.0f);
	
	CheckComponentMask(EntityHandleA, true, true, false, false, true, true, false, false);
	
	// Tick 2
	
	Producer.BeginProducerTick();
	auto EntityHandleB = GetProducerProxy(StateStream).AddEntityData(UE::StateStream::FStateStreamBaseEntity());
	auto EntityHandleC = GetProducerProxy(StateStream).AddEntityData(UE::StateStream::FStateStreamBaseEntity());
	EntityHandleA.SetComponentData(FComponentTypeA(3.0f));
	EntityHandleB.SetComponentData(FComponentTypeC(1.0f));
	Producer.EndProducerTick(100);
	
	CHECK_EQUAL(GetProducerProxy(StateStream).NumStoredEntities(), 3);
	CHECK(EntityHandleB.IsEntityValid());
	CHECK(EntityHandleC.IsEntityValid());
	
	CHECK_EQUAL((GetProducerProxy(StateStream).NumStoredComponents<FComponentTypeA>()), 2);
	CHECK_EQUAL((GetProducerProxy(StateStream).NumStoredComponents<FComponentTypeB>()), 1);
	CHECK_EQUAL((GetProducerProxy(StateStream).NumStoredComponents<FComponentTypeC>()), 1);
	
	CHECK(GetProducerProxy(StateStream).GetProducerTick<UE::StateStream::EComponentTickType::Newest>()->PrevTick.IsValid());

	CHECK_EQUAL(GetProducerProxy(StateStream).GetProducerTick<UE::StateStream::EComponentTickType::Newest>()->TickIndex, 2);
	CHECK_EQUAL(GetProducerProxy(StateStream).GetProducerTick<UE::StateStream::EComponentTickType::Newest>()->TickTime, 100.0f);
	
	CheckComponentMask(EntityHandleA, true, false, false, false, true, true, false, false);
	CheckComponentMask(EntityHandleB, false, false, true, false, false, false, true, false);
	CheckComponentMask(EntityHandleC, false, false, false, false, false, false, false, false);
	
	// Tick 3
	
	Producer.BeginProducerTick();
	auto EntityHandleD = GetProducerProxy(StateStream).AddEntityData(UE::StateStream::FStateStreamBaseEntity());
	EntityHandleD.SetComponentData(FComponentTypeB(1.0f));
	EntityHandleC.SetComponentData(FComponentTypeD(5.0f));
	Producer.EndProducerTick(200);
	
	CHECK_EQUAL(GetProducerProxy(StateStream).NumStoredEntities(), 4);
	CHECK(EntityHandleD.IsEntityValid());
	
	CHECK_EQUAL((GetProducerProxy(StateStream).NumStoredComponents<FComponentTypeA>()), 2);
	CHECK_EQUAL((GetProducerProxy(StateStream).NumStoredComponents<FComponentTypeB>()), 2);
	CHECK_EQUAL((GetProducerProxy(StateStream).NumStoredComponents<FComponentTypeC>()), 1);
	CHECK_EQUAL((GetProducerProxy(StateStream).NumStoredComponents<FComponentTypeD>()), 1);
	
	CHECK(GetProducerProxy(StateStream).GetProducerTick<UE::StateStream::EComponentTickType::Newest>()->PrevTick.IsValid());
	
	CHECK_EQUAL(GetProducerProxy(StateStream).GetProducerTick<UE::StateStream::EComponentTickType::Newest>()->TickIndex, 3);
	CHECK_EQUAL(GetProducerProxy(StateStream).GetProducerTick<UE::StateStream::EComponentTickType::Newest>()->TickTime, 200.0f);
	
	CheckComponentMask(EntityHandleA, false, false, false, false, true, true, false, false);
	CheckComponentMask(EntityHandleB, false, false, false, false, false, false, true, false);
	CheckComponentMask(EntityHandleC, false, false, false, true, false, false, false, true);
	CheckComponentMask(EntityHandleD, false, true, false, false, false, true, false, false);
	
	CHECK_EQUAL(GetProducerProxy(StateStream).NumProducerTicks(), 3);
	CHECK_EQUAL(GetConsumerProxy(StateStream).NumStoredComponents<FComponentTypeA>(), 0);
	CHECK_EQUAL(GetConsumerProxy(StateStream).NumStoredComponents<FComponentTypeB>(), 0);
	CHECK_EQUAL(GetConsumerProxy(StateStream).NumStoredComponents<FComponentTypeC>(), 0);
	CHECK_EQUAL(GetConsumerProxy(StateStream).NumStoredComponents<FComponentTypeD>(), 0);
	
	// Interpolate 1
	
	Consumer.BeginConsumerFrame(5.0f);
	Consumer.EndConsumerFrame();
	
	CHECK_EQUAL(GetProducerProxy(StateStream).NumProducerTicks(), 3);
	CHECK_EQUAL(GetProducerProxy(StateStream).NumStoredComponents<FComponentTypeA>(), 2);
	CHECK_EQUAL(GetProducerProxy(StateStream).NumStoredComponents<FComponentTypeB>(), 2);
	CHECK_EQUAL(GetProducerProxy(StateStream).NumStoredComponents<FComponentTypeC>(), 1);
	CHECK_EQUAL(GetProducerProxy(StateStream).NumStoredComponents<FComponentTypeD>(), 1);
	
	// Render-side stored counts reflect MATERIALIZED interpolation copies only: values taken verbatim
	// from one keyframe (endpoint/creation/pick-last cases) ALIAS the game slot and store nothing
	// render-side. At t=5 (before the first keyframe) everything snaps -> all aliased, none stored.
	// Data correctness is asserted separately via GetComponentData (which reads through aliases).
	CHECK_EQUAL(GetConsumerProxy(StateStream).NumStoredComponents<FComponentTypeA>(), 0);
	CHECK_EQUAL(GetConsumerProxy(StateStream).NumStoredComponents<FComponentTypeB>(), 0);
	CHECK_EQUAL(GetConsumerProxy(StateStream).NumStoredComponents<FComponentTypeC>(), 0);
	CHECK_EQUAL(GetConsumerProxy(StateStream).NumStoredComponents<FComponentTypeD>(), 0);

	// Interpolate 2
	
	Consumer.BeginConsumerFrame(55.0f);
	Consumer.EndConsumerFrame();
	
	CHECK_EQUAL(GetProducerProxy(StateStream).NumStoredComponents<FComponentTypeA>(), 2);
	CHECK_EQUAL(GetProducerProxy(StateStream).NumStoredComponents<FComponentTypeB>(), 2);
	CHECK_EQUAL(GetProducerProxy(StateStream).NumStoredComponents<FComponentTypeC>(), 1);
	CHECK_EQUAL(GetProducerProxy(StateStream).NumStoredComponents<FComponentTypeD>(), 1);
	
	// A and B genuinely blend between the t=10 and t=100 keyframes -> materialized; C was created on
	// the t=100 keyframe (no previous) -> snap -> aliased, not stored.
	CHECK_EQUAL(GetConsumerProxy(StateStream).NumStoredComponents<FComponentTypeA>(), 1);
	CHECK_EQUAL(GetConsumerProxy(StateStream).NumStoredComponents<FComponentTypeB>(), 1);
	CHECK_EQUAL(GetConsumerProxy(StateStream).NumStoredComponents<FComponentTypeC>(), 0);
	CHECK_EQUAL(GetConsumerProxy(StateStream).NumStoredComponents<FComponentTypeD>(), 0);

	CHECK_EQUAL(GetConsumerProxy(StateStream).GetConsumerTick<UE::StateStream::EComponentTickType::Oldest>()->NextTick,
	  GetProducerProxy(StateStream).GetProducerTick<UE::StateStream::EComponentTickType::Newest>()->PrevTick);
	CHECK_EQUAL(GetConsumerProxy(StateStream).GetConsumerTick<UE::StateStream::EComponentTickType::Interpolated>(),
	  GetProducerProxy(StateStream).GetProducerTick<UE::StateStream::EComponentTickType::Newest>()->PrevTick);
	
	CHECK_EQUAL(GetConsumerProxy(StateStream).GetInterpolatedTime(), 55.0f);
	CHECK_EQUAL(GetConsumerProxy(StateStream).GetComponentData<FComponentTypeA>(EntityHandleA.GetEntityIndex()).ComponentData, 2.0f);
	
	CHECK_EQUAL(GetConsumerProxy(StateStream).NumValidComponents<FComponentTypeA>(), 1);
	CHECK_EQUAL(GetConsumerProxy(StateStream).NumDirtyComponents<FComponentTypeA>(), 1);
	
	CHECK_EQUAL(GetConsumerProxy(StateStream).NumValidComponents<FComponentTypeB>(), 1);
	CHECK_EQUAL(GetConsumerProxy(StateStream).NumDirtyComponents<FComponentTypeB>(), 1);
	
	CHECK_EQUAL(GetConsumerProxy(StateStream).NumValidComponents<FComponentTypeC>(), 1);
	CHECK_EQUAL(GetConsumerProxy(StateStream).NumDirtyComponents<FComponentTypeC>(), 1);
	
	CHECK_EQUAL(GetConsumerProxy(StateStream).NumValidComponents<FComponentTypeD>(), 0);
	CHECK_EQUAL(GetConsumerProxy(StateStream).NumDirtyComponents<FComponentTypeD>(), 0);
	
	CHECK_EQUAL(GetConsumerProxy(StateStream).HasDirtyComponent<FComponentTypeA>(EntityHandleA.GetEntityIndex()), true);
	CHECK_EQUAL(GetConsumerProxy(StateStream).HasDirtyComponent<FComponentTypeB>(EntityHandleA.GetEntityIndex()), true);
	CHECK_EQUAL(GetConsumerProxy(StateStream).HasDirtyComponent<FComponentTypeC>(EntityHandleA.GetEntityIndex()), false);
	CHECK_EQUAL(GetConsumerProxy(StateStream).HasDirtyComponent<FComponentTypeD>(EntityHandleA.GetEntityIndex()), false);

	// Interpolate 3
	
	Consumer.BeginConsumerFrame(150.0f);
	Consumer.EndConsumerFrame();

	// The consumer let go of tick 1, but the producer only reclaims it when it next opens a tick
	CHECK_EQUAL(GetProducerProxy(StateStream).NumStoredComponents<FComponentTypeA>(), 2);
	CHECK_EQUAL(GetProducerProxy(StateStream).NumStoredComponents<FComponentTypeB>(), 2);
	CHECK_EQUAL(GetProducerProxy(StateStream).NumStoredComponents<FComponentTypeC>(), 1);
	CHECK_EQUAL(GetProducerProxy(StateStream).NumStoredComponents<FComponentTypeD>(), 1);
	
	// A, B (entity A) and C blend between the t=100 and t=200 keyframes -> materialized; entity D's B
	// and entity C's D were created on the t=200 keyframe -> snap -> aliased, not stored.
	CHECK_EQUAL(GetConsumerProxy(StateStream).NumStoredComponents<FComponentTypeA>(), 1);
	CHECK_EQUAL(GetConsumerProxy(StateStream).NumStoredComponents<FComponentTypeB>(), 1);
	CHECK_EQUAL(GetConsumerProxy(StateStream).NumStoredComponents<FComponentTypeC>(), 1);
	CHECK_EQUAL(GetConsumerProxy(StateStream).NumStoredComponents<FComponentTypeD>(), 0);

	CHECK_EQUAL(GetProducerProxy(StateStream).NumProducerTicks(), 3);
	CHECK_EQUAL(GetConsumerProxy(StateStream).GetConsumerTick<UE::StateStream::EComponentTickType::Oldest>(), GetProducerProxy(StateStream).GetProducerTick<UE::StateStream::EComponentTickType::Newest>()->PrevTick);
	CHECK_EQUAL(GetConsumerProxy(StateStream).GetConsumerTick<UE::StateStream::EComponentTickType::Interpolated>(), GetProducerProxy(StateStream).GetProducerTick<UE::StateStream::EComponentTickType::Newest>());
	CHECK_EQUAL(GetConsumerProxy(StateStream).GetInterpolatedTime(), 150.0f);
	
	CHECK_EQUAL(GetConsumerProxy(StateStream).NumValidComponents<FComponentTypeA>(), 1);
	CHECK_EQUAL(GetConsumerProxy(StateStream).NumDirtyComponents<FComponentTypeA>(), 1);
	
	CHECK_EQUAL(GetConsumerProxy(StateStream).NumValidComponents<FComponentTypeB>(), 2);
	CHECK_EQUAL(GetConsumerProxy(StateStream).NumDirtyComponents<FComponentTypeB>(), 1);
	
	CHECK_EQUAL(GetConsumerProxy(StateStream).NumValidComponents<FComponentTypeC>(), 1);
	CHECK_EQUAL(GetConsumerProxy(StateStream).NumDirtyComponents<FComponentTypeC>(), 1);
	
	CHECK_EQUAL(GetConsumerProxy(StateStream).NumValidComponents<FComponentTypeD>(), 1);
	CHECK_EQUAL(GetConsumerProxy(StateStream).NumDirtyComponents<FComponentTypeD>(), 1);
	
	CHECK_EQUAL(GetConsumerProxy(StateStream).GetComponentData<FComponentTypeA>(EntityHandleA.GetEntityIndex()).ComponentData, 3.0f);
	CHECK_EQUAL(GetConsumerProxy(StateStream).GetComponentData<FComponentTypeB>(EntityHandleA.GetEntityIndex()).ComponentData, 2.0f);
	CHECK_EQUAL(GetConsumerProxy(StateStream).GetComponentData<FComponentTypeC>(EntityHandleB.GetEntityIndex()).ComponentData, 1.0f);
	CHECK_EQUAL(GetConsumerProxy(StateStream).GetComponentData<FComponentTypeD>(EntityHandleC.GetEntityIndex()).ComponentData, 5.0f);
	CHECK_EQUAL(GetConsumerProxy(StateStream).GetComponentData<FComponentTypeB>(EntityHandleD.GetEntityIndex()).ComponentData, 1.0f);
	
	CHECK_EQUAL(GetConsumerProxy(StateStream).HasDirtyComponent<FComponentTypeA>(EntityHandleA.GetEntityIndex()), true);
	CHECK_EQUAL(GetConsumerProxy(StateStream).HasDirtyComponent<FComponentTypeB>(EntityHandleA.GetEntityIndex()), false);
	CHECK_EQUAL(GetConsumerProxy(StateStream).HasDirtyComponent<FComponentTypeC>(EntityHandleA.GetEntityIndex()), false);
	CHECK_EQUAL(GetConsumerProxy(StateStream).HasDirtyComponent<FComponentTypeD>(EntityHandleA.GetEntityIndex()), false);

	// Interpolate 4: settle exactly on the last published tick (t=200). Rendering past it (e.g. 250)
	// is disallowed: you can't interpolate toward a keyframe that hasn't been published yet.

	Consumer.BeginConsumerFrame(200.0f);
	Consumer.EndConsumerFrame();

	CHECK_EQUAL(GetProducerProxy(StateStream).NumStoredComponents<FComponentTypeA>(), 2);
	CHECK_EQUAL(GetProducerProxy(StateStream).NumStoredComponents<FComponentTypeB>(), 2);
	CHECK_EQUAL(GetProducerProxy(StateStream).NumStoredComponents<FComponentTypeC>(), 1);
	CHECK_EQUAL(GetProducerProxy(StateStream).NumStoredComponents<FComponentTypeD>(), 1);

	CHECK_EQUAL(GetProducerProxy(StateStream).NumProducerTicks(), 3);
	CHECK_EQUAL(GetConsumerProxy(StateStream).GetConsumerTick<UE::StateStream::EComponentTickType::Oldest>(), GetProducerProxy(StateStream).GetProducerTick<UE::StateStream::EComponentTickType::Newest>());
	CHECK_EQUAL(GetConsumerProxy(StateStream).GetConsumerTick<UE::StateStream::EComponentTickType::Interpolated>(), GetProducerProxy(StateStream).GetProducerTick<UE::StateStream::EComponentTickType::Newest>());
	CHECK_EQUAL(GetConsumerProxy(StateStream).GetInterpolatedTime(), 200.0f);
	
	CHECK_EQUAL(GetConsumerProxy(StateStream).NumValidComponents<FComponentTypeA>(), 1);
	CHECK_EQUAL(GetConsumerProxy(StateStream).NumDirtyComponents<FComponentTypeA>(), 0);
	
	CHECK_EQUAL(GetConsumerProxy(StateStream).NumValidComponents<FComponentTypeB>(), 2);
	CHECK_EQUAL(GetConsumerProxy(StateStream).NumDirtyComponents<FComponentTypeB>(), 1);
	
	CHECK_EQUAL(GetConsumerProxy(StateStream).NumValidComponents<FComponentTypeC>(), 1);
	CHECK_EQUAL(GetConsumerProxy(StateStream).NumDirtyComponents<FComponentTypeC>(), 0);
	
	CHECK_EQUAL(GetConsumerProxy(StateStream).NumValidComponents<FComponentTypeD>(), 1);
	CHECK_EQUAL(GetConsumerProxy(StateStream).NumDirtyComponents<FComponentTypeD>(), 1);
	
	CHECK_EQUAL(GetConsumerProxy(StateStream).GetComponentData<FComponentTypeA>(EntityHandleA.GetEntityIndex()).ComponentData, 3.0f);
	CHECK_EQUAL(GetConsumerProxy(StateStream).GetComponentData<FComponentTypeB>(EntityHandleA.GetEntityIndex()).ComponentData, 2.0f);
	CHECK_EQUAL(GetConsumerProxy(StateStream).GetComponentData<FComponentTypeC>(EntityHandleB.GetEntityIndex()).ComponentData, 1.0f);
	CHECK_EQUAL(GetConsumerProxy(StateStream).GetComponentData<FComponentTypeD>(EntityHandleC.GetEntityIndex()).ComponentData, 5.0f);
	CHECK_EQUAL(GetConsumerProxy(StateStream).GetComponentData<FComponentTypeB>(EntityHandleD.GetEntityIndex()).ComponentData, 1.0f);
	
	CHECK_EQUAL(GetConsumerProxy(StateStream).HasDirtyComponent<FComponentTypeA>(EntityHandleA.GetEntityIndex()), false);
	CHECK_EQUAL(GetConsumerProxy(StateStream).HasDirtyComponent<FComponentTypeB>(EntityHandleA.GetEntityIndex()), false);
	CHECK_EQUAL(GetConsumerProxy(StateStream).HasDirtyComponent<FComponentTypeC>(EntityHandleA.GetEntityIndex()), false);
	CHECK_EQUAL(GetConsumerProxy(StateStream).HasDirtyComponent<FComponentTypeD>(EntityHandleA.GetEntityIndex()), false);

	CHECK_EQUAL(GetConsumerProxy(StateStream).HasDirtyComponent<FComponentTypeA>(EntityHandleB.GetEntityIndex()), false);
	CHECK_EQUAL(GetConsumerProxy(StateStream).HasDirtyComponent<FComponentTypeB>(EntityHandleB.GetEntityIndex()), false);
	CHECK_EQUAL(GetConsumerProxy(StateStream).HasDirtyComponent<FComponentTypeC>(EntityHandleB.GetEntityIndex()), false);
	CHECK_EQUAL(GetConsumerProxy(StateStream).HasDirtyComponent<FComponentTypeD>(EntityHandleB.GetEntityIndex()), false);

	CHECK_EQUAL(GetConsumerProxy(StateStream).HasDirtyComponent<FComponentTypeA>(EntityHandleC.GetEntityIndex()), false);
	CHECK_EQUAL(GetConsumerProxy(StateStream).HasDirtyComponent<FComponentTypeB>(EntityHandleC.GetEntityIndex()), false);
	CHECK_EQUAL(GetConsumerProxy(StateStream).HasDirtyComponent<FComponentTypeC>(EntityHandleC.GetEntityIndex()), false);
	CHECK_EQUAL(GetConsumerProxy(StateStream).HasDirtyComponent<FComponentTypeD>(EntityHandleC.GetEntityIndex()), true);

	CHECK_EQUAL(GetConsumerProxy(StateStream).HasDirtyComponent<FComponentTypeA>(EntityHandleD.GetEntityIndex()), false);
	CHECK_EQUAL(GetConsumerProxy(StateStream).HasDirtyComponent<FComponentTypeB>(EntityHandleD.GetEntityIndex()), true);
	CHECK_EQUAL(GetConsumerProxy(StateStream).HasDirtyComponent<FComponentTypeC>(EntityHandleD.GetEntityIndex()), false);
	CHECK_EQUAL(GetConsumerProxy(StateStream).HasDirtyComponent<FComponentTypeD>(EntityHandleD.GetEntityIndex()), false);
	
	// Ids are handed out in dynamic-initialization order, which the standard leaves unspecified, so only check
	// they are dense and distinct, not which type got which id.
	const uint32 ComponentTypeIds[] =
	{
		UE::StateStream::Private::TComponentArray<UE::StateStream::FStateStreamBaseEntity,UE::StateStream::TStateStreamBaseComponent<float,3>>::TypeId,
		UE::StateStream::Private::TComponentArray<UE::StateStream::FStateStreamBaseEntity,UE::StateStream::TStateStreamBaseComponent<float,6>>::TypeId,
		UE::StateStream::Private::TComponentArray<UE::StateStream::FStateStreamBaseEntity,UE::StateStream::TStateStreamBaseComponent<float,9>>::TypeId,
		UE::StateStream::Private::TComponentArray<UE::StateStream::FStateStreamBaseEntity,UE::StateStream::TStateStreamBaseComponent<float,12>>::TypeId,
		UE::StateStream::Private::TComponentArray<UE::StateStream::FStateStreamBaseEntity,UE::StateStream::TStateStreamBaseComponent<float,34>>::TypeId,
	};
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(ComponentTypeIds); ++Index)
	{
		CHECK(ComponentTypeIds[Index] < static_cast<uint32>(UE::StateStream::TEntityStateStream<UE::StateStream::FStateStreamBaseEntity>::MaxComponentTypes));
		for (int32 OtherIndex = Index + 1; OtherIndex < UE_ARRAY_COUNT(ComponentTypeIds); ++OtherIndex)
		{
			CHECK(ComponentTypeIds[Index] != ComponentTypeIds[OtherIndex]);
		}
	}

	auto EnqueueQueryFunction = [&EntityHandleA](const float ComponentValueA, const float ComponentValueB)
	{
		EntityHandleA.EnqueueQuerySystem<"UpdateBaseComponent", FTestConsumerType>(ComponentValueA, ComponentValueB,  [](
		const UE::StateStream::FStateStreamBaseEntity& EntityData, const float& InterpValueA, const float& InterpValueB)
		{
			CHECK_EQUAL(InterpValueA, 35.0f);
			CHECK_EQUAL(InterpValueB, 45.0f);
		});
	};
	
	Producer.BeginProducerTick();

	// Ticks 1 and 2 are reclaimed now: the consumer landed exactly on tick 3, so it no longer lerps from tick 2
	CHECK_EQUAL(GetProducerProxy(StateStream).NumProducerTicks(), 1);
	CHECK_EQUAL(GetProducerProxy(StateStream).NumStoredComponents<FComponentTypeA>(), 1);

	EnqueueQueryFunction(30.0f, 40.0f);
	Producer.EndProducerTick(300);
	
	Producer.BeginProducerTick();
	EnqueueQueryFunction(40.0f, 50.0f);
	Producer.EndProducerTick(400);
	
	Consumer.BeginConsumerFrame(350.0f);
	Consumer.ExecuteRegisteredSystems();
	Consumer.EndConsumerFrame();

	Producer.BeginProducerTick();
	EntityHandleA.ReleaseEntityData();
	EntityHandleB.ReleaseEntityData();
	EntityHandleC.ReleaseEntityData();
	EntityHandleD.ReleaseEntityData();
	Producer.EndProducerTick(500);


}

TEST_CASE("StateStream::FilteredEntities", "[StateStream]")
{
	using namespace UE::StateStream;
	using namespace UE::StateStream::Filter;

	using FCompA = TStateStreamBaseComponent<float, 3>;
	using FCompB = TStateStreamBaseComponent<float, 6>;
	using FCompC = TStateStreamBaseComponent<float, 12>;
	using FCompD = TStateStreamBaseComponent<float, 34>;

	TEntityStateStream<FStateStreamBaseEntity>* StateStreamPtr = new TEntityStateStream<FStateStreamBaseEntity>();
	TEntityStateStream<FStateStreamBaseEntity>& StateStream = *StateStreamPtr;
	TSharedPtr<FStateStreamManager, ESPMode::ThreadSafe> ManagerPtr = MakeShared<FStateStreamManager>();
	FStateStreamManager& ManagerImpl = *ManagerPtr;

	ManagerImpl.RegisterStateStream<FTestProducerType>(StateStreamPtr);
	FStateStreamProducer Producer(ManagerPtr, FTestProducerType());
	// Single-threaded test: the consumer takes delivery of published ticks at BeginFrame.
	FStateStreamConsumer Consumer(ManagerPtr, GetConsumerTypeId<FTestConsumerType>());
	Consumer.AddStateStream(StateStreamPtr);

	// Source types are id partitions established at creation; EntityC stays default (no source).
	struct FSourceA {};
	struct FSourceB {};

	// Tick 1: EntityA with FCompA + FCompB, minted from source A
	Producer.BeginProducerTick();
	auto EntityA = GetProducerProxy(StateStream).AddEntityData<FSourceA>(FStateStreamBaseEntity());
	EntityA.SetComponentData(FCompA(1.0f));
	EntityA.SetComponentData(FCompB(2.0f));
	Producer.EndProducerTick(10);

	// Tick 2: add EntityB (FCompC) from source B; dirty EntityA's FCompA
	Producer.BeginProducerTick();
	auto EntityB = GetProducerProxy(StateStream).AddEntityData<FSourceB>(FStateStreamBaseEntity());
	EntityB.SetComponentData(FCompC(10.0f));
	EntityA.SetComponentData(FCompA(3.0f));
	Producer.EndProducerTick(100);

	// Tick 3: add EntityC (FCompD); add FCompB to EntityB
	Producer.BeginProducerTick();
	auto EntityC = GetProducerProxy(StateStream).AddEntityData(FStateStreamBaseEntity());
	EntityC.SetComponentData(FCompD(20.0f));
	EntityB.SetComponentData(FCompB(30.0f));
	Producer.EndProducerTick(200);

	// Consume to a render frame with a mix of valid/dirty + freshly created entities
	Consumer.BeginConsumerFrame(150.0f);
	Consumer.EndConsumerFrame();

	// Collect the entity indices visited for a given filter expression.
	auto Collect = [&StateStream](const auto& Expr)
	{
		TArray<int32> Out;
		GetConsumerProxy(StateStream).QueryFilteredEntities(Expr,
			[&Out](const FStateStreamBaseEntity&, const int32 Index, const TComponentIterator<FStateStreamBaseEntity>&)
			{
				Out.Add(Index);
			});
		Out.Sort();
		return Out;
	};

	// Independently compute the expected set by applying a predicate over the alive entities.
	auto Expected = [&StateStream](auto Predicate)
	{
		TArray<int32> Out;
		const Private::TConsumerProxy<FStateStreamBaseEntity>& Proxy = GetConsumerProxy(StateStream);
		for (auto It = Proxy.GetValidItems().IterateSetBits(); It; ++It)
		{
			const int32 Index = It.GetIndex();
			if (Predicate(Index))
			{
				Out.Add(Index);
			}
		}
		Out.Sort();
		return Out;
	};

	// Per-entity leaf predicates, sourced from the (independently tested) render proxy accessors.
	auto IsValidA = [&StateStream](int32 EntityIndex){ return GetConsumerProxy(StateStream).HasValidComponent<FCompA>(EntityIndex); };
	auto IsValidB = [&StateStream](int32 EntityIndex){ return GetConsumerProxy(StateStream).HasValidComponent<FCompB>(EntityIndex); };
	auto IsValidC = [&StateStream](int32 EntityIndex){ return GetConsumerProxy(StateStream).HasValidComponent<FCompC>(EntityIndex); };
	auto IsDirtyA = [&StateStream](int32 EntityIndex){ return GetConsumerProxy(StateStream).HasDirtyComponent<FCompA>(EntityIndex); };
	auto IsDirtyC = [&StateStream](int32 EntityIndex){ return GetConsumerProxy(StateStream).HasDirtyComponent<FCompC>(EntityIndex); };
	auto IsCreated = [&StateStream](int32 EntityIndex){ return GetConsumerProxy(StateStream).HasCreatedEntity(EntityIndex); };
	auto IsDeleted = [&StateStream](int32 EntityIndex){ return GetConsumerProxy(StateStream).HasDeletedEntity(EntityIndex); };
	auto IsDirtyEntity = [&StateStream](int32 EntityIndex){ return GetConsumerProxy(StateStream).HasDirtyEntity(EntityIndex); };
	auto IsSourceA = [&StateStream](int32 EntityIndex){ return GetConsumerProxy(StateStream).GetSourceType(EntityIndex) == GetSourceTypeId<FSourceA>(); };
	auto IsSourceB = [&StateStream](int32 EntityIndex){ return GetConsumerProxy(StateStream).GetSourceType(EntityIndex) == GetSourceTypeId<FSourceB>(); };

	// Leaves
	CHECK((Collect(Valid<FCompA>) == Expected([&IsValidA](int32 EntityIndex){ return IsValidA(EntityIndex); })));
	CHECK((Collect(Dirty<FCompA>) == Expected([&IsDirtyA](int32 EntityIndex){ return IsDirtyA(EntityIndex); })));
	CHECK((Collect(Created)      == Expected([&IsCreated](int32 EntityIndex){ return IsCreated(EntityIndex); })));
	CHECK((Collect(Deleted)      == Expected([&IsDeleted](int32 EntityIndex){ return IsDeleted(EntityIndex); })));
	CHECK((Collect(Updated)      == Expected([&IsDirtyEntity](int32 EntityIndex){ return IsDirtyEntity(EntityIndex); })));

	// Composition: Or, And, Not
	CHECK((Collect(Valid<FCompA> || Valid<FCompC>) == Expected([&IsValidA, &IsValidC](int32 EntityIndex){ return IsValidA(EntityIndex) || IsValidC(EntityIndex); })));
	CHECK((Collect(Dirty<FCompA> && Valid<FCompB>) == Expected([&IsDirtyA, &IsValidB](int32 EntityIndex){ return IsDirtyA(EntityIndex) && IsValidB(EntityIndex); })));
	CHECK((Collect(!Dirty<FCompA>)                == Expected([&IsDirtyA](int32 EntityIndex){ return !IsDirtyA(EntityIndex); })));

	// Full example from the design: ((A.dirty || B.valid) && C.dirty) || Entity.created
	CHECK((Collect((Dirty<FCompA> || Valid<FCompB>) && Dirty<FCompC> || Created)
		== Expected([&IsCreated, &IsDirtyA, &IsDirtyC, &IsValidB](int32 EntityIndex){ return ((IsDirtyA(EntityIndex) || IsValidB(EntityIndex)) && IsDirtyC(EntityIndex)) || IsCreated(EntityIndex); })));

	// Source leaves: the entity id's partition, established at creation (AddEntityData<FSourceX>).
	// Built word-aligned from the partitioned store's chunk bindings and ANDed with the valid set.
	CHECK((Collect(Source<FSourceA>)                    == Expected([&IsSourceA](int32 EntityIndex){ return IsSourceA(EntityIndex); })));
	CHECK((Collect(Source<FSourceA> || Source<FSourceB>) == Expected([&IsSourceA, &IsSourceB](int32 EntityIndex){ return IsSourceA(EntityIndex) || IsSourceB(EntityIndex); })));
	CHECK((Collect(Source<FSourceA> && Dirty<FCompA>)     == Expected([&IsDirtyA, &IsSourceA](int32 EntityIndex){ return IsSourceA(EntityIndex) && IsDirtyA(EntityIndex); })));

	// The iterator-side source query agrees with the proxy accessor over visited entities.
	GetConsumerProxy(StateStream).QueryFilteredEntities(Valid<FCompA> || Valid<FCompC> || Valid<FCompD>,
		[&IsSourceA, &IsSourceB](const FStateStreamBaseEntity&, const int32 Index, const TComponentIterator<FStateStreamBaseEntity>& It)
		{
			CHECK_EQUAL(It.HasSourceType<FSourceA>(), IsSourceA(Index));
			CHECK_EQUAL(It.HasSourceType<FSourceB>(), IsSourceB(Index));
		});

	// Leaf cardinality ties back to the independently asserted Num* accessors.
	CHECK_EQUAL(Collect(Valid<FCompA>).Num(), GetConsumerProxy(StateStream).NumValidComponents<FCompA>());
	CHECK_EQUAL(Collect(Dirty<FCompA>).Num(), GetConsumerProxy(StateStream).NumDirtyComponents<FCompA>());

	// Iterator wiring: index + component access by const reference.
	GetConsumerProxy(StateStream).QueryFilteredEntities(Valid<FCompA>,
		[&StateStream](const FStateStreamBaseEntity&, const int32 Index, const TComponentIterator<FStateStreamBaseEntity>& It)
		{
			CHECK_EQUAL(It.GetEntityIndex(), Index);
			CHECK(It.HasValidComponent<FCompA>());
			CHECK_EQUAL(It.GetComponentData<FCompA>().ComponentData, GetConsumerProxy(StateStream).GetComponentData<FCompA>(Index).ComponentData);
		});

	Producer.BeginProducerTick();
	EntityA.ReleaseEntityData();
	EntityB.ReleaseEntityData();
	EntityC.ReleaseEntityData();
	Producer.EndProducerTick(300);
}

TEST_CASE("StateStream::ConsumerPublication", "[StateStream]")
{
	using namespace UE::StateStream;
	using FCompA = TStateStreamBaseComponent<float, 3>;

	// Producers and consumers share the manager and outlive no part of it, so it is held shared.
	TSharedPtr<FStateStreamManager, ESPMode::ThreadSafe> ManagerPtr = MakeShared<FStateStreamManager>();
	FStateStreamManager& ManagerImpl = *ManagerPtr;

	TEntityStateStream<FStateStreamBaseEntity>* StateStreamPtr = new TEntityStateStream<FStateStreamBaseEntity>();
	TEntityStateStream<FStateStreamBaseEntity>& StateStream = *StateStreamPtr;
	ManagerImpl.RegisterStateStream<FTestProducerType>(StateStreamPtr);
	FStateStreamProducer Producer(ManagerPtr, FTestProducerType());

	// Closing a tick hands the batch to the lane's consumer, and BeginFrame is what makes it visible
	// to interpolation. Interpolating without taking delivery would find no valid tick at all.
	FStateStreamConsumer Consumer(ManagerPtr, GetConsumerTypeId<FTestConsumerType>());
	Consumer.AddStateStream(StateStreamPtr);
	CHECK_EQUAL(Consumer.GetProducerLanes().Num(), 1);

	Producer.BeginProducerTick();
	auto EntityA = GetProducerProxy(StateStream).AddEntityData(FStateStreamBaseEntity());
	EntityA.SetComponentData(FCompA(10.0f));
	Producer.EndProducerTick(100);

	Producer.BeginProducerTick();
	EntityA.SetComponentData(FCompA(20.0f));
	Producer.EndProducerTick(200);

	// One frame takes delivery of both batches, then interpolates halfway between the two keyframes.
	Consumer.BeginConsumerFrame(150);
	CHECK_EQUAL(GetConsumerProxy(StateStream).GetComponentData<FCompA>(EntityA.GetEntityIndex()).ComponentData, 15.0f);
	Consumer.ExecuteRegisteredSystems();
	Consumer.EndConsumerFrame();

	// A tick closed after that frame is only visible to the next one.
	Producer.BeginProducerTick();
	EntityA.SetComponentData(FCompA(30.0f));
	Producer.EndProducerTick(300);

	Consumer.BeginConsumerFrame(300);
	CHECK_EQUAL(GetConsumerProxy(StateStream).GetComponentData<FCompA>(EntityA.GetEntityIndex()).ComponentData, 30.0f);
	Consumer.EndConsumerFrame();

	// Release inside a tick: removal is a component-style write, so it needs an open one. Skipping this
	// trips the handle-leak ensure in ~TStateStreamHandle.
	Producer.BeginProducerTick();
	EntityA.ReleaseEntityData();
	Producer.EndProducerTick(400);

	// Releasing the lane leaves it free for another consumer to take over.
	Consumer.RemoveStateStream(StateStreamPtr);
	CHECK_EQUAL(Consumer.GetProducerLanes().Num(), 0);
}

TEST_CASE("StateStream::ConsumerLaneHandover", "[StateStream]")
{
	using namespace UE::StateStream;
	using FCompA = TStateStreamBaseComponent<float, 3>;

	TSharedPtr<FStateStreamManager, ESPMode::ThreadSafe> ManagerPtr = MakeShared<FStateStreamManager>();
	FStateStreamManager& ManagerImpl = *ManagerPtr;

	TEntityStateStream<FStateStreamBaseEntity>* StateStreamPtr = new TEntityStateStream<FStateStreamBaseEntity>();
	TEntityStateStream<FStateStreamBaseEntity>& StateStream = *StateStreamPtr;
	ManagerImpl.RegisterStateStream<FTestProducerType>(StateStreamPtr);
	FStateStreamProducer Producer(ManagerPtr, FTestProducerType());

	FStateStreamConsumer FirstConsumer(ManagerPtr, GetConsumerTypeId<FTestConsumerType>());
	FirstConsumer.AddStateStream(StateStreamPtr);

	Producer.BeginProducerTick();
	auto EntityA = GetProducerProxy(StateStream).AddEntityData(FStateStreamBaseEntity());
	EntityA.SetComponentData(FCompA(10.0f));
	Producer.EndProducerTick(100);

	FirstConsumer.BeginConsumerFrame(100);
	CHECK_EQUAL(GetConsumerProxy(StateStream).GetComponentData<FCompA>(EntityA.GetEntityIndex()).ComponentData, 10.0f);
	FirstConsumer.EndConsumerFrame();

	// A recreated scene's order: the old consumer releases the lane, the producer keeps ticking, then the
	// new one claims it. Ticks closed in the gap must reach the new consumer, not be dropped.
	FirstConsumer.RemoveStateStream(StateStreamPtr);

	Producer.BeginProducerTick();
	EntityA.SetComponentData(FCompA(20.0f));
	Producer.EndProducerTick(200);

	Producer.BeginProducerTick();
	EntityA.SetComponentData(FCompA(25.0f));
	Producer.EndProducerTick(250);

	FStateStreamConsumer SecondConsumer(ManagerPtr, GetConsumerTypeId<FTestConsumerType>());
	SecondConsumer.AddStateStream(StateStreamPtr);
	CHECK_EQUAL(SecondConsumer.GetStateStream<FStateStreamBaseEntity>(), &StateStream);

	SecondConsumer.BeginConsumerFrame(250);
	CHECK_EQUAL(GetConsumerProxy(StateStream).GetConsumerTick<EComponentTickType::Published>()->TickTime, 250);
	CHECK_EQUAL(GetConsumerProxy(StateStream).GetComponentData<FCompA>(EntityA.GetEntityIndex()).ComponentData, 25.0f);
	SecondConsumer.EndConsumerFrame();

	Producer.BeginProducerTick();
	EntityA.ReleaseEntityData();
	Producer.EndProducerTick(300);

	SecondConsumer.RemoveStateStream(StateStreamPtr);
}

TEST_CASE("StateStream::ConsumerLaneReservation", "[StateStream]")
{
	using namespace UE::StateStream;
	using FCompA = TStateStreamBaseComponent<float, 3>;

	TSharedPtr<FStateStreamManager, ESPMode::ThreadSafe> ManagerPtr = MakeShared<FStateStreamManager>();
	FStateStreamManager& ManagerImpl = *ManagerPtr;

	TEntityStateStream<FStateStreamBaseEntity>* StateStreamPtr = new TEntityStateStream<FStateStreamBaseEntity>();
	TEntityStateStream<FStateStreamBaseEntity>& StateStream = *StateStreamPtr;
	ManagerImpl.RegisterStateStream<FTestProducerType>(StateStreamPtr);
	FStateStreamProducer Producer(ManagerPtr, FTestProducerType());

	Producer.BeginProducerTick();
	auto EntityA = GetProducerProxy(StateStream).AddEntityData(FStateStreamBaseEntity());
	EntityA.SetComponentData(FCompA(10.0f));
	Producer.EndProducerTick(100);

	// A consumer destroyed between its reservation and its claim must stop being a publish target.
	{
		FStateStreamConsumer AbandonedConsumer(ManagerPtr, GetConsumerTypeId<FTestConsumerType>());
		AbandonedConsumer.ReserveStateStream(StateStreamPtr);
	}

	Producer.BeginProducerTick();
	EntityA.SetComponentData(FCompA(20.0f));
	Producer.EndProducerTick(200);

	// A new scene's deferred claim: the held tick is handed over at the reservation and later ticks queue
	// behind it, so the consumer receives them in close order even though it claims afterwards.
	FStateStreamConsumer Consumer(ManagerPtr, GetConsumerTypeId<FTestConsumerType>());
	Consumer.ReserveStateStream(StateStreamPtr);

	Producer.BeginProducerTick();
	EntityA.SetComponentData(FCompA(25.0f));
	Producer.EndProducerTick(250);

	Consumer.AddStateStream(StateStreamPtr);

	Consumer.BeginConsumerFrame(250);
	CHECK_EQUAL(GetConsumerProxy(StateStream).GetConsumerTick<EComponentTickType::Published>()->TickTime, 250);
	CHECK_EQUAL(GetConsumerProxy(StateStream).GetComponentData<FCompA>(EntityA.GetEntityIndex()).ComponentData, 25.0f);
	Consumer.EndConsumerFrame();

	Producer.BeginProducerTick();
	EntityA.ReleaseEntityData();
	Producer.EndProducerTick(300);

	Consumer.RemoveStateStream(StateStreamPtr);
}

TEST_CASE("StateStream::ReservationOverlapsHolder", "[StateStream]")
{
	using namespace UE::StateStream;
	using FCompA = TStateStreamBaseComponent<float, 3>;

	TSharedPtr<FStateStreamManager, ESPMode::ThreadSafe> ManagerPtr = MakeShared<FStateStreamManager>();
	FStateStreamManager& ManagerImpl = *ManagerPtr;

	TEntityStateStream<FStateStreamBaseEntity>* StateStreamPtr = new TEntityStateStream<FStateStreamBaseEntity>();
	TEntityStateStream<FStateStreamBaseEntity>& StateStream = *StateStreamPtr;
	ManagerImpl.RegisterStateStream<FTestProducerType>(StateStreamPtr);
	FStateStreamProducer Producer(ManagerPtr, FTestProducerType());

	FStateStreamConsumer OldConsumer(ManagerPtr, GetConsumerTypeId<FTestConsumerType>());
	OldConsumer.AddStateStream(StateStreamPtr);

	Producer.BeginProducerTick();
	auto EntityA = GetProducerProxy(StateStream).AddEntityData(FStateStreamBaseEntity());
	EntityA.SetComponentData(FCompA(10.0f));
	Producer.EndProducerTick(100);

	OldConsumer.BeginConsumerFrame();
	OldConsumer.EndConsumerFrame();

	// A recreated scene reserves while the old consumer of the same type still holds the streams. Ticks closed in
	// the overlap must reach the new consumer too: the old one drops its queued batches when it releases.
	FStateStreamConsumer NewConsumer(ManagerPtr, GetConsumerTypeId<FTestConsumerType>());
	NewConsumer.ReserveStateStream(StateStreamPtr);

	Producer.BeginProducerTick();
	EntityA.SetComponentData(FCompA(20.0f));
	Producer.EndProducerTick(200);
	Producer.BeginProducerTick();
	EntityA.SetComponentData(FCompA(30.0f));
	Producer.EndProducerTick(300);

	OldConsumer.RemoveStateStream(StateStreamPtr);
	NewConsumer.AddStateStream(StateStreamPtr);

	NewConsumer.BeginConsumerFrame();
	CHECK_EQUAL(NewConsumer.GetInterpolationTime(), 300);
	CHECK_EQUAL(GetConsumerProxy(StateStream).GetComponentData<FCompA>(EntityA.GetEntityIndex()).ComponentData, 30.0f);
	NewConsumer.EndConsumerFrame();

	Producer.BeginProducerTick();
	EntityA.ReleaseEntityData();
	Producer.EndProducerTick(400);

	NewConsumer.RemoveStateStream(StateStreamPtr);
}

TEST_CASE("StateStream::DebugSnapshotFromProducerThread", "[StateStream]")
{
	using namespace UE::StateStream;
	using FCompA = TStateStreamBaseComponent<float, 3>;

	// No thread validator: whichever thread opens the tick produces, here a worker while the overlay draws on this one.
	struct FSnapshotTestProducerType {};

	class FCaptureDebugRenderer : public IStateStreamDebugRenderer
	{
	public:
		virtual void DrawText(const FStringView& Text, const FColor& Color) override
		{
			Lines.Add(FString(Text));
		}

		virtual void DrawRow(TConstArrayView<FStringView> Values, const FColor& LabelColor, const FColor& ValueColor, int32 Repetition) override
		{
			TArray<FString>& Row = Rows.AddDefaulted_GetRef();
			for (const FStringView& Value : Values)
			{
				Row.Add(FString(Value));
			}
		}

		TArray<FString> Lines;
		TArray<TArray<FString>> Rows;
	};

	TSharedPtr<FStateStreamManager, ESPMode::ThreadSafe> ManagerPtr = MakeShared<FStateStreamManager>();
	FStateStreamManager& ManagerImpl = *ManagerPtr;

	TEntityStateStream<FStateStreamBaseEntity>* StateStreamPtr = new TEntityStateStream<FStateStreamBaseEntity>();
	TEntityStateStream<FStateStreamBaseEntity>& StateStream = *StateStreamPtr;
	ManagerImpl.RegisterStateStream<FSnapshotTestProducerType>(StateStreamPtr);
	FStateStreamProducer Producer(ManagerPtr, FSnapshotTestProducerType());
	FStateStreamConsumer Consumer(ManagerPtr, GetConsumerTypeId<FTestConsumerType>());
	Consumer.AddStateStream(StateStreamPtr);

	IConsoleVariable* ExpandCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.StateStream.DebugExpand"));
	REQUIRE(ExpandCVar);
	const FString OriginalExpand = ExpandCVar->GetString();
	ExpandCVar->Set(TEXT("*"), ECVF_SetByCode);
	ON_SCOPE_EXIT
	{
		ExpandCVar->Set(*OriginalExpand, ECVF_SetByCode);
	};

	// The first draw only asks for snapshots: the producer builds one at its next close.
	FCaptureDebugRenderer FirstDraw;
	GetProducerProxy(StateStream).RenderDebugData(FirstDraw);
	CHECK(FirstDraw.Rows.IsEmpty());

	TStateStreamHandle<FStateStreamBaseEntity> Entities[3];
	{
		FThread ProducerThread(TEXT("StateStreamSnapshotProducer"), [&Producer, &StateStream, &Entities]()
		{
			Producer.BeginProducerTick();
			for (TStateStreamHandle<FStateStreamBaseEntity>& Entity : Entities)
			{
				Entity = GetProducerProxy(StateStream).AddEntityData(FStateStreamBaseEntity());
				Entity.SetComponentData(FCompA(1.0f));
			}
			Producer.EndProducerTick(100);
		});
		ProducerThread.Join();
	}

	FCaptureDebugRenderer SecondDraw;
	GetProducerProxy(StateStream).RenderDebugData(SecondDraw);
	REQUIRE(SecondDraw.Lines.Num() > 0);
	CHECK(SecondDraw.Lines.Last().Contains(TEXT("Entities: 3")));
	REQUIRE(SecondDraw.Rows.Num() == 1);
	CHECK_EQUAL(SecondDraw.Rows[0][1], FString(TEXT("3")));
	CHECK_EQUAL(SecondDraw.Rows[0][4], FString(TEXT("3")));
	CHECK_EQUAL(SecondDraw.Rows[0][5], FString(TEXT("3")));

	// The overlay keeps drawing while the producer ticks on its own thread: they only share the snapshot. The
	// producer waits for the first draw, so the two always overlap. The consumer runs no frame, so nothing retires
	// ticks: staying under the cap keeps the lane from fusing, and the release runs on the producing thread anyway.
	constexpr int32 LastTickIndex = 100;
	static_assert(LastTickIndex < TEntityStateStream<FStateStreamBaseEntity>::MaxRetainedTicks,
		"The lane must not fuse, or the overlay would draw a fused tick this test does not expect");
	std::atomic<bool> bHasDrawn = false;
	std::atomic<bool> bProducerDone = false;
	{
		FThread ProducerThread(TEXT("StateStreamSnapshotProducer"), [&Producer, &Entities, &bHasDrawn, &bProducerDone]()
		{
			while (!bHasDrawn.load(std::memory_order_acquire))
			{
				FPlatformProcess::SleepNoStats(0.0f);
			}
			for (int32 TickIndex = 2; TickIndex < LastTickIndex; ++TickIndex)
			{
				Producer.BeginProducerTick();
				for (TStateStreamHandle<FStateStreamBaseEntity>& Entity : Entities)
				{
					Entity.SetComponentData(FCompA(float(TickIndex)));
				}
				Producer.EndProducerTick(TickIndex * 100.0);
			}

			Producer.BeginProducerTick();
			for (TStateStreamHandle<FStateStreamBaseEntity>& Entity : Entities)
			{
				Entity.ReleaseEntityData();
			}
			Producer.EndProducerTick(LastTickIndex * 100.0);
			bProducerDone.store(true, std::memory_order_release);
		});
		int32 NumDraws = 0;
		while (!bProducerDone.load(std::memory_order_acquire))
		{
			FCaptureDebugRenderer Draw;
			GetProducerProxy(StateStream).RenderDebugData(Draw);
			++NumDraws;
			bHasDrawn.store(true, std::memory_order_release);
		}
		ProducerThread.Join();
		CHECK(NumDraws > 0);
		CHECK_FALSE(Producer.IsInTick());
	}
}

TEST_CASE("StateStream::MultipleConsumerTypes", "[StateStream]")
{
	using namespace UE::StateStream;
	using FCompA = TStateStreamBaseComponent<float, 3>;

	TSharedPtr<FStateStreamManager, ESPMode::ThreadSafe> ManagerPtr = MakeShared<FStateStreamManager>();
	FStateStreamManager& ManagerImpl = *ManagerPtr;

	const uint32 SecondTypeId = GetConsumerTypeId<FTestSecondConsumerType>();

	TEntityStateStream<FStateStreamBaseEntity>* StateStreamPtr = new TEntityStateStream<FStateStreamBaseEntity>();
	TEntityStateStream<FStateStreamBaseEntity>& StateStream = *StateStreamPtr;
	ManagerImpl.RegisterStateStream<FTestProducerType>(StateStreamPtr);
	FStateStreamProducer Producer(ManagerPtr, FTestProducerType());

	FStateStreamConsumer Consumer(ManagerPtr, GetConsumerTypeId<FTestConsumerType>());
	Consumer.AddStateStream(StateStreamPtr);
	FStateStreamConsumer SecondConsumer(ManagerPtr, SecondTypeId);
	SecondConsumer.AddStateStream(StateStreamPtr);

	int32 Count = 0;
	int32 SecondCount = 0;

	Producer.BeginProducerTick();
	auto EntityA = GetProducerProxy(StateStream).AddEntityData(FStateStreamBaseEntity());
	EntityA.SetComponentData(FCompA(10.0f));
	// Same payload name for both types: the consumer type is part of the payload type, so these are two systems.
	EntityA.EnqueueQuerySystem<"UpdateBaseComponent", FTestConsumerType>(1.0f, 2.0f,
		[&Count](const FStateStreamBaseEntity&, const float&, const float&) { ++Count; });
	EntityA.EnqueueQuerySystem<"UpdateBaseComponent", FTestSecondConsumerType>(1.0f, 2.0f,
		[&SecondCount](const FStateStreamBaseEntity&, const float&, const float&) { ++SecondCount; });
	Producer.EndProducerTick(100);

	// A system belongs to the consumer type it was enqueued for, so the other type never runs it.
	Consumer.BeginConsumerFrame(100);
	Consumer.ExecuteRegisteredSystems();
	Consumer.EndConsumerFrame();
	CHECK_EQUAL(Count, 1);
	CHECK_EQUAL(SecondCount, 0);

	SecondConsumer.BeginConsumerFrame(100);
	SecondConsumer.ExecuteRegisteredSystems();
	SecondConsumer.EndConsumerFrame();
	CHECK_EQUAL(Count, 1);
	CHECK_EQUAL(SecondCount, 1);

	Producer.BeginProducerTick();
	EntityA.SetComponentData(FCompA(20.0f));
	Producer.EndProducerTick(200);

	Producer.BeginProducerTick();
	EntityA.SetComponentData(FCompA(30.0f));
	Producer.EndProducerTick(300);

	// Every closed tick reaches both types, and each reads it through its own proxy at its own pace.
	Consumer.BeginConsumerFrame(150);
	CHECK_EQUAL(GetConsumerProxy(StateStream).GetComponentData<FCompA>(EntityA.GetEntityIndex()).ComponentData, 15.0f);
	Consumer.EndConsumerFrame();

	SecondConsumer.BeginConsumerFrame(300);
	CHECK_EQUAL(GetConsumerProxy(StateStream, SecondTypeId).GetComponentData<FCompA>(EntityA.GetEntityIndex()).ComponentData, 30.0f);
	SecondConsumer.EndConsumerFrame();

	// The slower type still lerps from tick 100, so nothing is reclaimed although the faster one is done with it.
	Producer.BeginProducerTick();
	CHECK_EQUAL(GetProducerProxy(StateStream).NumProducerTicks(), 3);
	EntityA.SetComponentData(FCompA(40.0f));
	Producer.EndProducerTick(400);

	Consumer.BeginConsumerFrame(400);
	Consumer.EndConsumerFrame();
	SecondConsumer.BeginConsumerFrame(400);
	SecondConsumer.EndConsumerFrame();

	Producer.BeginProducerTick();
	CHECK_EQUAL(GetProducerProxy(StateStream).NumProducerTicks(), 1);
	EntityA.ReleaseEntityData();
	Producer.EndProducerTick(500);
}

TEST_CASE("StateStream::RetireConsumerType", "[StateStream]")
{
	using namespace UE::StateStream;
	using FCompA = TStateStreamBaseComponent<float, 3>;

	TSharedPtr<FStateStreamManager, ESPMode::ThreadSafe> ManagerPtr = MakeShared<FStateStreamManager>();
	FStateStreamManager& ManagerImpl = *ManagerPtr;

	const uint32 SecondTypeId = GetConsumerTypeId<FTestSecondConsumerType>();

	TEntityStateStream<FStateStreamBaseEntity>* StateStreamPtr = new TEntityStateStream<FStateStreamBaseEntity>();
	TEntityStateStream<FStateStreamBaseEntity>& StateStream = *StateStreamPtr;
	ManagerImpl.RegisterStateStream<FTestProducerType>(StateStreamPtr);
	FStateStreamProducer Producer(ManagerPtr, FTestProducerType());

	FStateStreamConsumer Consumer(ManagerPtr, GetConsumerTypeId<FTestConsumerType>());
	Consumer.AddStateStream(StateStreamPtr);

	Producer.BeginProducerTick();
	auto EntityA = GetProducerProxy(StateStream).AddEntityData(FStateStreamBaseEntity());
	EntityA.SetComponentData(FCompA(10.0f));
	Producer.EndProducerTick(100);

	{
		FStateStreamConsumer SecondConsumer(ManagerPtr, SecondTypeId);
		SecondConsumer.AddStateStream(StateStreamPtr);
		SecondConsumer.BeginConsumerFrame(100);
		SecondConsumer.EndConsumerFrame();
	}

	Producer.BeginProducerTick();
	EntityA.SetComponentData(FCompA(20.0f));
	Producer.EndProducerTick(200);

	Consumer.BeginConsumerFrame(200);
	Consumer.EndConsumerFrame();

	// A type whose consumer is gone keeps its proxy for the next one, so its last retained tick stays.
	Producer.BeginProducerTick();
	CHECK_EQUAL(GetProducerProxy(StateStream).NumProducerTicks(), 2);
	EntityA.SetComponentData(FCompA(30.0f));
	Producer.EndProducerTick(300);

	ManagerImpl.RetireConsumerType(SecondTypeId);

	Consumer.BeginConsumerFrame(300);
	Consumer.EndConsumerFrame();

	Producer.BeginProducerTick();
	CHECK_EQUAL(GetProducerProxy(StateStream).NumProducerTicks(), 1);
	EntityA.ReleaseEntityData();
	Producer.EndProducerTick(400);
}

TEST_CASE("StateStream::RetireOnlyConsumerType", "[StateStream]")
{
	using namespace UE::StateStream;
	using FCompA = TStateStreamBaseComponent<float, 3>;
	constexpr int32 MaxRetainedTicks = TEntityStateStream<FStateStreamBaseEntity>::MaxRetainedTicks;

	TSharedPtr<FStateStreamManager, ESPMode::ThreadSafe> ManagerPtr = MakeShared<FStateStreamManager>();
	FStateStreamManager& ManagerImpl = *ManagerPtr;

	TEntityStateStream<FStateStreamBaseEntity>* StateStreamPtr = new TEntityStateStream<FStateStreamBaseEntity>();
	TEntityStateStream<FStateStreamBaseEntity>& StateStream = *StateStreamPtr;
	ManagerImpl.RegisterStateStream<FTestProducerType>(StateStreamPtr);
	FStateStreamProducer Producer(ManagerPtr, FTestProducerType());

	const uint32 ConsumerTypeId = GetConsumerTypeId<FTestSecondConsumerType>();
	TStateStreamHandle<FStateStreamBaseEntity> EntityA;
	{
		FStateStreamConsumer Consumer(ManagerPtr, ConsumerTypeId);
		Consumer.AddStateStream(StateStreamPtr);

		Producer.BeginProducerTick();
		EntityA = GetProducerProxy(StateStream).AddEntityData(FStateStreamBaseEntity());
		EntityA.SetComponentData(FCompA(1.0f));
		Producer.EndProducerTick(100);

		Consumer.BeginConsumerFrame(100);
		Consumer.EndConsumerFrame();
	}

	// With the stream's only consumer type retired, nothing holds reclaim back: the producer keeps just its newest
	// tick instead of filling up to the cap and fusing.
	ManagerImpl.RetireConsumerType(ConsumerTypeId);
	for (int32 TickIndex = 2; TickIndex <= MaxRetainedTicks + 10; ++TickIndex)
	{
		Producer.BeginProducerTick();
		CHECK(GetProducerProxy(StateStream).NumProducerTicks() <= 1);
		EntityA.SetComponentData(FCompA(float(TickIndex)));
		Producer.EndProducerTick(TickIndex * 100.0);
	}

	Producer.BeginProducerTick();
	CHECK_EQUAL(GetProducerProxy(StateStream).NumProducerTicks(), 1);
	EntityA.ReleaseEntityData();
	Producer.EndProducerTick((MaxRetainedTicks + 11) * 100.0);
}

#if UE_STATESTREAM_ALLOW_TICK_FUSING

TEST_CASE("StateStream::TickFusingStalledConsumer", "[StateStream]")
{
	using namespace UE::StateStream;
	using FCompA = TStateStreamBaseComponent<float, 3>;
	constexpr int32 MaxRetainedTicks = TEntityStateStream<FStateStreamBaseEntity>::MaxRetainedTicks;

	TSharedPtr<FStateStreamManager, ESPMode::ThreadSafe> ManagerPtr = MakeShared<FStateStreamManager>();
	FStateStreamManager& ManagerImpl = *ManagerPtr;

	TEntityStateStream<FStateStreamBaseEntity>* StateStreamPtr = new TEntityStateStream<FStateStreamBaseEntity>();
	TEntityStateStream<FStateStreamBaseEntity>& StateStream = *StateStreamPtr;
	ManagerImpl.RegisterStateStream<FTestProducerType>(StateStreamPtr);
	FStateStreamProducer Producer(ManagerPtr, FTestProducerType());

	FStateStreamConsumer Consumer(ManagerPtr, GetConsumerTypeId<FTestConsumerType>());
	Consumer.AddStateStream(StateStreamPtr);

	// Only consumer GC retires ticks and this consumer runs no frame, so the lane reaches its cap and then
	// folds every later frame's writes into one open tick.
	Producer.BeginProducerTick();
	auto EntityA = GetProducerProxy(StateStream).AddEntityData(FStateStreamBaseEntity());
	EntityA.SetComponentData(FCompA(1.0f));
	Producer.EndProducerTick(1);

	const int32 LastTick = MaxRetainedTicks + 50;
	for (int32 Tick = 2; Tick <= LastTick; ++Tick)
	{
		Producer.BeginProducerTick();
		EntityA.SetComponentData(FCompA(float(Tick)));
		Producer.EndProducerTick(Tick);
	}
	CHECK_EQUAL(GetProducerProxy(StateStream).NumProducerTicks(), uint32(MaxRetainedTicks));
	CHECK(Producer.IsInTick());

	// The frame runs past the newest closed tick, so it holds there instead of asserting.
	Consumer.BeginConsumerFrame(LastTick);
	CHECK_EQUAL(GetConsumerProxy(StateStream).GetConsumerTick<EComponentTickType::Published>()->TickTime, MaxRetainedTicks);
	CHECK_EQUAL(GetConsumerProxy(StateStream).GetComponentData<FCompA>(EntityA.GetEntityIndex()).ComponentData, float(MaxRetainedTicks));
	Consumer.EndConsumerFrame();

	// Collecting frees the cap, so the next close publishes the writes fused while stalled.
	Producer.BeginProducerTick();
	Producer.EndProducerTick(LastTick + 1);
	CHECK(!Producer.IsInTick());

	Consumer.BeginConsumerFrame(LastTick + 1);
	CHECK_EQUAL(GetConsumerProxy(StateStream).GetComponentData<FCompA>(EntityA.GetEntityIndex()).ComponentData, float(LastTick));
	Consumer.EndConsumerFrame();

	Producer.BeginProducerTick();
	EntityA.ReleaseEntityData();
	Producer.EndProducerTick(LastTick + 2);

	Consumer.RemoveStateStream(StateStreamPtr);
}

TEST_CASE("StateStream::TickFusingWithoutConsumer", "[StateStream]")
{
	using namespace UE::StateStream;
	using FCompA = TStateStreamBaseComponent<float, 3>;
	constexpr int32 MaxRetainedTicks = TEntityStateStream<FStateStreamBaseEntity>::MaxRetainedTicks;

	TSharedPtr<FStateStreamManager, ESPMode::ThreadSafe> ManagerPtr = MakeShared<FStateStreamManager>();
	FStateStreamManager& ManagerImpl = *ManagerPtr;

	TEntityStateStream<FStateStreamBaseEntity>* StateStreamPtr = new TEntityStateStream<FStateStreamBaseEntity>();
	TEntityStateStream<FStateStreamBaseEntity>& StateStream = *StateStreamPtr;
	ManagerImpl.RegisterStateStream<FTestProducerType>(StateStreamPtr);
	FStateStreamProducer Producer(ManagerPtr, FTestProducerType());

	Producer.BeginProducerTick();
	auto EntityA = GetProducerProxy(StateStream).AddEntityData(FStateStreamBaseEntity());
	EntityA.SetComponentData(FCompA(1.0f));
	Producer.EndProducerTick(1);

	const int32 LastTick = MaxRetainedTicks + 50;
	for (int32 Tick = 2; Tick <= LastTick; ++Tick)
	{
		Producer.BeginProducerTick();
		EntityA.SetComponentData(FCompA(float(Tick)));
		Producer.EndProducerTick(Tick);
	}
	CHECK_EQUAL(GetProducerProxy(StateStream).NumProducerTicks(), uint32(MaxRetainedTicks));

	// Teardown closes regardless of the cap, since nothing would close a fused tick later.
	Producer.BeginProducerTick();
	Producer.EndProducerTick(LastTick, ETickCloseMode::Force);
	CHECK(!Producer.IsInTick());
	CHECK_EQUAL(GetProducerProxy(StateStream).NumProducerTicks(), uint32(MaxRetainedTicks + 1));

	// Still over the cap, so the lane fuses again...
	Producer.BeginProducerTick();
	EntityA.SetComponentData(FCompA(float(LastTick + 1)));
	Producer.EndProducerTick(LastTick + 1);
	CHECK(Producer.IsInTick());

	// ...until a reservation: the incoming consumer needs a tick at the current time, so the next close
	// goes through despite the cap.
	FStateStreamConsumer Consumer(ManagerPtr, GetConsumerTypeId<FTestConsumerType>());
	Consumer.ReserveStateStream(StateStreamPtr);

	Producer.BeginProducerTick();
	Producer.EndProducerTick(LastTick + 2);
	CHECK(!Producer.IsInTick());
	CHECK_EQUAL(GetProducerProxy(StateStream).NumProducerTicks(), uint32(MaxRetainedTicks + 2));

	Consumer.AddStateStream(StateStreamPtr);

	Consumer.BeginConsumerFrame(LastTick + 2);
	CHECK_EQUAL(GetConsumerProxy(StateStream).GetConsumerTick<EComponentTickType::Published>()->TickTime, LastTick + 2);
	CHECK_EQUAL(GetConsumerProxy(StateStream).GetComponentData<FCompA>(EntityA.GetEntityIndex()).ComponentData, float(LastTick + 1));
	Consumer.EndConsumerFrame();

	Producer.BeginProducerTick();
	EntityA.ReleaseEntityData();
	Producer.EndProducerTick(LastTick + 3);

	Consumer.RemoveStateStream(StateStreamPtr);
}

TEST_CASE("StateStream::ForceCloseFusedTick", "[StateStream]")
{
	using namespace UE::StateStream;
	using FCompA = TStateStreamBaseComponent<float, 3>;
	constexpr int32 MaxRetainedTicks = TEntityStateStream<FStateStreamBaseEntity>::MaxRetainedTicks;

	TSharedPtr<FStateStreamManager, ESPMode::ThreadSafe> ManagerPtr = MakeShared<FStateStreamManager>();
	TEntityStateStream<FStateStreamBaseEntity>* StateStreamPtr = new TEntityStateStream<FStateStreamBaseEntity>();
	TEntityStateStream<FStateStreamBaseEntity>& StateStream = *StateStreamPtr;
	ManagerPtr->RegisterStateStream<FTestProducerType>(StateStreamPtr);
	FStateStreamProducer Producer(ManagerPtr, FTestProducerType());

	Producer.BeginProducerTick();
	auto EntityA = GetProducerProxy(StateStream).AddEntityData(FStateStreamBaseEntity());
	EntityA.SetComponentData(FCompA(1.0f));
	Producer.EndProducerTick(1);

	const int32 LastTick = MaxRetainedTicks + 10;
	for (int32 Tick = 2; Tick <= LastTick; ++Tick)
	{
		Producer.BeginProducerTick();
		EntityA.SetComponentData(FCompA(float(Tick)));
		Producer.EndProducerTick(Tick);
	}
	REQUIRE(Producer.IsInTick());

	// The teardown the producer destructor asks for, straight after a fused close: Force closes the fused tick.
	Producer.EndProducerTick(LastTick, ETickCloseMode::Force);
	CHECK(!Producer.IsInTick());

	// The lane is unfused again, so the next tick opens normally.
	Producer.BeginProducerTick();
	CHECK(Producer.IsInTick());
	EntityA.ReleaseEntityData();
	Producer.EndProducerTick(LastTick + 1, ETickCloseMode::Force);
	CHECK(!Producer.IsInTick());
}

#endif // UE_STATESTREAM_ALLOW_TICK_FUSING

TEST_CASE("StateStream::LaneThreadValidatorWrite", "[StateStream]")
{
	using namespace UE::StateStream;
	using FCompA = TStateStreamBaseComponent<float, 3>;

	// FTestProducerType validates like the game producer: the tick is opened on the game thread, and a worker
	// may write only once it tags itself EParallelGameThread, as the engine's parallel GT paths do.
	TEntityStateStream<FStateStreamBaseEntity>* StateStreamPtr = new TEntityStateStream<FStateStreamBaseEntity>();
	TEntityStateStream<FStateStreamBaseEntity>& StateStream = *StateStreamPtr;
	TSharedPtr<FStateStreamManager, ESPMode::ThreadSafe> ManagerPtr = MakeShared<FStateStreamManager>();
	FStateStreamManager& ManagerImpl = *ManagerPtr;

	ManagerImpl.RegisterStateStream<FTestProducerType>(StateStreamPtr);
	FStateStreamProducer Producer(ManagerPtr, FTestProducerType());
	FStateStreamConsumer Consumer(ManagerPtr, GetConsumerTypeId<FTestConsumerType>());
	Consumer.AddStateStream(StateStreamPtr);

	CHECK(IsInGameThread());
	Producer.BeginProducerTick();

	TStateStreamHandle<FStateStreamBaseEntity> EntityA;
	bool bWorkerWasParallelGameThread = false;
	{
		// A real thread is needed, not just a tag scope on this one: the test's main thread is already
		// tagged EGameThread, and a fresh thread starts untagged like a task-graph worker.
		FThread WorkerThread(TEXT("StateStreamFakeWorker"), [&StateStream, &EntityA, &bWorkerWasParallelGameThread]()
		{
			FTaskTagScope WorkerScope(ETaskTag::EParallelGameThread);
			bWorkerWasParallelGameThread = IsInParallelGameThread();

			EntityA = GetProducerProxy(StateStream).AddEntityData(FStateStreamBaseEntity());
			EntityA.SetComponentData(FCompA(5.0f));
		});
		WorkerThread.Join();
	}
	// Catch2 assertions are not thread-safe, so the worker only records what it saw.
	CHECK(bWorkerWasParallelGameThread);
	Producer.EndProducerTick(100);

	Consumer.BeginConsumerFrame(100);
	CHECK_EQUAL(GetConsumerProxy(StateStream).GetComponentData<FCompA>(EntityA.GetEntityIndex()).ComponentData, 5.0f);
	Consumer.EndConsumerFrame();

	Producer.BeginProducerTick();
	EntityA.ReleaseEntityData();
	Producer.EndProducerTick(200);
}

TEST_CASE("StateStream::UnvalidatedLaneProducerThread", "[StateStream]")
{
	using namespace UE::StateStream;
	using FCompA = TStateStreamBaseComponent<float, 3>;

	// A producer type without IsProducerThread may be produced from any one thread: whichever opened the tick.
	struct FUnvalidatedTestProducerType {};

	TEntityStateStream<FStateStreamBaseEntity>* StateStreamPtr = new TEntityStateStream<FStateStreamBaseEntity>();
	TEntityStateStream<FStateStreamBaseEntity>& StateStream = *StateStreamPtr;
	TSharedPtr<FStateStreamManager, ESPMode::ThreadSafe> ManagerPtr = MakeShared<FStateStreamManager>();
	FStateStreamManager& ManagerImpl = *ManagerPtr;

	ManagerImpl.RegisterStateStream<FUnvalidatedTestProducerType>(StateStreamPtr);
	FStateStreamProducer Producer(ManagerPtr, FUnvalidatedTestProducerType());
	FStateStreamConsumer Consumer(ManagerPtr, GetConsumerTypeId<FTestConsumerType>());
	Consumer.AddStateStream(StateStreamPtr);

	TStateStreamHandle<FStateStreamBaseEntity> EntityA;
	bool bProducerWasGameThread = true;
	{
		FThread ProducerThread(TEXT("StateStreamFakeProducer"), [&Producer, &StateStream, &EntityA, &bProducerWasGameThread]()
		{
			bProducerWasGameThread = IsInGameThread();

			Producer.BeginProducerTick();
			EntityA = GetProducerProxy(StateStream).AddEntityData(FStateStreamBaseEntity());
			EntityA.SetComponentData(FCompA(5.0f));
			Producer.EndProducerTick(100);
		});
		ProducerThread.Join();
	}
	CHECK(!bProducerWasGameThread);

	Consumer.BeginConsumerFrame(100);
	CHECK_EQUAL(GetConsumerProxy(StateStream).GetComponentData<FCompA>(EntityA.GetEntityIndex()).ComponentData, 5.0f);
	Consumer.EndConsumerFrame();

	// Released on the producing thread: the handle's leak backstop would write from this one.
	{
		FThread ProducerThread(TEXT("StateStreamFakeProducer"), [&Producer, &EntityA]()
		{
			Producer.BeginProducerTick();
			EntityA.ReleaseEntityData();
			Producer.EndProducerTick(200);
		});
		ProducerThread.Join();
	}
}

/** Consumer type whose validator accepts any thread and counts how often it was asked */
struct FValidatedTestConsumerType
{
	static inline std::atomic<int32> NumValidations = 0;

	static bool IsConsumerThread()
	{
		++NumValidations;
		return true;
	}
};

TEST_CASE("StateStream::ValidatedConsumerThread", "[StateStream]")
{
	using namespace UE::StateStream;
	using FCompA = TStateStreamBaseComponent<float, 3>;

	TEntityStateStream<FStateStreamBaseEntity>* StateStreamPtr = new TEntityStateStream<FStateStreamBaseEntity>();
	TEntityStateStream<FStateStreamBaseEntity>& StateStream = *StateStreamPtr;
	TSharedPtr<FStateStreamManager, ESPMode::ThreadSafe> ManagerPtr = MakeShared<FStateStreamManager>();
	FStateStreamManager& ManagerImpl = *ManagerPtr;

	ManagerImpl.RegisterStateStream<FTestProducerType>(StateStreamPtr);
	FStateStreamProducer Producer(ManagerPtr, FTestProducerType());
	FStateStreamConsumer Consumer(ManagerPtr, GetConsumerTypeId<FValidatedTestConsumerType>());
	Consumer.AddStateStream(StateStreamPtr);

	TStateStreamHandle<FStateStreamBaseEntity> EntityA;
	Producer.BeginProducerTick();
	EntityA = GetProducerProxy(StateStream).AddEntityData(FStateStreamBaseEntity());
	EntityA.SetComponentData(FCompA(5.0f));
	Producer.EndProducerTick(100);

	// The validator replaces the open-frame thread check, so a worker may read while the frame is open, as a
	// parallel render task does. Without one, this read would assert.
	FValidatedTestConsumerType::NumValidations = 0;
	Consumer.BeginConsumerFrame(100);
	{
		int32 NumValidOnWorker = 0;
		FThread ReaderThread(TEXT("StateStreamFakeConsumerWorker"), [&Consumer, &NumValidOnWorker]()
		{
			NumValidOnWorker = Consumer.NumValidComponents<FStateStreamBaseEntity, FCompA>();
		});
		ReaderThread.Join();
		CHECK_EQUAL(NumValidOnWorker, 1);
	}
	Consumer.EndConsumerFrame();

#if DO_CHECK
	CHECK(FValidatedTestConsumerType::NumValidations > 0);
#endif

	Producer.BeginProducerTick();
	EntityA.ReleaseEntityData();
	Producer.EndProducerTick(200);
}

TEST_CASE("StateStream::EqualTimeTicks", "[StateStream]")
{
	using namespace UE::StateStream;
	using FCompA = TStateStreamBaseComponent<float, 3>;

	TEntityStateStream<FStateStreamBaseEntity>* StateStreamPtr = new TEntityStateStream<FStateStreamBaseEntity>();
	TEntityStateStream<FStateStreamBaseEntity>& StateStream = *StateStreamPtr;
	TSharedPtr<FStateStreamManager, ESPMode::ThreadSafe> ManagerPtr = MakeShared<FStateStreamManager>();
	FStateStreamManager& ManagerImpl = *ManagerPtr;

	ManagerImpl.RegisterStateStream<FTestProducerType>(StateStreamPtr);
	FStateStreamProducer Producer(ManagerPtr, FTestProducerType());
	// Single-threaded test: the consumer takes delivery of published ticks at BeginFrame.
	FStateStreamConsumer Consumer(ManagerPtr, GetConsumerTypeId<FTestConsumerType>());
	Consumer.AddStateStream(StateStreamPtr);

	// Two game ticks stamped at the SAME time (t=0); the newest (TickIndex 2) becomes the published tick.
	Producer.BeginProducerTick();
	auto Entity = GetProducerProxy(StateStream).AddEntityData(FStateStreamBaseEntity());
	Entity.SetComponentData(FCompA(1.0f));
	Producer.EndProducerTick(0);

	Producer.BeginProducerTick();
	Entity.SetComponentData(FCompA(2.0f));
	Producer.EndProducerTick(0);

	const int32 EntityIndex = Entity.GetEntityIndex();

	// Render at t=0 must resolve the interpolated tick to the NEWEST tick at that time (index 2), NOT walk back
	// to the older same-time tick (index 1). Regression guard for the strict '>' in tick selection:
	// with '>=' the walk overshoots same-time predecessors and lands on index 1.
	Consumer.BeginConsumerFrame(0.0f);

	// Checked after BeginFrame, not before: closing a tick only hands it to the consumer, and taking
	// delivery is what promotes the newest closed tick to the published one.
	CHECK_EQUAL(GetConsumerProxy(StateStream).GetConsumerTick<EComponentTickType::Published>()->TickIndex, 2u);

	const TRefCountPtr<Private::FProducerTick<FStateStreamBaseEntity>> InterpolatedTick = GetConsumerProxy(StateStream).GetConsumerTick<EComponentTickType::Interpolated>();
	CHECK(InterpolatedTick.IsValid());
	CHECK_EQUAL(InterpolatedTick->TickIndex, 2u);
	CHECK_EQUAL(InterpolatedTick, GetConsumerProxy(StateStream).GetConsumerTick<EComponentTickType::Published>());

	// The component is visible on the render side through that tick. Rendering exactly on the tick
	// time is an endpoint snap: the render offset ALIASES the game slot (nothing materializes in the
	// render store), so validity/data flow through while the stored count stays 0.
	CHECK_EQUAL(GetConsumerProxy(StateStream).NumStoredComponents<FCompA>(), 0);
	CHECK(GetConsumerProxy(StateStream).HasValidComponent<FCompA>(EntityIndex));
	CHECK_EQUAL(GetConsumerProxy(StateStream).GetComponentData<FCompA>(EntityIndex).ComponentData, 2.0f);

	Producer.BeginProducerTick();
	Entity.ReleaseEntityData();
	Producer.EndProducerTick(1);

}

TEST_CASE("StateStream::ProducerReadComponent", "[StateStream]")
{
	using namespace UE::StateStream;
	// Component types already used above, so the dense per-stream TypeIds EntitySetup checks stay put.
	using FCompA = TStateStreamBaseComponent<float, 3>;
	using FCompB = TStateStreamBaseComponent<float, 6>;

	TEntityStateStream<FStateStreamBaseEntity>* StateStreamPtr = new TEntityStateStream<FStateStreamBaseEntity>();
	TEntityStateStream<FStateStreamBaseEntity>& StateStream = *StateStreamPtr;
	TSharedPtr<FStateStreamManager, ESPMode::ThreadSafe> ManagerPtr = MakeShared<FStateStreamManager>();
	FStateStreamManager& ManagerImpl = *ManagerPtr;

	ManagerImpl.RegisterStateStream<FTestProducerType>(StateStreamPtr);
	FStateStreamProducer Producer(ManagerPtr, FTestProducerType());
	FStateStreamConsumer Consumer(ManagerPtr, GetConsumerTypeId<FTestConsumerType>());
	Consumer.AddStateStream(StateStreamPtr);

	// Inside the tick that wrote it: the current tick's value
	Producer.BeginProducerTick();
	auto Entity = GetProducerProxy(StateStream).AddEntityData(FStateStreamBaseEntity());
	Entity.SetComponentData(FCompA(1.0f));
	REQUIRE(Entity.ReadComponentData<FCompA>() != nullptr);
	CHECK_EQUAL(Entity.ReadComponentData<FCompA>()->ComponentData, 1.0f);
	CHECK(Entity.ReadComponentData<FCompB>() == nullptr);
	Producer.EndProducerTick(10);

	// Between ticks: the newest closed tick's value
	REQUIRE(Entity.ReadComponentData<FCompA>() != nullptr);
	CHECK_EQUAL(Entity.ReadComponentData<FCompA>()->ComponentData, 1.0f);

	// A new tick carries the value forward, and reading it neither dirties the component nor claims a slot
	Producer.BeginProducerTick();
	REQUIRE(Entity.ReadComponentData<FCompA>() != nullptr);
	CHECK_EQUAL(Entity.ReadComponentData<FCompA>()->ComponentData, 1.0f);
	CHECK_EQUAL(Entity.IsComponentDirty<FCompA>(), false);
	CHECK_EQUAL(GetProducerProxy(StateStream).NumStoredComponents<FCompA>(), 1);

	Entity.ModifyComponentData<FCompA>().ComponentData = 2.0f;
	CHECK_EQUAL(Entity.IsComponentDirty<FCompA>(), true);
	CHECK_EQUAL(Entity.ReadComponentData<FCompA>()->ComponentData, 2.0f);
	Producer.EndProducerTick(20);

	CHECK_EQUAL(Entity.ReadComponentData<FCompA>()->ComponentData, 2.0f);

	Consumer.BeginConsumerFrame(20);
	CHECK_EQUAL(GetConsumerProxy(StateStream).GetComponentData<FCompA>(Entity.GetEntityIndex()).ComponentData, 2.0f);
	Consumer.EndConsumerFrame();

	Producer.BeginProducerTick();
	Entity.ReleaseEntityData();
	Producer.EndProducerTick(30);

}

TEST_CASE("StateStream::HandleOutlivesManager", "[StateStream]")
{
	using namespace UE::StateStream;
	using FCompA = TStateStreamBaseComponent<float, 3>;

	struct FTrackedStream : TEntityStateStream<FStateStreamBaseEntity>
	{
		explicit FTrackedStream(bool& bInDestroyed) : bDestroyed(bInDestroyed) {}
		~FTrackedStream() { bDestroyed = true; }
		bool& bDestroyed;
	};

	// Without handles, releasing the manager frees its streams
	bool bUnusedDestroyed = false;
	{
		TSharedPtr<FStateStreamManager, ESPMode::ThreadSafe> ManagerPtr = MakeShared<FStateStreamManager>();
		ManagerPtr->RegisterStateStream<FTestProducerType>(new FTrackedStream(bUnusedDestroyed));
	}
	CHECK(bUnusedDestroyed);

	// A live handle keeps the released stream in memory, and no-ops without flagging a leak
	bool bDestroyed = false;
	TStateStreamHandle<FStateStreamBaseEntity> Entity;
	{
		FTrackedStream* StateStreamPtr = new FTrackedStream(bDestroyed);
		TSharedPtr<FStateStreamManager, ESPMode::ThreadSafe> ManagerPtr = MakeShared<FStateStreamManager>();
		ManagerPtr->RegisterStateStream<FTestProducerType>(StateStreamPtr);
		FStateStreamProducer Producer(ManagerPtr, FTestProducerType());

		Producer.BeginProducerTick();
		Entity = GetProducerProxy(*StateStreamPtr).AddEntityData(FStateStreamBaseEntity());
		Entity.SetComponentData(FCompA(1.0f));
		Producer.EndProducerTick(10);
		CHECK(Entity.IsEntityValid());
	}
	CHECK_FALSE(bDestroyed);
	CHECK(Entity.IsHandleValid());
	CHECK(Entity.GetStateStream() == nullptr);
	CHECK_FALSE(Entity.IsEntityValid());
	Entity.SetComponentData(FCompA(2.0f));

	Entity = TStateStreamHandle<FStateStreamBaseEntity>();
	CHECK(bDestroyed);
}

TEST_CASE("StateStream::HandleAccessDisabledWhileConsumerHoldsManager", "[StateStream]")
{
	using namespace UE::StateStream;
	using FCompA = TStateStreamBaseComponent<float, 3>;

	// World teardown: the producer is gone and its last tick closed, but the scene's consumer still holds the
	// manager, so the stream is alive. A handle released then must no-op rather than write outside a tick.
	TEntityStateStream<FStateStreamBaseEntity>* StateStreamPtr = new TEntityStateStream<FStateStreamBaseEntity>();
	TSharedPtr<FStateStreamManager, ESPMode::ThreadSafe> ManagerPtr = MakeShared<FStateStreamManager>();
	ManagerPtr->RegisterStateStream<FTestProducerType>(StateStreamPtr);
	FStateStreamConsumer Consumer(ManagerPtr, GetConsumerTypeId<FTestConsumerType>());
	Consumer.AddStateStream(StateStreamPtr);

	TStateStreamHandle<FStateStreamBaseEntity> Entity;
	{
		FStateStreamProducer Producer(ManagerPtr, FTestProducerType());
		Producer.BeginProducerTick();
		Entity = GetProducerProxy(*StateStreamPtr).AddEntityData(FStateStreamBaseEntity());
		Entity.SetComponentData(FCompA(1.0f));
		Producer.EndProducerTick(10, ETickCloseMode::Force);
	}
	const uint32 EntityIndex = Entity.GetEntityIndex();

	ManagerPtr->DisableStreamHandleAccess();
	CHECK(Entity.GetStateStream() == nullptr);

	Entity.SetComponentData(FCompA(2.0f));
	Entity.ReleaseEntityData();
	CHECK_FALSE(Entity.IsHandleValid());

	// Only handles lose access: the consumer still reads what was published
	Consumer.BeginConsumerFrame(10);
	CHECK_EQUAL(GetConsumerProxy(*StateStreamPtr).GetComponentData<FCompA>(EntityIndex).ComponentData, 1.0f);
	Consumer.EndConsumerFrame();

	Consumer.RemoveStateStream(StateStreamPtr);
}

TEST_CASE("StateStream::TickChainReleased", "[StateStream]")
{
	using namespace UE::StateStream;

	// Destroying the stream frees its retained ticks: only this reference is left on the first one
	TRefCountPtr<Private::FProducerTick<FStateStreamBaseEntity>> FirstTick;
	{
		TEntityStateStream<FStateStreamBaseEntity>* StateStreamPtr = new TEntityStateStream<FStateStreamBaseEntity>();
		TSharedPtr<FStateStreamManager, ESPMode::ThreadSafe> ManagerPtr = MakeShared<FStateStreamManager>();
		ManagerPtr->RegisterStateStream<FTestProducerType>(StateStreamPtr);
		FStateStreamProducer Producer(ManagerPtr, FTestProducerType());

		for (int32 TickTime = 10; TickTime <= 30; TickTime += 10)
		{
			Producer.BeginProducerTick();
			Producer.EndProducerTick(TickTime);
			if (!FirstTick)
			{
				FirstTick = GetProducerProxy(*StateStreamPtr).GetProducerTick<EComponentTickType::Newest>();
			}
		}
		CHECK(FirstTick->GetRefCount() > 1u);
	}
	CHECK_EQUAL(FirstTick->GetRefCount(), 1u);
}

TEST_CASE("StateStream::ProducerReclaimsRetiredTicks", "[StateStream]")
{
	using namespace UE::StateStream;
	using FCompA = TStateStreamBaseComponent<float, 3>;

	TEntityStateStream<FStateStreamBaseEntity>* StateStreamPtr = new TEntityStateStream<FStateStreamBaseEntity>();
	TEntityStateStream<FStateStreamBaseEntity>& StateStream = *StateStreamPtr;
	TSharedPtr<FStateStreamManager, ESPMode::ThreadSafe> ManagerPtr = MakeShared<FStateStreamManager>();

	ManagerPtr->RegisterStateStream<FTestProducerType>(StateStreamPtr);
	FStateStreamProducer Producer(ManagerPtr, FTestProducerType());
	FStateStreamConsumer Consumer(ManagerPtr, GetConsumerTypeId<FTestConsumerType>());
	Consumer.AddStateStream(StateStreamPtr);

	Producer.BeginProducerTick();
	auto EntityA = GetProducerProxy(StateStream).AddEntityData(FStateStreamBaseEntity());
	auto EntityB = GetProducerProxy(StateStream).AddEntityData(FStateStreamBaseEntity());
	EntityA.SetComponentData(FCompA(1.0f));
	EntityB.SetComponentData(FCompA(1.0f));
	Producer.EndProducerTick(10);
	const int32 EntityIndexB = EntityB.GetEntityIndex();

	Producer.BeginProducerTick();
	EntityB.ReleaseEntityData();
	Producer.EndProducerTick(20);

	// The consumer keeps a deleted entity until it retires the deletion tick
	Consumer.BeginConsumerFrame(20.0f);
	CHECK(GetConsumerProxy(StateStream).HasDeletedEntity(EntityIndexB));
	Consumer.EndConsumerFrame();
	CHECK_EQUAL(GetConsumerProxy(StateStream).NumValidEntities(), 2);

	// Landing exactly on tick 2 retains only it, so tick 1 goes (its reuse is covered by TickPoolReuse)
	Producer.BeginProducerTick();
	CHECK_EQUAL(GetProducerProxy(StateStream).NumProducerTicks(), 1);
	CHECK_EQUAL(GetProducerProxy(StateStream).NumStoredEntities(), 2);
	Producer.EndProducerTick(30);

	Consumer.BeginConsumerFrame(30.0f);
	Consumer.EndConsumerFrame();

	// The consumer let go of B, but freeing it is the producer's job
	CHECK_EQUAL(GetConsumerProxy(StateStream).NumValidEntities(), 1);
	CHECK_EQUAL(GetProducerProxy(StateStream).NumStoredEntities(), 2);
	CHECK_EQUAL(GetProducerProxy(StateStream).NumProducerTicks(), 2);

	// Tick 2 is reclaimed now, and with it B and its component data
	Producer.BeginProducerTick();
	CHECK_EQUAL(GetProducerProxy(StateStream).NumProducerTicks(), 1);
	CHECK_EQUAL(GetProducerProxy(StateStream).NumStoredEntities(), 1);
	CHECK_EQUAL(GetProducerProxy(StateStream).NumStoredComponents<FCompA>(), 1);
	EntityA.ReleaseEntityData();
	Producer.EndProducerTick(40);
}

TEST_CASE("StateStream::TickPoolReuse", "[StateStream]")
{
	using namespace UE::StateStream;
	using FCompA = TStateStreamBaseComponent<float, 3>;

	TEntityStateStream<FStateStreamBaseEntity>* StateStreamPtr = new TEntityStateStream<FStateStreamBaseEntity>();
	TEntityStateStream<FStateStreamBaseEntity>& StateStream = *StateStreamPtr;
	TSharedPtr<FStateStreamManager, ESPMode::ThreadSafe> ManagerPtr = MakeShared<FStateStreamManager>();

	ManagerPtr->RegisterStateStream<FTestProducerType>(StateStreamPtr);
	FStateStreamProducer Producer(ManagerPtr, FTestProducerType());
	FStateStreamConsumer Consumer(ManagerPtr, GetConsumerTypeId<FTestConsumerType>());
	Consumer.AddStateStream(StateStreamPtr);

	Producer.BeginProducerTick();
	auto EntityA = GetProducerProxy(StateStream).AddEntityData(FStateStreamBaseEntity());
	EntityA.SetComponentData(FCompA(10.0f));
	Producer.EndProducerTick(10);

	for (int32 TickTime = 20; TickTime <= 30; TickTime += 10)
	{
		Producer.BeginProducerTick();
		EntityA.SetComponentData(FCompA(float(TickTime)));
		Producer.EndProducerTick(TickTime);
	}
	CHECK_EQUAL(GetProducerProxy(StateStream).NumPooledTicks(), 0);

	// Landing exactly on tick 3 retires ticks 1 and 2 at the next open: one becomes the new current tick,
	// the other waits in the pool
	Consumer.BeginConsumerFrame(30);
	Consumer.EndConsumerFrame();

	Producer.BeginProducerTick();
	CHECK_EQUAL(GetProducerProxy(StateStream).NumProducerTicks(), 1);
	CHECK_EQUAL(GetProducerProxy(StateStream).NumPooledTicks(), 1);
	EntityA.SetComponentData(FCompA(40.0f));
	Producer.EndProducerTick(40);

	// Nothing new to retire, so the next open takes the pooled tick instead of allocating one
	Producer.BeginProducerTick();
	CHECK_EQUAL(GetProducerProxy(StateStream).NumPooledTicks(), 0);
	EntityA.ReleaseEntityData();
	Producer.EndProducerTick(50);
}

#if UE_STATESTREAM_ALLOW_TICK_FUSING

TEST_CASE("StateStream::TickFusingSharedLane", "[StateStream]")
{
	using namespace UE::StateStream;
	using FCompA = TStateStreamBaseComponent<float, 3>;
	using FCompSecond = TStateStreamBaseComponent<float, 102>;
	constexpr int32 MaxRetainedTicks = TEntityStateStream<FStateStreamBaseEntity>::MaxRetainedTicks;

	TSharedPtr<FStateStreamManager, ESPMode::ThreadSafe> ManagerPtr = MakeShared<FStateStreamManager>();

	// One producer tick spans every stream of its lane, so a fused tick must too: otherwise the consumer would
	// see one stream of the lane newer than the other.
	TEntityStateStream<FStateStreamBaseEntity>* BaseStreamPtr = new TEntityStateStream<FStateStreamBaseEntity>();
	TEntityStateStream<FStateStreamSecondEntity>* SecondStreamPtr = new TEntityStateStream<FStateStreamSecondEntity>();
	ManagerPtr->RegisterStateStream<FTestProducerType>(BaseStreamPtr);
	ManagerPtr->RegisterStateStream<FTestProducerType>(SecondStreamPtr);
	FStateStreamProducer Producer(ManagerPtr, FTestProducerType());

	FStateStreamConsumer Consumer(ManagerPtr, GetConsumerTypeId<FTestConsumerType>());
	Consumer.AddStateStream(BaseStreamPtr);
	Consumer.AddStateStream(SecondStreamPtr);

	Producer.BeginProducerTick();
	auto BaseEntity = GetProducerProxy(*BaseStreamPtr).AddEntityData(FStateStreamBaseEntity());
	auto SecondEntity = GetProducerProxy(*SecondStreamPtr).AddEntityData(FStateStreamSecondEntity());
	BaseEntity.SetComponentData(FCompA(1.0f));
	SecondEntity.SetComponentData(FCompSecond(10.0f));
	Producer.EndProducerTick(1);

	const int32 LastTick = MaxRetainedTicks + 50;
	for (int32 Tick = 2; Tick <= LastTick; ++Tick)
	{
		Producer.BeginProducerTick();
		BaseEntity.SetComponentData(FCompA(float(Tick)));
		SecondEntity.SetComponentData(FCompSecond(float(Tick) * 10.0f));
		Producer.EndProducerTick(Tick);
	}
	CHECK(Producer.IsInTick());
	CHECK_EQUAL(GetProducerProxy(*BaseStreamPtr).NumProducerTicks(), uint32(MaxRetainedTicks));
	CHECK_EQUAL(GetProducerProxy(*SecondStreamPtr).NumProducerTicks(), uint32(MaxRetainedTicks));

	const int32 BaseIndex = BaseEntity.GetEntityIndex();
	const int32 SecondIndex = SecondEntity.GetEntityIndex();

	Consumer.BeginConsumerFrame(LastTick);
	CHECK_EQUAL(GetConsumerProxy(*BaseStreamPtr).GetConsumerTick<EComponentTickType::Published>()->TickTime, MaxRetainedTicks);
	CHECK_EQUAL(GetConsumerProxy(*SecondStreamPtr).GetConsumerTick<EComponentTickType::Published>()->TickTime, MaxRetainedTicks);
	Consumer.EndConsumerFrame();

	// One close publishes the writes both streams fused while stalled, in a single batch
	Producer.BeginProducerTick();
	Producer.EndProducerTick(LastTick + 1);
	CHECK(!Producer.IsInTick());

	Consumer.BeginConsumerFrame(LastTick + 1);
	CHECK_EQUAL(GetConsumerProxy(*BaseStreamPtr).GetConsumerTick<EComponentTickType::Published>()->TickTime, LastTick + 1);
	CHECK_EQUAL(GetConsumerProxy(*SecondStreamPtr).GetConsumerTick<EComponentTickType::Published>()->TickTime, LastTick + 1);
	CHECK_EQUAL(GetConsumerProxy(*BaseStreamPtr).GetComponentData<FCompA>(BaseIndex).ComponentData, float(LastTick));
	CHECK_EQUAL(GetConsumerProxy(*SecondStreamPtr).GetComponentData<FCompSecond>(SecondIndex).ComponentData, float(LastTick) * 10.0f);
	Consumer.EndConsumerFrame();

	Producer.BeginProducerTick();
	BaseEntity.ReleaseEntityData();
	SecondEntity.ReleaseEntityData();
	Producer.EndProducerTick(LastTick + 2);

	Consumer.RemoveStateStreams({BaseStreamPtr->GetStreamId(), SecondStreamPtr->GetStreamId()});
}

#endif // UE_STATESTREAM_ALLOW_TICK_FUSING

TEST_CASE("StateStream::RepeatFrameAfterExactLanding", "[StateStream]")
{
	using namespace UE::StateStream;
	using FCompA = TStateStreamBaseComponent<float, 3>;

	TEntityStateStream<FStateStreamBaseEntity>* StateStreamPtr = new TEntityStateStream<FStateStreamBaseEntity>();
	TEntityStateStream<FStateStreamBaseEntity>& StateStream = *StateStreamPtr;
	TSharedPtr<FStateStreamManager, ESPMode::ThreadSafe> ManagerPtr = MakeShared<FStateStreamManager>();

	ManagerPtr->RegisterStateStream<FTestProducerType>(StateStreamPtr);
	FStateStreamProducer Producer(ManagerPtr, FTestProducerType());
	FStateStreamConsumer Consumer(ManagerPtr, GetConsumerTypeId<FTestConsumerType>());
	Consumer.AddStateStream(StateStreamPtr);

	Producer.BeginProducerTick();
	auto EntityA = GetProducerProxy(StateStream).AddEntityData(FStateStreamBaseEntity());
	auto EntityB = GetProducerProxy(StateStream).AddEntityData(FStateStreamBaseEntity());
	EntityA.SetComponentData(FCompA(1.0f));
	EntityB.SetComponentData(FCompA(1.0f));
	Producer.EndProducerTick(10);
	const int32 EntityIndexA = EntityA.GetEntityIndex();
	const int32 EntityIndexB = EntityB.GetEntityIndex();

	Producer.BeginProducerTick();
	EntityA.SetComponentData(FCompA(2.0f));
	EntityB.ReleaseEntityData();
	Producer.EndProducerTick(20);

	Consumer.BeginConsumerFrame(20.0f);
	Consumer.EndConsumerFrame();
	CHECK_EQUAL(GetConsumerProxy(StateStream).GetComponentData<FCompA>(EntityIndexA).ComponentData, 2.0f);

	// The producer reclaims tick 1 and unlinks tick 2's PrevTick while the consumer runs again on tick 2
	Producer.BeginProducerTick();
	CHECK_EQUAL(GetProducerProxy(StateStream).NumProducerTicks(), 1);

	// Same time: the deleted B is still held but not visited, and A keeps tick 2's value
	Consumer.BeginConsumerFrame(20.0f);
	CHECK_FALSE(GetConsumerProxy(StateStream).HasDeletedEntity(EntityIndexB));
	Consumer.EndConsumerFrame();
	CHECK_EQUAL(GetConsumerProxy(StateStream).NumValidEntities(), 2);
	CHECK_EQUAL(GetConsumerProxy(StateStream).GetComponentData<FCompA>(EntityIndexA).ComponentData, 2.0f);

	Producer.EndProducerTick(30);
	Consumer.BeginConsumerFrame(30.0f);
	Consumer.EndConsumerFrame();
	CHECK_EQUAL(GetConsumerProxy(StateStream).NumValidEntities(), 1);

	Producer.BeginProducerTick();
	CHECK_EQUAL(GetProducerProxy(StateStream).NumStoredEntities(), 1);
	EntityA.ReleaseEntityData();
	Producer.EndProducerTick(40);
}

TEST_CASE("StateStream::MidFrameConsumerWindows", "[StateStream]")
{
	using namespace UE::StateStream;
	using FCompA = TStateStreamBaseComponent<float, 3>;

	TEntityStateStream<FStateStreamBaseEntity>* StateStreamPtr = new TEntityStateStream<FStateStreamBaseEntity>();
	TEntityStateStream<FStateStreamBaseEntity>& StateStream = *StateStreamPtr;
	TSharedPtr<FStateStreamManager, ESPMode::ThreadSafe> ManagerPtr = MakeShared<FStateStreamManager>();

	ManagerPtr->RegisterStateStream<FTestProducerType>(StateStreamPtr);
	FStateStreamProducer Producer(ManagerPtr, FTestProducerType());
	FStateStreamConsumer Consumer(ManagerPtr, GetConsumerTypeId<FTestConsumerType>());
	Consumer.AddStateStream(StateStreamPtr);

	auto Created = [&StateStream](int32 EntityIndex) { return GetConsumerProxy(StateStream).HasCreatedEntity(EntityIndex); };
	auto Deleted = [&StateStream](int32 EntityIndex) { return GetConsumerProxy(StateStream).HasDeletedEntity(EntityIndex); };

	// Mid-frame scene updates close same-time ticks: a creation and a later deletion land in different windows
	Producer.BeginProducerTick();
	auto EntityA = GetProducerProxy(StateStream).AddEntityData(FStateStreamBaseEntity());
	EntityA.SetComponentData(FCompA(1.0f));
	Producer.EndProducerTick(10);
	const int32 EntityIndexA = EntityA.GetEntityIndex();

	Consumer.BeginConsumerFrame(10.0f);
	CHECK(Created(EntityIndexA));
	CHECK_FALSE(Deleted(EntityIndexA));
	Consumer.EndConsumerFrame();

	Producer.BeginProducerTick();
	EntityA.ReleaseEntityData();
	Producer.EndProducerTick(10);

	Consumer.BeginConsumerFrame(10.0f);
	CHECK_FALSE(Created(EntityIndexA));
	CHECK(Deleted(EntityIndexA));
	Consumer.EndConsumerFrame();

	// A consumer time one frame behind targets every tick at the next time, so the deletion closed there later fires
	// on its next frame, without waiting for that time
	Producer.BeginProducerTick();
	auto EntityB = GetProducerProxy(StateStream).AddEntityData(FStateStreamBaseEntity());
	EntityB.SetComponentData(FCompA(1.0f));
	Producer.EndProducerTick(20);
	const int32 EntityIndexB = EntityB.GetEntityIndex();

	Consumer.BeginConsumerFrame(10.0f);
	CHECK(Created(EntityIndexB));
	Consumer.EndConsumerFrame();

	Producer.BeginProducerTick();
	EntityB.ReleaseEntityData();
	Producer.EndProducerTick(20);

	Consumer.BeginConsumerFrame(10.0f);
	CHECK_FALSE(Created(EntityIndexB));
	CHECK(Deleted(EntityIndexB));
	Consumer.EndConsumerFrame();

	Consumer.BeginConsumerFrame(20.0f);
	CHECK_FALSE(Created(EntityIndexB));
	CHECK_FALSE(Deleted(EntityIndexB));
	Consumer.EndConsumerFrame();

	// Only a creation and deletion with no consumer frame in between share a window
	Producer.BeginProducerTick();
	auto EntityC = GetProducerProxy(StateStream).AddEntityData(FStateStreamBaseEntity());
	EntityC.SetComponentData(FCompA(1.0f));
	Producer.EndProducerTick(30);
	const int32 EntityIndexC = EntityC.GetEntityIndex();

	Producer.BeginProducerTick();
	EntityC.ReleaseEntityData();
	Producer.EndProducerTick(30);

	Consumer.BeginConsumerFrame(30.0f);
	CHECK(Created(EntityIndexC));
	CHECK(Deleted(EntityIndexC));
	CHECK(GetConsumerProxy(StateStream).HasValidComponent<FCompA>(EntityIndexC));
	CHECK_EQUAL(GetConsumerProxy(StateStream).GetComponentData<FCompA>(EntityIndexC).ComponentData, 1.0f);
	Consumer.EndConsumerFrame();

	// A creation and deletion in one tick keep their data readable for that window, and do not ghost into the next
	Producer.BeginProducerTick();
	auto EntityD = GetProducerProxy(StateStream).AddEntityData(FStateStreamBaseEntity());
	EntityD.SetComponentData(FCompA(4.0f));
	const int32 EntityIndexD = EntityD.GetEntityIndex();
	EntityD.ReleaseEntityData();
	Producer.EndProducerTick(40);

	Consumer.BeginConsumerFrame(40.0f);
	CHECK(Created(EntityIndexD));
	CHECK(Deleted(EntityIndexD));
	CHECK(GetConsumerProxy(StateStream).HasValidComponent<FCompA>(EntityIndexD));
	CHECK_EQUAL(GetConsumerProxy(StateStream).GetComponentData<FCompA>(EntityIndexD).ComponentData, 4.0f);
	Consumer.EndConsumerFrame();

	Producer.BeginProducerTick();
	Producer.EndProducerTick(50);

	// Between the two ticks, so the deletion tick is still retained as the previous keyframe
	Consumer.BeginConsumerFrame(45.0f);
	CHECK_FALSE(Created(EntityIndexD));
	CHECK_FALSE(Deleted(EntityIndexD));
	CHECK_FALSE(GetConsumerProxy(StateStream).HasValidComponent<FCompA>(EntityIndexD));
	Consumer.EndConsumerFrame();
}

TEST_CASE("StateStream::SameTimeTicksInterpolation", "[StateStream]")
{
	using namespace UE::StateStream;
	using FCompA = TStateStreamBaseComponent<float, 3>;

	TEntityStateStream<FStateStreamBaseEntity>* StateStreamPtr = new TEntityStateStream<FStateStreamBaseEntity>();
	TEntityStateStream<FStateStreamBaseEntity>& StateStream = *StateStreamPtr;
	TSharedPtr<FStateStreamManager, ESPMode::ThreadSafe> ManagerPtr = MakeShared<FStateStreamManager>();

	ManagerPtr->RegisterStateStream<FTestProducerType>(StateStreamPtr);
	FStateStreamProducer Producer(ManagerPtr, FTestProducerType());
	FStateStreamConsumer Consumer(ManagerPtr, GetConsumerTypeId<FTestConsumerType>());
	Consumer.AddStateStream(StateStreamPtr);

	auto Value = [&StateStream](int32 EntityIndex) { return GetConsumerProxy(StateStream).GetComponentData<FCompA>(EntityIndex).ComponentData; };
	auto Created = [&StateStream](int32 EntityIndex) { return GetConsumerProxy(StateStream).HasCreatedEntity(EntityIndex); };

	Producer.BeginProducerTick();
	auto EntityA = GetProducerProxy(StateStream).AddEntityData(FStateStreamBaseEntity());
	auto EntityB = GetProducerProxy(StateStream).AddEntityData(FStateStreamBaseEntity());
	EntityA.SetComponentData(FCompA(1.0f));
	EntityB.SetComponentData(FCompA(10.0f));
	Producer.EndProducerTick(0);
	const int32 EntityIndexA = EntityA.GetEntityIndex();
	const int32 EntityIndexB = EntityB.GetEntityIndex();

	Consumer.BeginConsumerFrame(0);
	Consumer.EndConsumerFrame();

	// One frame sealed twice: A is written only by its first tick, B by both, and C created by the second
	Producer.BeginProducerTick();
	EntityA.SetComponentData(FCompA(2.0f));
	EntityB.SetComponentData(FCompA(20.0f));
	Producer.EndProducerTick(100);

	Producer.BeginProducerTick();
	EntityB.SetComponentData(FCompA(30.0f));
	auto EntityC = GetProducerProxy(StateStream).AddEntityData(FStateStreamBaseEntity());
	EntityC.SetComponentData(FCompA(5.0f));
	Producer.EndProducerTick(100);
	const int32 EntityIndexC = EntityC.GetEntityIndex();

	// Halfway, the lerp runs from the previous time's values to the newest tick's, and sees the second tick's creation
	Consumer.BeginConsumerFrame(50);
	CHECK(FMath::IsNearlyEqual(Value(EntityIndexA), 1.5f));
	CHECK(FMath::IsNearlyEqual(Value(EntityIndexB), 20.0f));
	CHECK(Created(EntityIndexC));
	Consumer.EndConsumerFrame();

	// Still toward the same time with nothing new: A, written only by the first tick, keeps blending, and C's
	// creation is not seen twice
	Consumer.BeginConsumerFrame(75);
	CHECK(FMath::IsNearlyEqual(Value(EntityIndexA), 1.75f));
	CHECK(FMath::IsNearlyEqual(Value(EntityIndexB), 25.0f));
	CHECK_FALSE(Created(EntityIndexC));
	Consumer.EndConsumerFrame();

	Consumer.BeginConsumerFrame(100);
	CHECK(FMath::IsNearlyEqual(Value(EntityIndexA), 2.0f));
	CHECK(FMath::IsNearlyEqual(Value(EntityIndexB), 30.0f));
	CHECK(FMath::IsNearlyEqual(Value(EntityIndexC), 5.0f));
	CHECK_FALSE(Created(EntityIndexC));
	Consumer.EndConsumerFrame();

	Producer.BeginProducerTick();
	EntityA.ReleaseEntityData();
	EntityB.ReleaseEntityData();
	EntityC.ReleaseEntityData();
	Producer.EndProducerTick(200);
}

TEST_CASE("StateStream::SameTimeTicksDeletion", "[StateStream]")
{
	using namespace UE::StateStream;
	using FCompA = TStateStreamBaseComponent<float, 3>;

	TEntityStateStream<FStateStreamBaseEntity>* StateStreamPtr = new TEntityStateStream<FStateStreamBaseEntity>();
	TEntityStateStream<FStateStreamBaseEntity>& StateStream = *StateStreamPtr;
	TSharedPtr<FStateStreamManager, ESPMode::ThreadSafe> ManagerPtr = MakeShared<FStateStreamManager>();

	ManagerPtr->RegisterStateStream<FTestProducerType>(StateStreamPtr);
	FStateStreamProducer Producer(ManagerPtr, FTestProducerType());
	FStateStreamConsumer Consumer(ManagerPtr, GetConsumerTypeId<FTestConsumerType>());
	Consumer.AddStateStream(StateStreamPtr);

	Producer.BeginProducerTick();
	auto EntityA = GetProducerProxy(StateStream).AddEntityData(FStateStreamBaseEntity());
	auto EntityD = GetProducerProxy(StateStream).AddEntityData(FStateStreamBaseEntity());
	EntityA.SetComponentData(FCompA(1.0f));
	EntityD.SetComponentData(FCompA(10.0f));
	Producer.EndProducerTick(0);
	const int32 EntityIndexD = EntityD.GetEntityIndex();

	Consumer.BeginConsumerFrame(0);
	Consumer.EndConsumerFrame();

	// One frame sealed twice: D is deleted by the first tick, A written by both
	Producer.BeginProducerTick();
	EntityD.ReleaseEntityData();
	EntityA.SetComponentData(FCompA(2.0f));
	Producer.EndProducerTick(100);

	Producer.BeginProducerTick();
	EntityA.SetComponentData(FCompA(3.0f));
	Producer.EndProducerTick(100);

	// The part-way frame sees D's deletion
	Consumer.BeginConsumerFrame(50);
	CHECK(GetConsumerProxy(StateStream).HasDeletedEntity(EntityIndexD));
	Consumer.EndConsumerFrame();

	// The first tick is retained after a part-way frame, so D is still held, but its deletion-tick Dirty tags
	// must not come back with the re-lerp of the same-time predecessors: only A is dirty
	Consumer.BeginConsumerFrame(75);
	CHECK_FALSE(GetConsumerProxy(StateStream).HasDeletedEntity(EntityIndexD));
	CHECK_FALSE(GetConsumerProxy(StateStream).HasDirtyComponent<FCompA>(EntityIndexD));
	CHECK_EQUAL(GetConsumerProxy(StateStream).NumDirtyComponents<FCompA>(), 1);
	Consumer.EndConsumerFrame();

	Consumer.BeginConsumerFrame(100);
	Consumer.EndConsumerFrame();

	Producer.BeginProducerTick();
	EntityA.ReleaseEntityData();
	Producer.EndProducerTick(200);
}

TEST_CASE("StateStream::SameTimeTicksDeletionThreeSeals", "[StateStream]")
{
	using namespace UE::StateStream;
	using FCompA = TStateStreamBaseComponent<float, 3>;

	TEntityStateStream<FStateStreamBaseEntity>* StateStreamPtr = new TEntityStateStream<FStateStreamBaseEntity>();
	TEntityStateStream<FStateStreamBaseEntity>& StateStream = *StateStreamPtr;
	TSharedPtr<FStateStreamManager, ESPMode::ThreadSafe> ManagerPtr = MakeShared<FStateStreamManager>();

	ManagerPtr->RegisterStateStream<FTestProducerType>(StateStreamPtr);
	FStateStreamProducer Producer(ManagerPtr, FTestProducerType());
	FStateStreamConsumer Consumer(ManagerPtr, GetConsumerTypeId<FTestConsumerType>());
	Consumer.AddStateStream(StateStreamPtr);

	Producer.BeginProducerTick();
	auto EntityA = GetProducerProxy(StateStream).AddEntityData(FStateStreamBaseEntity());
	auto EntityE = GetProducerProxy(StateStream).AddEntityData(FStateStreamBaseEntity());
	EntityA.SetComponentData(FCompA(1.0f));
	EntityE.SetComponentData(FCompA(10.0f));
	Producer.EndProducerTick(0);
	const int32 EntityIndexE = EntityE.GetEntityIndex();

	Consumer.BeginConsumerFrame(0);
	Consumer.EndConsumerFrame();

	// One frame sealed three times: E is written by the first tick and deleted by the second, A written by the third
	Producer.BeginProducerTick();
	EntityE.SetComponentData(FCompA(20.0f));
	Producer.EndProducerTick(100);

	Producer.BeginProducerTick();
	EntityE.ReleaseEntityData();
	Producer.EndProducerTick(100);

	Producer.BeginProducerTick();
	EntityA.SetComponentData(FCompA(3.0f));
	Producer.EndProducerTick(100);

	Consumer.BeginConsumerFrame(50);
	CHECK(GetConsumerProxy(StateStream).HasDeletedEntity(EntityIndexE));
	Consumer.EndConsumerFrame();

	// The first tick's Dirty tags, combined after the second's, must not bring E back
	Consumer.BeginConsumerFrame(75);
	CHECK_FALSE(GetConsumerProxy(StateStream).HasDeletedEntity(EntityIndexE));
	CHECK_FALSE(GetConsumerProxy(StateStream).HasDirtyComponent<FCompA>(EntityIndexE));
	CHECK_EQUAL(GetConsumerProxy(StateStream).NumDirtyComponents<FCompA>(), 1);
	Consumer.EndConsumerFrame();

	Consumer.BeginConsumerFrame(100);
	Consumer.EndConsumerFrame();

	Producer.BeginProducerTick();
	EntityA.ReleaseEntityData();
	Producer.EndProducerTick(200);
}

TEST_CASE("StateStream::OneSystemPerPayload", "[StateStream]")
{
	using namespace UE::StateStream;

	TEntityStateStream<FStateStreamBaseEntity>* StateStreamPtr = new TEntityStateStream<FStateStreamBaseEntity>();
	TEntityStateStream<FStateStreamBaseEntity>& StateStream = *StateStreamPtr;
	TSharedPtr<FStateStreamManager, ESPMode::ThreadSafe> ManagerPtr = MakeShared<FStateStreamManager>();
	FStateStreamManager& ManagerImpl = *ManagerPtr;

	ManagerImpl.RegisterStateStream<FTestProducerType>(StateStreamPtr);
	FStateStreamProducer Producer(ManagerPtr, FTestProducerType());
	FStateStreamConsumer Consumer(ManagerPtr, GetConsumerTypeId<FTestConsumerType>());
	Consumer.AddStateStream(StateStreamPtr);

	// Two distinct lambdas against the same payload (the one EntitySetup already uses): the payload
	// type, not the lambda type, keys the system, so only the first registration ever runs.
	int32 FirstCount = 0;
	int32 SecondCount = 0;

	Producer.BeginProducerTick();
	auto EntityA = GetProducerProxy(StateStream).AddEntityData(FStateStreamBaseEntity());
	auto EntityB = GetProducerProxy(StateStream).AddEntityData(FStateStreamBaseEntity());
	EntityA.EnqueueQuerySystem<"UpdateBaseComponent", FTestConsumerType>(1.0f, 2.0f,
		[&FirstCount](const FStateStreamBaseEntity&, const float&, const float&) { ++FirstCount; });
	EntityB.EnqueueQuerySystem<"UpdateBaseComponent", FTestConsumerType>(1.0f, 2.0f,
		[&SecondCount](const FStateStreamBaseEntity&, const float&, const float&) { ++SecondCount; });
	Producer.EndProducerTick(10);

	Consumer.BeginConsumerFrame(10);
	Consumer.ExecuteRegisteredSystems();
	Consumer.EndConsumerFrame();

	CHECK_EQUAL(FirstCount, 2);
	CHECK_EQUAL(SecondCount, 0);

	Producer.BeginProducerTick();
	EntityA.ReleaseEntityData();
	EntityB.ReleaseEntityData();
	Producer.EndProducerTick(20);

}

namespace UE::StateStream
{
	// Dynamic-tag test types (file scope so GetTagTypeId sees stable names)
	struct FTestTagA {};
	struct FTestTagB {};
}

TEST_CASE("StateStream::DynamicTags", "[StateStream]")
{
	using namespace UE::StateStream;

	TEntityStateStream<FStateStreamBaseEntity>* StateStreamPtr = new TEntityStateStream<FStateStreamBaseEntity>();
	TEntityStateStream<FStateStreamBaseEntity>& StateStream = *StateStreamPtr;
	TSharedPtr<FStateStreamManager, ESPMode::ThreadSafe> ManagerPtr = MakeShared<FStateStreamManager>();
	FStateStreamManager& ManagerImpl = *ManagerPtr;

	ManagerImpl.RegisterStateStream<FTestProducerType>(StateStreamPtr);
	FStateStreamProducer Producer(ManagerPtr, FTestProducerType());
	// Single-threaded test: the consumer takes delivery of published ticks at BeginFrame.
	FStateStreamConsumer Consumer(ManagerPtr, GetConsumerTypeId<FTestConsumerType>());
	Consumer.AddStateStream(StateStreamPtr);

	using FComponentTypeA = TStateStreamBaseComponent<float,3>;

	// Tick 1: two entities; A gets a component and triggers TagA
	Producer.BeginProducerTick();
	auto EntityHandleA = GetProducerProxy(StateStream).AddEntityData(FStateStreamBaseEntity());
	auto EntityHandleB = GetProducerProxy(StateStream).AddEntityData(FStateStreamBaseEntity());
	EntityHandleA.SetComponentData(FComponentTypeA(1.0f));
	EntityHandleA.TriggerTagData<FTestTagA>();
	Producer.EndProducerTick(10);

	// Frame 1 observes tick 1: TagA fires exactly once, on entity A only
	Consumer.BeginConsumerFrame(10);
	{
		int32 Count = 0;
		int32 TaggedIndex = INDEX_NONE;
		GetConsumerProxy(StateStream).QueryTaggedEntities<FTestTagA>(
			[&Count, &TaggedIndex](const FStateStreamBaseEntity&, const int32 EntityIndex) { ++Count; TaggedIndex = EntityIndex; });
		CHECK_EQUAL(Count, 1);
		CHECK_EQUAL(TaggedIndex, static_cast<int32>(EntityHandleA.GetEntityIndex()));
		CHECK_EQUAL(GetConsumerProxy(StateStream).HasTaggedEntity<FTestTagA>(EntityHandleA.GetEntityIndex()), true);
		CHECK_EQUAL(GetConsumerProxy(StateStream).HasTaggedEntity<FTestTagA>(EntityHandleB.GetEntityIndex()), false);

		// Untriggered tag type: absent id resolves to an empty set
		int32 CountB = 0;
		GetConsumerProxy(StateStream).QueryTaggedEntities<FTestTagB>(
			[&CountB](const FStateStreamBaseEntity&, const int32) { ++CountB; });
		CHECK_EQUAL(CountB, 0);

		// Filter composition: dynamic tag AND component validity
		int32 FilterCount = 0;
		GetConsumerProxy(StateStream).QueryFilteredEntities(Filter::Tagged<FTestTagA> && Filter::Valid<FComponentTypeA>,
			[&FilterCount](const FStateStreamBaseEntity&, const int32, const TComponentIterator<FStateStreamBaseEntity>&) { ++FilterCount; });
		CHECK_EQUAL(FilterCount, 1);
	}
	Consumer.EndConsumerFrame();

	// Ticks 2+3 land in one render window, tagging different entities: the union yields both
	Producer.BeginProducerTick();
	EntityHandleA.TriggerTagData<FTestTagB>();
	Producer.EndProducerTick(20);
	Producer.BeginProducerTick();
	EntityHandleB.TriggerTagData<FTestTagB>();
	Producer.EndProducerTick(30);

	Consumer.BeginConsumerFrame(30);
	{
		int32 Count = 0;
		GetConsumerProxy(StateStream).QueryTaggedEntities<FTestTagB>(
			[&Count](const FStateStreamBaseEntity&, const int32) { ++Count; });
		CHECK_EQUAL(Count, 2);
		// One-shot: TagA (consumed by frame 1) is gone
		CHECK_EQUAL(GetConsumerProxy(StateStream).HasTaggedEntity<FTestTagA>(EntityHandleA.GetEntityIndex()), false);
	}
	Consumer.EndConsumerFrame();

	// A frame with no new game ticks observes an empty window: nothing fires again
	Consumer.BeginConsumerFrame(30);
	{
		int32 Count = 0;
		GetConsumerProxy(StateStream).QueryTaggedEntities<FTestTagB>(
			[&Count](const FStateStreamBaseEntity&, const int32) { ++Count; });
		CHECK_EQUAL(Count, 0);
	}
	Consumer.EndConsumerFrame();

	Producer.BeginProducerTick();
	EntityHandleA.ReleaseEntityData();
	EntityHandleB.ReleaseEntityData();
	Producer.EndProducerTick(40);

}

TEST_CASE("StateStream::ConsumerQueries", "[StateStream]")
{
	using namespace UE::StateStream;
	using namespace UE::StateStream::Filter;
	using FCompA = TStateStreamBaseComponent<float, 3>;
	using FCompB = TStateStreamBaseComponent<float, 6>;
	using FContext = TEntityConsumerContext<FStateStreamBaseEntity>;

	struct FQueryTag {};

	// A consumer that binds nothing, so it mixes in the walks and takes the default gate: every entity
	// a walk selects is its business.
	class FQueryConsumer
	:	public FStateStreamConsumer
	,	public TEntityConsumerQueries<FQueryConsumer>
	{
	public:
		using FStateStreamConsumer::FStateStreamConsumer;
	};

	TSharedPtr<FStateStreamManager, ESPMode::ThreadSafe> ManagerPtr = MakeShared<FStateStreamManager>();
	FStateStreamManager& ManagerImpl = *ManagerPtr;

	TEntityStateStream<FStateStreamBaseEntity>* StateStreamPtr = new TEntityStateStream<FStateStreamBaseEntity>();
	TEntityStateStream<FStateStreamBaseEntity>& StateStream = *StateStreamPtr;
	ManagerImpl.RegisterStateStream<FTestProducerType>(StateStreamPtr);
	FStateStreamProducer Producer(ManagerPtr, FTestProducerType());
	FQueryConsumer Consumer(ManagerPtr, GetConsumerTypeId<FTestConsumerType>());
	Consumer.AddStateStream(StateStreamPtr);

	// The stream is reachable through the consumer only because the consumer subscribed to its lane.
	CHECK_EQUAL(Consumer.GetStateStream<FStateStreamBaseEntity>(), &StateStream);

	Producer.BeginProducerTick();
	// A marker on A lets the filtered walk prove GetEntityData reads the entity it visits.
	FStateStreamBaseEntity EntityDataA;
	EntityDataA.EntityIndex = 42;
	auto EntityA = GetProducerProxy(StateStream).AddEntityData(MoveTemp(EntityDataA));
	auto EntityB = GetProducerProxy(StateStream).AddEntityData(FStateStreamBaseEntity());
	EntityA.SetComponentData(FCompA(1.0f));
	EntityA.SetComponentData(FCompB(2.0f));
	EntityB.SetComponentData(FCompA(3.0f));
	EntityA.TriggerTagData<FQueryTag>();
	Producer.EndProducerTick(100);

	const int32 IndexA = EntityA.GetEntityIndex();
	const int32 IndexB = EntityB.GetEntityIndex();

	Consumer.BeginConsumerFrame(100);

	// Counts and per-entity predicates agree with the proxy they forward to.
	CHECK_EQUAL(Consumer.NumValidEntities<FStateStreamBaseEntity>(), 2);
	CHECK_EQUAL((Consumer.NumValidComponents<FStateStreamBaseEntity, FCompA>()), 2);
	CHECK_EQUAL((Consumer.NumValidComponents<FStateStreamBaseEntity, FCompB>()), 1);
	CHECK_EQUAL((Consumer.NumDirtyComponents<FStateStreamBaseEntity, FCompA>()), 2);
	CHECK((Consumer.HasValidComponent<FStateStreamBaseEntity, FCompA>(IndexA)));
	CHECK((Consumer.HasDirtyComponent<FStateStreamBaseEntity, FCompA>(IndexA)));
	CHECK_FALSE((Consumer.HasValidComponent<FStateStreamBaseEntity, FCompB>(IndexB)));
	CHECK(Consumer.HasCreatedEntity<FStateStreamBaseEntity>(IndexA));
	CHECK_FALSE(Consumer.HasDeletedEntity<FStateStreamBaseEntity>(IndexA));
	CHECK((Consumer.HasTaggedEntity<FStateStreamBaseEntity, FQueryTag>(IndexA)));
	CHECK_FALSE((Consumer.HasTaggedEntity<FStateStreamBaseEntity, FQueryTag>(IndexB)));

	FCompA ExtractedA(0.0f);
	CHECK((Consumer.ExtractComponentData<FStateStreamBaseEntity, FCompA>(IndexA, ExtractedA)));
	CHECK_EQUAL(ExtractedA.ComponentData, 1.0f);

	FCompB ExtractedB(0.0f);
	CHECK_FALSE((Consumer.ExtractComponentData<FStateStreamBaseEntity, FCompB>(IndexB, ExtractedB)));

	// Entity and component walks: no caller ever names the entity type - the context does, and the
	// context comes from the callable's second parameter.
	TArray<int32> Visited;
	Consumer.ForeachValidEntities([&Visited](const FStateStreamBaseEntity&, const FContext& Context)
	{
		Visited.Add(Context.EntityIndex);
		CHECK(Context.bIsCreated);
	});
	Visited.Sort();
	CHECK_EQUAL(Visited.Num(), 2);

	float ComponentSum = 0.0f;
	Consumer.ForeachDirtyComponents([&ComponentSum](const FCompA& ComponentData, const FContext&)
	{
		ComponentSum += ComponentData.ComponentData;
	});
	CHECK_EQUAL(ComponentSum, 4.0f);

	int32 NumCreated = 0;
	Consumer.ForeachCreatedEntities([&NumCreated](const FStateStreamBaseEntity&, const FContext& Context)
	{
		++NumCreated;
		CHECK(Context.bIsCreated);
	});
	CHECK_EQUAL(NumCreated, 2);

	int32 NumTagged = 0;
	Consumer.ForeachTaggedEntities<FQueryTag>([&NumTagged, IndexA](const FStateStreamBaseEntity&, const FContext& Context)
	{
		++NumTagged;
		CHECK_EQUAL(Context.EntityIndex, IndexA);
	});
	CHECK_EQUAL(NumTagged, 1);

	int32 NumFiltered = 0;
	Consumer.ForeachFilteredComponents(Valid<FCompA> && Valid<FCompB>,
		[&NumFiltered, IndexA](const TComponentIterator<FStateStreamBaseEntity>& ComponentIterator, const FContext& Context)
		{
			++NumFiltered;
			CHECK_EQUAL(Context.EntityIndex, IndexA);
			CHECK_EQUAL(ComponentIterator.GetEntityData().EntityIndex, 42u);
			CHECK_EQUAL(ComponentIterator.GetComponentData<FCompB>().ComponentData, 2.0f);
		});
	CHECK_EQUAL(NumFiltered, 1);

	Consumer.EndConsumerFrame();

	// A deletion is only observable in the window that carries it, and Created is one-shot.
	Producer.BeginProducerTick();
	EntityB.ReleaseEntityData();
	Producer.EndProducerTick(200);

	Consumer.BeginConsumerFrame(200);

	int32 NumDeleted = 0;
	Consumer.ForeachDeletedEntities([&NumDeleted, IndexB](const FStateStreamBaseEntity&, const FContext& Context)
	{
		++NumDeleted;
		CHECK_EQUAL(Context.EntityIndex, IndexB);
		CHECK(Context.bIsDeleted);
	});
	CHECK_EQUAL(NumDeleted, 1);

	int32 NumStillCreated = 0;
	Consumer.ForeachCreatedEntities([&NumStillCreated](const FStateStreamBaseEntity&, const FContext&) { ++NumStillCreated; });
	CHECK_EQUAL(NumStillCreated, 0);

	Consumer.EndConsumerFrame();

	Producer.BeginProducerTick();
	EntityA.ReleaseEntityData();
	Producer.EndProducerTick(300);

	Consumer.RemoveStateStream(StateStreamPtr);
}

TEST_CASE("StateStream::NestedAndConcurrentCounts", "[StateStream]")
{
	using namespace UE::StateStream;
	using FCompA = TStateStreamBaseComponent<float, 3>;
	using FCompB = TStateStreamBaseComponent<float, 6>;

	TSharedPtr<FStateStreamManager, ESPMode::ThreadSafe> ManagerPtr = MakeShared<FStateStreamManager>();
	FStateStreamManager& ManagerImpl = *ManagerPtr;

	TEntityStateStream<FStateStreamBaseEntity>* StateStreamPtr = new TEntityStateStream<FStateStreamBaseEntity>();
	TEntityStateStream<FStateStreamBaseEntity>& StateStream = *StateStreamPtr;
	ManagerImpl.RegisterStateStream<FTestProducerType>(StateStreamPtr);
	FStateStreamProducer Producer(ManagerPtr, FTestProducerType());
	FStateStreamConsumer Consumer(ManagerPtr, GetConsumerTypeId<FTestConsumerType>());
	Consumer.AddStateStream(StateStreamPtr);

	// Enough entities to span several bit words. Every entity has A and every third one B; the third tick
	// rewrites every other A, so the valid and dirty counts differ.
	constexpr int32 NumEntities = 1000;
	constexpr int32 NumDirtyA = (NumEntities + 1) / 2;
	constexpr int32 NumValidB = (NumEntities + 2) / 3;

	TArray<TStateStreamHandle<FStateStreamBaseEntity>> Entities;
	Producer.BeginProducerTick();
	for (int32 Index = 0; Index < NumEntities; ++Index)
	{
		TStateStreamHandle<FStateStreamBaseEntity>& Entity = Entities.Add_GetRef(GetProducerProxy(StateStream).AddEntityData(FStateStreamBaseEntity()));
		Entity.SetComponentData(FCompA(1.0f));
		if (Index % 3 == 0)
		{
			Entity.SetComponentData(FCompB(2.0f));
		}
	}
	Producer.EndProducerTick(100);

	Consumer.BeginConsumerFrame(100);
	Consumer.EndConsumerFrame();

	// An empty tick, so the first tick's writes are no longer a keyframe of the window measured below
	Producer.BeginProducerTick();
	Producer.EndProducerTick(200);
	Consumer.BeginConsumerFrame(200);
	Consumer.EndConsumerFrame();

	Producer.BeginProducerTick();
	for (int32 Index = 0; Index < NumEntities; Index += 2)
	{
		Entities[Index].SetComponentData(FCompA(3.0f));
	}
	Producer.EndProducerTick(300);

	Consumer.BeginConsumerFrame(300);
	Private::TConsumerProxy<FStateStreamBaseEntity>& Proxy = GetConsumerProxy(StateStream);
	CHECK_EQUAL(Proxy.NumValidComponents<FCompA>(), NumEntities);
	CHECK_EQUAL(Proxy.NumDirtyComponents<FCompA>(), NumDirtyA);
	CHECK_EQUAL(Proxy.NumValidComponents<FCompB>(), NumValidB);
	CHECK_EQUAL(Proxy.NumDirtyComponents<FCompB>(), 0);

	// Counting inside a query callback must not disturb the query walking the same proxy
	int32 NumVisited = 0;
	bool bNestedCountsMatch = true;
	Proxy.QueryComponents<FCompA>([&Proxy, &NumVisited, &bNestedCountsMatch](const FStateStreamBaseEntity&, const FCompA&, int32)
	{
		++NumVisited;
		if (Proxy.NumDirtyComponents<FCompA>() != NumDirtyA || Proxy.NumValidComponents<FCompB>() != NumValidB)
		{
			bNestedCountsMatch = false;
		}
	});
	CHECK_EQUAL(NumVisited, NumDirtyA);
	CHECK(bNestedCountsMatch);

	// Counts share no scratch state, so two threads counting at once both get exact results
	std::atomic<int32> NumMismatches{0};
	const auto CountRepeatedly = [&Proxy, &NumMismatches]()
	{
		for (int32 Iteration = 0; Iteration < 1000; ++Iteration)
		{
			if (Proxy.NumValidComponents<FCompA>() != NumEntities || Proxy.NumDirtyComponents<FCompA>() != NumDirtyA
				|| Proxy.NumValidComponents<FCompB>() != NumValidB)
			{
				NumMismatches.fetch_add(1, std::memory_order_relaxed);
			}
		}
	};
	FThread FirstCounter(TEXT("StateStreamCounterA"), [&CountRepeatedly]()
	{
		CountRepeatedly();
	});
	FThread SecondCounter(TEXT("StateStreamCounterB"), [&CountRepeatedly]()
	{
		CountRepeatedly();
	});
	FirstCounter.Join();
	SecondCounter.Join();
	CHECK_EQUAL(NumMismatches.load(), 0);

	Consumer.EndConsumerFrame();

	Producer.BeginProducerTick();
	for (TStateStreamHandle<FStateStreamBaseEntity>& Entity : Entities)
	{
		Entity.ReleaseEntityData();
	}
	Producer.EndProducerTick(400);

	Consumer.RemoveStateStream(StateStreamPtr);
}

TEST_CASE("StateStream::MultipleProducerLanes", "[StateStream]")
{
	using namespace UE::StateStream;
	using FFastComponent = TStateStreamBaseComponent<float, 3>;
	using FSlowComponent = TStateStreamBaseComponent<float, 102>;

	// Two lanes driven at different rates, read by ONE consumer: the point of lanes. Each lane
	// interpolates from its OWN keyframes, so a single consumer time lands mid-tick on one lane and
	// exactly on a tick of the other.
	struct FFastProducerType {};
	struct FSlowProducerType {};

	TSharedPtr<FStateStreamManager, ESPMode::ThreadSafe> ManagerPtr = MakeShared<FStateStreamManager>();
	FStateStreamManager& ManagerImpl = *ManagerPtr;

	const uint32 FastLane = GetProducerTypeId<FFastProducerType>();
	const uint32 SlowLane = GetProducerTypeId<FSlowProducerType>();
	CHECK(FastLane != SlowLane);

	TEntityStateStream<FStateStreamBaseEntity>* FastStreamPtr = new TEntityStateStream<FStateStreamBaseEntity>();
	TEntityStateStream<FStateStreamSecondEntity>* SlowStreamPtr = new TEntityStateStream<FStateStreamSecondEntity>();
	TEntityStateStream<FStateStreamBaseEntity>& FastStream = *FastStreamPtr;
	TEntityStateStream<FStateStreamSecondEntity>& SlowStream = *SlowStreamPtr;

	ManagerImpl.RegisterStateStream<FFastProducerType>(FastStreamPtr);
	ManagerImpl.RegisterStateStream<FSlowProducerType>(SlowStreamPtr);

	// One consumer for both lanes.
	FStateStreamConsumer Consumer(ManagerPtr, GetConsumerTypeId<FTestConsumerType>());
	Consumer.AddStateStream(FastStreamPtr);
	Consumer.AddStateStream(SlowStreamPtr);
	CHECK_EQUAL(Consumer.GetProducerLanes().Num(), 2);

	// Real producers, one per lane, attached to the streams registered above rather than creating
	// their own. Each owns its lane and drives only that lane's streams.
	FStateStreamProducer FastProducer(ManagerPtr, FFastProducerType());
	FStateStreamProducer SlowProducer(ManagerPtr, FSlowProducerType());
	CHECK_EQUAL(FastProducer.GetLaneId(), FastLane);
	CHECK_EQUAL(SlowProducer.GetLaneId(), SlowLane);
	CHECK_FALSE(FastProducer.IsInTick());

	// Both streams are reachable through it, each from its own lane.
	CHECK_EQUAL(Consumer.GetStateStream<FStateStreamBaseEntity>(), &FastStream);
	CHECK_EQUAL(Consumer.GetStateStream<FStateStreamSecondEntity>(), &SlowStream);

	// Baseline: fast lane closes at 100, slow lane closes at 100.
	FastProducer.BeginProducerTick();
	CHECK(FastProducer.IsInTick());
	CHECK_FALSE(SlowProducer.IsInTick());   // lanes tick independently
	auto FastEntity = GetProducerProxy(FastStream).AddEntityData(FStateStreamBaseEntity());
	FastEntity.SetComponentData(FFastComponent(10.0f));
	FastProducer.EndProducerTick(100);

	SlowProducer.BeginProducerTick();
	auto SlowEntity = GetProducerProxy(SlowStream).AddEntityData(FStateStreamSecondEntity());
	SlowEntity.SetComponentData(FSlowComponent(100.0f));
	SlowProducer.EndProducerTick(100);

	// The fast lane closes TWO more ticks while the slow lane closes one: 100 -> 200 -> 300 against
	// 100 -> 300. Interleaved deliberately, so neither lane sees the other mid-tick.
	FastProducer.BeginProducerTick();
	FastEntity.SetComponentData(FFastComponent(20.0f));
	FastProducer.EndProducerTick(200);

	SlowProducer.BeginProducerTick();
	SlowEntity.SetComponentData(FSlowComponent(300.0f));
	SlowProducer.EndProducerTick(300);

	FastProducer.BeginProducerTick();
	FastEntity.SetComponentData(FFastComponent(30.0f));
	FastProducer.EndProducerTick(300);

	// One frame, one time, both lanes: 150 sits halfway between the fast lane's 100 and 200 keyframes
	// (10 -> 20 gives 15) and a quarter of the way along the slow lane's 100 -> 300 span
	// (100 -> 300 gives 150).
	Consumer.BeginConsumerFrame(150);
	CHECK_EQUAL(GetConsumerProxy(FastStream).GetComponentData<FFastComponent>(FastEntity.GetEntityIndex()).ComponentData, 15.0f);
	CHECK_EQUAL(GetConsumerProxy(SlowStream).GetComponentData<FSlowComponent>(SlowEntity.GetEntityIndex()).ComponentData, 150.0f);
	Consumer.EndConsumerFrame();

	// Landing exactly on a shared tick time gives both lanes their published values, not a blend.
	Consumer.BeginConsumerFrame(300);
	CHECK_EQUAL(GetConsumerProxy(FastStream).GetComponentData<FFastComponent>(FastEntity.GetEntityIndex()).ComponentData, 30.0f);
	CHECK_EQUAL(GetConsumerProxy(SlowStream).GetComponentData<FSlowComponent>(SlowEntity.GetEntityIndex()).ComponentData, 300.0f);
	Consumer.EndConsumerFrame();

	// Each entity is released on its own lane, inside a tick opened for that lane.
	const int32 SlowIndex = SlowEntity.GetEntityIndex();
	FastProducer.BeginProducerTick();
	FastEntity.ReleaseEntityData();
	FastProducer.EndProducerTick(400);

	SlowProducer.BeginProducerTick();
	SlowEntity.ReleaseEntityData();
	SlowProducer.EndProducerTick(400);

	// Dropping one lane leaves the other readable.
	Consumer.RemoveStateStream(FastStreamPtr);
	CHECK_EQUAL(Consumer.GetProducerLanes().Num(), 1);
	CHECK_EQUAL(Consumer.GetStateStream<FStateStreamSecondEntity>(), &SlowStream);

	// The fast lane's 400 batch was still queued when it was dropped: the next frame must not deliver it.
	Consumer.BeginConsumerFrame(400);
	CHECK_EQUAL(GetConsumerProxy(FastStream).GetConsumerTick<EComponentTickType::Published>()->TickTime, 300);
	CHECK(GetConsumerProxy(SlowStream).HasDeletedEntity(SlowIndex));
	Consumer.EndConsumerFrame();

	Consumer.RemoveStateStream(SlowStreamPtr);
	CHECK_EQUAL(Consumer.GetProducerLanes().Num(), 0);
}

TEST_CASE("StateStream::ConsumerTargetFollowsOldestLane", "[StateStream]")
{
	using namespace UE::StateStream;
	using FLeadComponent = TStateStreamBaseComponent<float, 3>;
	using FLagComponent = TStateStreamBaseComponent<float, 102>;

	// Each delivered batch retargets the consumer to the oldest newest tick across its lanes, so a lane that
	// closes less often holds the target back instead of being interpolated past what it published.
	struct FLeadProducerType {};
	struct FLagProducerType {};

	TSharedPtr<FStateStreamManager, ESPMode::ThreadSafe> ManagerPtr = MakeShared<FStateStreamManager>();

	TEntityStateStream<FStateStreamBaseEntity>* LeadStreamPtr = new TEntityStateStream<FStateStreamBaseEntity>();
	TEntityStateStream<FStateStreamSecondEntity>* LagStreamPtr = new TEntityStateStream<FStateStreamSecondEntity>();
	ManagerPtr->RegisterStateStream<FLeadProducerType>(LeadStreamPtr);
	ManagerPtr->RegisterStateStream<FLagProducerType>(LagStreamPtr);

	FStateStreamConsumer Consumer(ManagerPtr, GetConsumerTypeId<FTestConsumerType>());
	Consumer.AddStateStream(LeadStreamPtr);
	Consumer.AddStateStream(LagStreamPtr);

	FStateStreamProducer LeadProducer(ManagerPtr, FLeadProducerType());
	FStateStreamProducer LagProducer(ManagerPtr, FLagProducerType());

	// A lane that has published nothing yet does not hold the target back.
	LeadProducer.BeginProducerTick();
	auto LeadEntity = GetProducerProxy(*LeadStreamPtr).AddEntityData(FStateStreamBaseEntity());
	LeadEntity.SetComponentData(FLeadComponent(10.0f));
	LeadProducer.EndProducerTick(100);
	CHECK_EQUAL(Consumer.GetInterpolationTime(), 100);

	LagProducer.BeginProducerTick();
	auto LagEntity = GetProducerProxy(*LagStreamPtr).AddEntityData(FStateStreamSecondEntity());
	LagEntity.SetComponentData(FLagComponent(100.0f));
	LagProducer.EndProducerTick(100);

	LeadProducer.BeginProducerTick();
	LeadEntity.SetComponentData(FLeadComponent(20.0f));
	LeadProducer.EndProducerTick(200);
	CHECK_EQUAL(Consumer.GetInterpolationTime(), 100);

	// No explicit time: the frame lands on the lagging lane's newest tick, even though the lead lane has a newer one.
	Consumer.BeginConsumerFrame();
	CHECK_EQUAL(GetConsumerProxy(*LeadStreamPtr).GetComponentData<FLeadComponent>(LeadEntity.GetEntityIndex()).ComponentData, 10.0f);
	CHECK_EQUAL(GetConsumerProxy(*LagStreamPtr).GetComponentData<FLagComponent>(LagEntity.GetEntityIndex()).ComponentData, 100.0f);
	Consumer.EndConsumerFrame();

	LagProducer.BeginProducerTick();
	LagEntity.SetComponentData(FLagComponent(300.0f));
	LagProducer.EndProducerTick(300);
	CHECK_EQUAL(Consumer.GetInterpolationTime(), 200);

	// A requested time, as the render loop sets per sub-frame, applies to the next frame only.
	Consumer.RequestInterpolationTime(150);
	CHECK_EQUAL(Consumer.GetInterpolationTime(), 150);
	Consumer.BeginConsumerFrame();
	CHECK_EQUAL(GetConsumerProxy(*LeadStreamPtr).GetComponentData<FLeadComponent>(LeadEntity.GetEntityIndex()).ComponentData, 15.0f);
	Consumer.EndConsumerFrame();
	CHECK_EQUAL(Consumer.GetInterpolationTime(), 200);

	// A delivery between the request and the frame moves the published target but not the request.
	Consumer.RequestInterpolationTime(150);
	LeadProducer.BeginProducerTick();
	LeadProducer.EndProducerTick(250);
	LagProducer.BeginProducerTick();
	LagProducer.EndProducerTick(350);
	CHECK_EQUAL(Consumer.GetInterpolationTime(), 150);
	Consumer.BeginConsumerFrame();
	CHECK_EQUAL(Consumer.GetInterpolationTime(), 150);
	CHECK_EQUAL(GetConsumerProxy(*LeadStreamPtr).GetComponentData<FLeadComponent>(LeadEntity.GetEntityIndex()).ComponentData, 15.0f);
	Consumer.EndConsumerFrame();
	CHECK_EQUAL(Consumer.GetInterpolationTime(), 250);

	// Once the lagging lane is dropped it no longer holds the target back.
	Consumer.RemoveStateStream(LagStreamPtr);
	LeadProducer.BeginProducerTick();
	LeadEntity.SetComponentData(FLeadComponent(40.0f));
	LeadProducer.EndProducerTick(400);
	CHECK_EQUAL(Consumer.GetInterpolationTime(), 400);

	LeadProducer.BeginProducerTick();
	LeadEntity.ReleaseEntityData();
	LeadProducer.EndProducerTick(500);

	LagProducer.BeginProducerTick();
	LagEntity.ReleaseEntityData();
	LagProducer.EndProducerTick(500);

	Consumer.RemoveStateStream(LeadStreamPtr);
}

TEST_CASE("StateStream::PartialInterpolation", "[StateStream]")
{
	using namespace UE::StateStream;
	using FEarlyComponent = TStateStreamBaseComponent<float, 3>;
	using FLateComponent = TStateStreamBaseComponent<float, 6>;
	using FSecondComponent = TStateStreamBaseComponent<float, 105>;

	struct FFirstProducerType {};
	struct FSecondProducerType {};

	TSharedPtr<FStateStreamManager, ESPMode::ThreadSafe> ManagerPtr = MakeShared<FStateStreamManager>();

	TEntityStateStream<FStateStreamBaseEntity>* FirstStreamPtr = new TEntityStateStream<FStateStreamBaseEntity>();
	TEntityStateStream<FStateStreamSecondEntity>* SecondStreamPtr = new TEntityStateStream<FStateStreamSecondEntity>();
	ManagerPtr->RegisterStateStream<FFirstProducerType>(FirstStreamPtr);
	ManagerPtr->RegisterStateStream<FSecondProducerType>(SecondStreamPtr);

	FStateStreamConsumer Consumer(ManagerPtr, GetConsumerTypeId<FTestConsumerType>());
	Consumer.AddStateStream(FirstStreamPtr);
	Consumer.AddStateStream(SecondStreamPtr);

	FStateStreamProducer FirstProducer(ManagerPtr, FFirstProducerType());
	FStateStreamProducer SecondProducer(ManagerPtr, FSecondProducerType());

	FirstProducer.BeginProducerTick();
	auto FirstEntity = GetProducerProxy(*FirstStreamPtr).AddEntityData(FStateStreamBaseEntity());
	FirstEntity.SetComponentData(FEarlyComponent(10.0f));
	FirstEntity.SetComponentData(FLateComponent(100.0f));
	FirstProducer.EndProducerTick(100);

	SecondProducer.BeginProducerTick();
	auto SecondEntity = GetProducerProxy(*SecondStreamPtr).AddEntityData(FStateStreamSecondEntity());
	SecondEntity.SetComponentData(FSecondComponent(1000.0f));
	SecondProducer.EndProducerTick(100);

	const int32 FirstIndex = FirstEntity.GetEntityIndex();
	const int32 SecondIndex = SecondEntity.GetEntityIndex();

	// The early passes consume the window, so the full pass must not advance it again and lose the creations.
	Consumer.InterpolateStreamComponent<FStateStreamBaseEntity, FEarlyComponent>();
	CHECK_EQUAL(GetConsumerProxy(*FirstStreamPtr).GetComponentData<FEarlyComponent>(FirstIndex).ComponentData, 10.0f);
	CHECK(Consumer.HasCreatedEntity<FStateStreamBaseEntity>(FirstIndex));

	Consumer.InterpolateStreamEntity<FStateStreamSecondEntity>();
	CHECK_EQUAL(GetConsumerProxy(*SecondStreamPtr).GetComponentData<FSecondComponent>(SecondIndex).ComponentData, 1000.0f);

	Consumer.BeginConsumerFrame();
	CHECK_EQUAL(GetConsumerProxy(*FirstStreamPtr).GetComponentData<FLateComponent>(FirstIndex).ComponentData, 100.0f);
	CHECK(Consumer.HasCreatedEntity<FStateStreamBaseEntity>(FirstIndex));
	CHECK(Consumer.HasCreatedEntity<FStateStreamSecondEntity>(SecondIndex));
	Consumer.EndConsumerFrame();

	FirstProducer.BeginProducerTick();
	FirstEntity.SetComponentData(FEarlyComponent(20.0f));
	FirstEntity.SetComponentData(FLateComponent(200.0f));
	FirstProducer.EndProducerTick(200);

	SecondProducer.BeginProducerTick();
	SecondEntity.SetComponentData(FSecondComponent(2000.0f));
	SecondProducer.EndProducerTick(200);

	// A batch delivered mid-frame moves the published target, but the open frame keeps the time it started with.
	Consumer.RequestInterpolationTime(150);
	Consumer.InterpolateStreamEntity<FStateStreamSecondEntity>();
	CHECK_EQUAL(GetConsumerProxy(*SecondStreamPtr).GetComponentData<FSecondComponent>(SecondIndex).ComponentData, 1500.0f);

	FirstProducer.BeginProducerTick();
	FirstEntity.SetComponentData(FEarlyComponent(30.0f));
	FirstEntity.SetComponentData(FLateComponent(300.0f));
	FirstProducer.EndProducerTick(300);
	CHECK_EQUAL(Consumer.GetInterpolationTime(), 150);

	Consumer.BeginConsumerFrame();
	CHECK_EQUAL(GetConsumerProxy(*FirstStreamPtr).GetComponentData<FEarlyComponent>(FirstIndex).ComponentData, 15.0f);
	CHECK_EQUAL(GetConsumerProxy(*FirstStreamPtr).GetComponentData<FLateComponent>(FirstIndex).ComponentData, 150.0f);
	CHECK_FALSE(Consumer.HasCreatedEntity<FStateStreamBaseEntity>(FirstIndex));
	Consumer.EndConsumerFrame();
	CHECK_EQUAL(Consumer.GetInterpolationTime(), 200);

	// The next frame takes the held batch and the new target.
	Consumer.BeginConsumerFrame();
	CHECK_EQUAL(GetConsumerProxy(*FirstStreamPtr).GetComponentData<FEarlyComponent>(FirstIndex).ComponentData, 20.0f);
	CHECK_EQUAL(GetConsumerProxy(*SecondStreamPtr).GetComponentData<FSecondComponent>(SecondIndex).ComponentData, 2000.0f);
	Consumer.EndConsumerFrame();

	FirstProducer.BeginProducerTick();
	FirstEntity.ReleaseEntityData();
	FirstProducer.EndProducerTick(400);

	SecondProducer.BeginProducerTick();
	SecondEntity.ReleaseEntityData();
	SecondProducer.EndProducerTick(400);

	Consumer.RemoveStateStream(FirstStreamPtr);
	Consumer.RemoveStateStream(SecondStreamPtr);
}

TEST_CASE("StateStream::DeclaredStreamCreatedOnSubscribe", "[StateStream]")
{
	using namespace UE::StateStream;
	using FCompA = TStateStreamBaseComponent<float, 3>;

	auto TestLane = []() -> uint32 { return GetProducerTypeId<FTestProducerType>(); };
	const uint32 BaseId = TEntityStateStream<FStateStreamBaseEntity>::Id;
	const uint32 SecondId = TEntityStateStream<FStateStreamSecondEntity>::Id;

	int32 BaseCreates = 0;
	int32 SecondCreates = 0;
	Private::FStateStreamCreator BaseCreator(BaseId, TestLane,
		[&BaseCreates]() -> IStateStream* { ++BaseCreates; return new TEntityStateStream<FStateStreamBaseEntity>(); });
	Private::FStateStreamCreator SecondCreator(SecondId, TestLane,
		[&SecondCreates]() -> IStateStream* { ++SecondCreates; return new TEntityStateStream<FStateStreamSecondEntity>(); });

	TSharedPtr<FStateStreamManager, ESPMode::ThreadSafe> ManagerPtr = MakeShared<FStateStreamManager>();
	const uint32 LaneId = TestLane();
	FStateStreamProducer Producer(ManagerPtr, FTestProducerType());

	// Declared streams are listed for the lane, but a lane nobody reads produces nothing.
	const TArray<uint32> LaneStreamIds = ManagerPtr->GetLaneStreamIds(LaneId);
	CHECK(LaneStreamIds.Contains(BaseId));
	CHECK(LaneStreamIds.Contains(SecondId));

	Producer.BeginProducerTick();
	CHECK(Producer.GetStateStream<FStateStreamBaseEntity>() == nullptr);
	Producer.EndProducerTick(100);

	FStateStreamConsumer Consumer(ManagerPtr, GetConsumerTypeId<FTestConsumerType>());
	Consumer.AddStateStream<FStateStreamBaseEntity>();
	CHECK_EQUAL(BaseCreates, 1);
	CHECK(Consumer.IsConsumingStream(BaseId));
	CHECK_FALSE(Consumer.IsConsumingStream(SecondId));

	// A claim is made on the consumer's thread, so the producer only adopts the stream when its next tick opens.
	CHECK(Producer.GetStateStream<FStateStreamBaseEntity>() == nullptr);

	// A frame before the stream's first close has nothing to interpolate, and skips it.
	Consumer.BeginConsumerFrame(100);
	Consumer.EndConsumerFrame();

	Producer.BeginProducerTick();
	TEntityStateStream<FStateStreamBaseEntity>* BaseStream = Producer.GetStateStream<FStateStreamBaseEntity>();
	REQUIRE(BaseStream != nullptr);
	auto Entity = GetProducerProxy(*BaseStream).AddEntityData(FStateStreamBaseEntity());
	Entity.SetComponentData(FCompA(10.0f));
	Producer.EndProducerTick(200);

	Consumer.BeginConsumerFrame(200);
	CHECK(Consumer.GetStateStream<FStateStreamBaseEntity>() == BaseStream);
	CHECK(Consumer.HasCreatedEntity<FStateStreamBaseEntity>(Entity.GetEntityIndex()));
	CHECK_EQUAL(GetConsumerProxy(*BaseStream).GetComponentData<FCompA>(Entity.GetEntityIndex()).ComponentData, 10.0f);
	Consumer.EndConsumerFrame();

	Producer.BeginProducerTick();
	Entity.ReleaseEntityData();
	Producer.EndProducerTick(300);

	Consumer.RemoveStateStream<FStateStreamBaseEntity>();
	CHECK(Producer.GetStateStream<FStateStreamSecondEntity>() == nullptr);
	CHECK_EQUAL(SecondCreates, 0);
}

TEST_CASE("StateStream::ReservedStreamOpensInTick", "[StateStream]")
{
	using namespace UE::StateStream;
	using FCompA = TStateStreamBaseComponent<float, 3>;

	auto TestLane = []() -> uint32 { return GetProducerTypeId<FTestProducerType>(); };
	const uint32 BaseId = TEntityStateStream<FStateStreamBaseEntity>::Id;
	const uint32 SecondId = TEntityStateStream<FStateStreamSecondEntity>::Id;

	Private::FStateStreamCreator BaseCreator(BaseId, TestLane,
		[]() -> IStateStream* { return new TEntityStateStream<FStateStreamBaseEntity>(); });
	Private::FStateStreamCreator SecondCreator(SecondId, TestLane,
		[]() -> IStateStream* { return new TEntityStateStream<FStateStreamSecondEntity>(); });

	TSharedPtr<FStateStreamManager, ESPMode::ThreadSafe> ManagerPtr = MakeShared<FStateStreamManager>();
	FStateStreamProducer Producer(ManagerPtr, FTestProducerType());
	FStateStreamConsumer Consumer(ManagerPtr, GetConsumerTypeId<FTestConsumerType>());

	// A scene created mid-frame reserves on the producer's timeline: components registering after it in the same
	// tick must find the stream, so the reservation opens it in the tick already running.
	Producer.BeginProducerTick();
	Consumer.ReserveStateStream<FStateStreamBaseEntity>();
	TEntityStateStream<FStateStreamBaseEntity>* BaseStream = Producer.GetStateStream<FStateStreamBaseEntity>();
	REQUIRE(BaseStream != nullptr);
	auto Entity = GetProducerProxy(*BaseStream).AddEntityData(FStateStreamBaseEntity());
	Entity.SetComponentData(FCompA(10.0f));
	Producer.EndProducerTick(100);

	Producer.BeginProducerTick();
	Entity.SetComponentData(FCompA(20.0f));
	Producer.EndProducerTick(200);

	// Only the reserved subset is read: the other declared stream stays uncreated.
	Consumer.AddStateStream<FStateStreamBaseEntity>();
	CHECK(Consumer.IsConsumingStream(BaseId));
	CHECK(Producer.GetStateStream<FStateStreamSecondEntity>() == nullptr);

	Consumer.BeginConsumerFrame(200);
	CHECK(Consumer.HasCreatedEntity<FStateStreamBaseEntity>(Entity.GetEntityIndex()));
	CHECK_EQUAL(GetConsumerProxy(*BaseStream).GetComponentData<FCompA>(Entity.GetEntityIndex()).ComponentData, 20.0f);
	Consumer.EndConsumerFrame();

	Producer.BeginProducerTick();
	Entity.ReleaseEntityData();
	Producer.EndProducerTick(300);

	Consumer.RemoveStateStream<FStateStreamBaseEntity>();
}

TEST_CASE("StateStream::ConsumerTypesReadDifferentStreams", "[StateStream]")
{
	using namespace UE::StateStream;
	using FCompA = TStateStreamBaseComponent<float, 3>;
	using FCompSecond = TStateStreamBaseComponent<float, 102>;

	TSharedPtr<FStateStreamManager, ESPMode::ThreadSafe> ManagerPtr = MakeShared<FStateStreamManager>();
	const uint32 SecondTypeId = GetConsumerTypeId<FTestSecondConsumerType>();

	TEntityStateStream<FStateStreamBaseEntity>* BaseStreamPtr = new TEntityStateStream<FStateStreamBaseEntity>();
	TEntityStateStream<FStateStreamSecondEntity>* SecondStreamPtr = new TEntityStateStream<FStateStreamSecondEntity>();
	ManagerPtr->RegisterStateStream<FTestProducerType>(BaseStreamPtr);
	ManagerPtr->RegisterStateStream<FTestProducerType>(SecondStreamPtr);
	FStateStreamProducer Producer(ManagerPtr, FTestProducerType());

	FStateStreamConsumer Consumer(ManagerPtr, GetConsumerTypeId<FTestConsumerType>());
	Consumer.AddStateStream(BaseStreamPtr);
	FStateStreamConsumer SecondConsumer(ManagerPtr, SecondTypeId);
	SecondConsumer.AddStateStream(SecondStreamPtr->GetStreamId());
	CHECK(Consumer.IsConsumingStream(BaseStreamPtr->GetStreamId()));
	CHECK(SecondConsumer.IsConsumingStream(SecondStreamPtr->GetStreamId()));

	Producer.BeginProducerTick();
	auto BaseEntity = GetProducerProxy(*BaseStreamPtr).AddEntityData(FStateStreamBaseEntity());
	BaseEntity.SetComponentData(FCompA(10.0f));
	auto SecondEntity = GetProducerProxy(*SecondStreamPtr).AddEntityData(FStateStreamSecondEntity());
	SecondEntity.SetComponentData(FCompSecond(100.0f));
	Producer.EndProducerTick(100);

	Consumer.BeginConsumerFrame(100);
	CHECK_EQUAL(GetConsumerProxy(*BaseStreamPtr).GetComponentData<FCompA>(BaseEntity.GetEntityIndex()).ComponentData, 10.0f);
	Consumer.EndConsumerFrame();

	SecondConsumer.BeginConsumerFrame(100);
	CHECK_EQUAL(GetConsumerProxy(*SecondStreamPtr, SecondTypeId).GetComponentData<FCompSecond>(SecondEntity.GetEntityIndex()).ComponentData, 100.0f);
	SecondConsumer.EndConsumerFrame();

	// Every tick closes on every stream of the lane, so a consumer whose stream had no writes still advances.
	Producer.BeginProducerTick();
	BaseEntity.SetComponentData(FCompA(20.0f));
	Producer.EndProducerTick(200);
	CHECK_EQUAL(Consumer.GetInterpolationTime(), 200);
	CHECK_EQUAL(SecondConsumer.GetInterpolationTime(), 200);

	Producer.BeginProducerTick();
	BaseEntity.ReleaseEntityData();
	SecondEntity.ReleaseEntityData();
	Producer.EndProducerTick(300);

	Consumer.RemoveStateStream(BaseStreamPtr);
	SecondConsumer.RemoveStateStream(SecondStreamPtr);
}

TEST_CASE("StateStream::SameTypeConsumersSplitLane", "[StateStream]")
{
	using namespace UE::StateStream;
	using FCompA = TStateStreamBaseComponent<float, 3>;
	using FCompSecond = TStateStreamBaseComponent<float, 102>;

	TSharedPtr<FStateStreamManager, ESPMode::ThreadSafe> ManagerPtr = MakeShared<FStateStreamManager>();

	TEntityStateStream<FStateStreamBaseEntity>* BaseStreamPtr = new TEntityStateStream<FStateStreamBaseEntity>();
	TEntityStateStream<FStateStreamSecondEntity>* SecondStreamPtr = new TEntityStateStream<FStateStreamSecondEntity>();
	ManagerPtr->RegisterStateStream<FTestProducerType>(BaseStreamPtr);
	ManagerPtr->RegisterStateStream<FTestProducerType>(SecondStreamPtr);
	FStateStreamProducer Producer(ManagerPtr, FTestProducerType());

	// Ownership is per stream, so two consumers of one type can share a lane as long as they read different streams.
	FStateStreamConsumer BaseConsumer(ManagerPtr, GetConsumerTypeId<FTestConsumerType>());
	BaseConsumer.AddStateStream<FStateStreamBaseEntity>();
	FStateStreamConsumer SecondConsumer(ManagerPtr, GetConsumerTypeId<FTestConsumerType>());
	SecondConsumer.AddStateStream<FStateStreamSecondEntity>();

	Producer.BeginProducerTick();
	auto BaseEntity = GetProducerProxy(*BaseStreamPtr).AddEntityData(FStateStreamBaseEntity());
	BaseEntity.SetComponentData(FCompA(10.0f));
	auto SecondEntity = GetProducerProxy(*SecondStreamPtr).AddEntityData(FStateStreamSecondEntity());
	SecondEntity.SetComponentData(FCompSecond(100.0f));
	Producer.EndProducerTick(100);

	BaseConsumer.BeginConsumerFrame(100);
	CHECK(BaseConsumer.GetStateStream<FStateStreamBaseEntity>() == BaseStreamPtr);
	CHECK_EQUAL(GetConsumerProxy(*BaseStreamPtr).GetComponentData<FCompA>(BaseEntity.GetEntityIndex()).ComponentData, 10.0f);
	BaseConsumer.EndConsumerFrame();

	SecondConsumer.BeginConsumerFrame(100);
	CHECK(SecondConsumer.GetStateStream<FStateStreamSecondEntity>() == SecondStreamPtr);
	CHECK_EQUAL(GetConsumerProxy(*SecondStreamPtr).GetComponentData<FCompSecond>(SecondEntity.GetEntityIndex()).ComponentData, 100.0f);
	SecondConsumer.EndConsumerFrame();

	// Releasing one consumer's streams leaves the other reading its own.
	BaseConsumer.RemoveStateStream(BaseStreamPtr);
	CHECK_FALSE(BaseConsumer.IsConsumingStream(TEntityStateStream<FStateStreamBaseEntity>::Id));

	Producer.BeginProducerTick();
	SecondEntity.SetComponentData(FCompSecond(200.0f));
	Producer.EndProducerTick(200);

	SecondConsumer.BeginConsumerFrame(200);
	CHECK_EQUAL(GetConsumerProxy(*SecondStreamPtr).GetComponentData<FCompSecond>(SecondEntity.GetEntityIndex()).ComponentData, 200.0f);
	SecondConsumer.EndConsumerFrame();

	Producer.BeginProducerTick();
	BaseEntity.ReleaseEntityData();
	SecondEntity.ReleaseEntityData();
	Producer.EndProducerTick(300);

	SecondConsumer.RemoveStateStream(SecondStreamPtr);
}

TEST_CASE("StateStream::AddStateStreamsAcrossLanes", "[StateStream]")
{
	using namespace UE::StateStream;
	using FCompA = TStateStreamBaseComponent<float, 3>;
	using FCompSecond = TStateStreamBaseComponent<float, 102>;

	struct FFirstProducerType {};
	struct FSecondProducerType {};

	TSharedPtr<FStateStreamManager, ESPMode::ThreadSafe> ManagerPtr = MakeShared<FStateStreamManager>();
	const uint32 BaseId = TEntityStateStream<FStateStreamBaseEntity>::Id;
	const uint32 SecondId = TEntityStateStream<FStateStreamSecondEntity>::Id;

	TEntityStateStream<FStateStreamBaseEntity>* FirstStreamPtr = new TEntityStateStream<FStateStreamBaseEntity>();
	TEntityStateStream<FStateStreamSecondEntity>* SecondStreamPtr = new TEntityStateStream<FStateStreamSecondEntity>();
	ManagerPtr->RegisterStateStream<FFirstProducerType>(FirstStreamPtr);
	ManagerPtr->RegisterStateStream<FSecondProducerType>(SecondStreamPtr);
	FStateStreamProducer FirstProducer(ManagerPtr, FFirstProducerType());
	FStateStreamProducer SecondProducer(ManagerPtr, FSecondProducerType());

	// One call names streams only; each joins the lane it was declared or registered on.
	FStateStreamConsumer Consumer(ManagerPtr, GetConsumerTypeId<FTestConsumerType>());
	Consumer.AddStateStreams({BaseId, SecondId});
	CHECK_EQUAL(Consumer.GetProducerLanes().Num(), 2);
	CHECK(Consumer.IsConsumingStream(BaseId));
	CHECK(Consumer.IsConsumingStream(SecondId));

	FirstProducer.BeginProducerTick();
	auto FirstEntity = GetProducerProxy(*FirstStreamPtr).AddEntityData(FStateStreamBaseEntity());
	FirstEntity.SetComponentData(FCompA(10.0f));
	FirstProducer.EndProducerTick(100);

	SecondProducer.BeginProducerTick();
	auto SecondEntity = GetProducerProxy(*SecondStreamPtr).AddEntityData(FStateStreamSecondEntity());
	SecondEntity.SetComponentData(FCompSecond(100.0f));
	SecondProducer.EndProducerTick(100);

	Consumer.BeginConsumerFrame(100);
	CHECK_EQUAL(GetConsumerProxy(*FirstStreamPtr).GetComponentData<FCompA>(FirstEntity.GetEntityIndex()).ComponentData, 10.0f);
	CHECK_EQUAL(GetConsumerProxy(*SecondStreamPtr).GetComponentData<FCompSecond>(SecondEntity.GetEntityIndex()).ComponentData, 100.0f);
	Consumer.EndConsumerFrame();

	// Releasing the stream of one lane drops that lane only.
	Consumer.RemoveStateStream(BaseId);
	CHECK_FALSE(Consumer.IsConsumingStream(BaseId));
	CHECK(Consumer.IsConsumingStream(SecondId));
	CHECK_EQUAL(Consumer.GetProducerLanes().Num(), 1);

	FirstProducer.BeginProducerTick();
	FirstEntity.ReleaseEntityData();
	FirstProducer.EndProducerTick(200);

	SecondProducer.BeginProducerTick();
	SecondEntity.ReleaseEntityData();
	SecondProducer.EndProducerTick(200);

	Consumer.RemoveStateStream(SecondId);
}

TEST_CASE("StateStream::RemoveStateStreamKeepsLane", "[StateStream]")
{
	using namespace UE::StateStream;
	using FCompA = TStateStreamBaseComponent<float, 3>;
	using FCompSecond = TStateStreamBaseComponent<float, 102>;

	TSharedPtr<FStateStreamManager, ESPMode::ThreadSafe> ManagerPtr = MakeShared<FStateStreamManager>();

	TEntityStateStream<FStateStreamBaseEntity>* BaseStreamPtr = new TEntityStateStream<FStateStreamBaseEntity>();
	TEntityStateStream<FStateStreamSecondEntity>* SecondStreamPtr = new TEntityStateStream<FStateStreamSecondEntity>();
	ManagerPtr->RegisterStateStream<FTestProducerType>(BaseStreamPtr);
	ManagerPtr->RegisterStateStream<FTestProducerType>(SecondStreamPtr);
	FStateStreamProducer Producer(ManagerPtr, FTestProducerType());

	FStateStreamConsumer Consumer(ManagerPtr, GetConsumerTypeId<FTestConsumerType>());
	Consumer.AddStateStream(BaseStreamPtr);
	Consumer.AddStateStream(SecondStreamPtr);

	Producer.BeginProducerTick();
	auto BaseEntity = GetProducerProxy(*BaseStreamPtr).AddEntityData(FStateStreamBaseEntity());
	BaseEntity.SetComponentData(FCompA(10.0f));
	auto SecondEntity = GetProducerProxy(*SecondStreamPtr).AddEntityData(FStateStreamSecondEntity());
	SecondEntity.SetComponentData(FCompSecond(100.0f));
	Producer.EndProducerTick(100);

	// Released with its tick still queued: the lane stays read for the other stream, whose tick still applies.
	Consumer.RemoveStateStream(BaseStreamPtr);
	CHECK_FALSE(Consumer.IsConsumingStream(BaseStreamPtr->GetStreamId()));
	CHECK(Consumer.IsConsumingStream(SecondStreamPtr->GetStreamId()));
	CHECK_EQUAL(Consumer.GetProducerLanes().Num(), 1);

	Consumer.BeginConsumerFrame();
	CHECK_EQUAL(Consumer.GetInterpolationTime(), 100);
	CHECK_EQUAL(GetConsumerProxy(*SecondStreamPtr).GetComponentData<FCompSecond>(SecondEntity.GetEntityIndex()).ComponentData, 100.0f);
	Consumer.EndConsumerFrame();

	// Another consumer of the same type takes the released stream over from its newest tick.
	FStateStreamConsumer BaseConsumer(ManagerPtr, GetConsumerTypeId<FTestConsumerType>());
	BaseConsumer.AddStateStream<FStateStreamBaseEntity>();
	BaseConsumer.BeginConsumerFrame(100);
	CHECK(BaseConsumer.HasCreatedEntity<FStateStreamBaseEntity>(BaseEntity.GetEntityIndex()));
	CHECK_EQUAL(GetConsumerProxy(*BaseStreamPtr).GetComponentData<FCompA>(BaseEntity.GetEntityIndex()).ComponentData, 10.0f);
	BaseConsumer.EndConsumerFrame();

	Producer.BeginProducerTick();
	BaseEntity.SetComponentData(FCompA(20.0f));
	SecondEntity.SetComponentData(FCompSecond(200.0f));
	Producer.EndProducerTick(200);

	Consumer.BeginConsumerFrame();
	CHECK_EQUAL(Consumer.GetInterpolationTime(), 200);
	CHECK_EQUAL(GetConsumerProxy(*SecondStreamPtr).GetComponentData<FCompSecond>(SecondEntity.GetEntityIndex()).ComponentData, 200.0f);
	Consumer.EndConsumerFrame();

	BaseConsumer.BeginConsumerFrame(200);
	CHECK_EQUAL(GetConsumerProxy(*BaseStreamPtr).GetComponentData<FCompA>(BaseEntity.GetEntityIndex()).ComponentData, 20.0f);
	BaseConsumer.EndConsumerFrame();

	Producer.BeginProducerTick();
	BaseEntity.ReleaseEntityData();
	SecondEntity.ReleaseEntityData();
	Producer.EndProducerTick(300);

	Consumer.RemoveStateStream(SecondStreamPtr);
	CHECK_EQUAL(Consumer.GetProducerLanes().Num(), 0);
	BaseConsumer.RemoveStateStream<FStateStreamBaseEntity>();
}
