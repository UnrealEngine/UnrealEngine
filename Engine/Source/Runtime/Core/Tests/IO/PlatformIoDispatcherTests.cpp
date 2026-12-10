// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if WITH_LOW_LEVEL_TESTS

#include "Algo/RandomShuffle.h"
#include "IO/IoDispatcherConfig.h"
#include "IO/IoStatus.h"
#include "IO/PlatformIoDispatcherBase.h"
#include "TestHarness.h"
#include "TestMacros/Assertions.h"
#include <catch2/generators/catch_generators.hpp>

namespace UE
{

namespace PlatformIoDispatcherTest
{

constexpr uint32 LinkCapacity = FIoFileBlockLink::MaxFileCount;

FIoFileBlockRequestList RandomList(TArray<FIoFileBlockRequest>& Requests)
{
	TArray<int32> Indices;
	for (int32 Idx = 0; Idx < Requests.Num(); ++Idx)
	{
		Indices.Add(Idx);
	}
	Algo::RandomShuffle(Indices);

	FIoFileBlockRequestList Random;
	for (int32 Idx : Indices)
	{
		Random.AddTail(&Requests[Idx]);
	}

	return Random;
}

FIoFileBlockRequestList ToList(TArray<FIoFileBlockRequest>& Requests)
{
	FIoFileBlockRequestList List;
	for (FIoFileBlockRequest& Request : Requests)
	{
		List.AddTail(&Request);
	}
	return List;
}

TArray<FIoFileBlockRequest*> DequeueAll(FIoQueue& Queue)
{
	TArray<FIoFileBlockRequest*> Dequeued;
	while (FIoFileBlockRequest* Request = Queue.Dequeue())
	{
		Dequeued.Add(Request);
	}
	return Dequeued;
}

// Restores a console variable backed int32 when leaving scope
class FScopedIntOverride
{
public:
	FScopedIntOverride(int32& InVariable, int32 NewValue)
		: Variable(InVariable)
		, OldValue(InVariable)
	{
		Variable = NewValue;
	}

	~FScopedIntOverride()
	{
		Variable = OldValue;
	}

private:
	int32& Variable;
	int32 OldValue;
};

// Owns a request manager and destroys every request created through it, the request allocators
// require all requests to be destroyed before the manager goes out of scope.
class FRequestMgrFixture
{
public:
	~FRequestMgrFixture()
	{
		for (FIoPlatformReadRequest* ReadRequest : ReadRequests)
		{
			Mgr.Destroy(*ReadRequest);
		}
		for (FIoFileBlockRequest* FileBlockRequest : FileBlockRequests)
		{
			Mgr.Destroy(*FileBlockRequest);
		}
		for (FIoEncodedBlockRequest* EncodedBlockRequest : EncodedBlockRequests)
		{
			Mgr.Destroy(*EncodedBlockRequest);
		}
	}

	FIoPlatformReadRequest& CreateScatterGather(uint32 FileId = 1, void* UserData = nullptr, uint64 DstSize = 0)
	{
		FIoPlatformReadRequest& ReadRequest = Mgr.CreateScatterGatherRequest(FIoFileReadRequestCompleted(), Dst, DstSize, UserData, FileId, nullptr);
		ReadRequests.Add(&ReadRequest);
		return ReadRequest;
	}

	FIoPlatformReadRequest& CreateDirectRead(uint32 FileId = 1, void* UserData = nullptr, uint64 DstSize = 0)
	{
		FIoPlatformReadRequest& ReadRequest = Mgr.CreateDirectReadRequest(FIoFileReadRequestCompleted(), Dst, DstSize, UserData, FileId, nullptr);
		ReadRequests.Add(&ReadRequest);
		return ReadRequest;
	}

	FIoFileBlockRequest& GetOrCreateFileBlock(FIoPlatformReadRequest& ReadRequest, FIoBlockKey BlockKey, bool& bOutCreated)
	{
		FIoFileBlockRequest& FileBlockRequest = Mgr.GetOrCreateFileBlockRequest(ReadRequest, BlockKey, bOutCreated);
		FileBlockRequests.AddUnique(&FileBlockRequest);
		return FileBlockRequest;
	}

	FIoFileBlockRequest& CreateFileBlock()
	{
		FIoFileBlockRequest& FileBlockRequest = Mgr.CreateFileBlockRequest();
		FileBlockRequests.Add(&FileBlockRequest);
		return FileBlockRequest;
	}

	FIoEncodedBlockRequest& GetOrCreateEncodedBlock(FIoBlockKey BlockKey, bool& bOutCreated)
	{
		FIoEncodedBlockRequest& EncodedBlockRequest = Mgr.GetOrCreateEncodedBlockRequest(BlockKey, bOutCreated);
		EncodedBlockRequests.AddUnique(&EncodedBlockRequest);
		return EncodedBlockRequest;
	}

	FIoEncodedBlockRequest& CreateEncodedBlock()
	{
		FIoEncodedBlockRequest& EncodedBlockRequest = Mgr.CreateEncodedBlockRequest();
		EncodedBlockRequests.Add(&EncodedBlockRequest);
		return EncodedBlockRequest;
	}

	// Registers a file block, and the encoded block it is made of, to be read by the read request.
	// Calling it again with a different read request makes the blocks shared between the read requests.
	FIoFileBlockRequest& AddBlock(FIoPlatformReadRequest& ReadRequest, uint32 BlockId, uint32 SizeInBlock)
	{
		const FIoBlockKey BlockKey(ReadRequest.FileId, BlockId);
		bool bCreated = false;
		FIoFileBlockRequest& FileBlockRequest = GetOrCreateFileBlock(ReadRequest, BlockKey, bCreated);
		FileBlockRequest.QueueStatus = FIoFileBlockRequest::EQueueStatus::Enqueued;

		FIoEncodedBlockRequest& EncodedBlockRequest = GetOrCreateEncodedBlock(BlockKey, bCreated);
		EncodedBlockRequest.ScatterTargets.Add(FIoEncodedBlockRequest::FScatterTarget{ .Request = &ReadRequest, .SizeInBlock = SizeInBlock });
		FileBlockRequest.EncodedBlockRequests.AddUnique(&EncodedBlockRequest);
		return FileBlockRequest;
	}

	void Forget(FIoPlatformReadRequest& ReadRequest) { ReadRequests.Remove(&ReadRequest); }
	void Forget(FIoFileBlockRequest& FileBlockRequest) { FileBlockRequests.Remove(&FileBlockRequest); }
	void Forget(FIoEncodedBlockRequest& EncodedBlockRequest) { EncodedBlockRequests.Remove(&EncodedBlockRequest); }

	FPlatformIoDispatcherRequestMgr			Mgr;
	FIoBuffer								Dst;

private:
	TArray<FIoPlatformReadRequest*>			ReadRequests;
	TArray<FIoFileBlockRequest*>			FileBlockRequests;
	TArray<FIoEncodedBlockRequest*>			EncodedBlockRequests;
};

}

TEST_CASE("Core::IO::Platform::FileReadQueue", "[Core][IO]")
{
	using namespace PlatformIoDispatcherTest;

	SECTION("DequeueBySeqNo")
	{
		// Arrange
		const int32					ExpectedReadCount = 20;
		FPlatformIoDispatcherStats	Stats;
		FIoQueue					Queue(Stats);
		TArray<FIoFileBlockRequest> Enqueued;

		Enqueued.SetNum(ExpectedReadCount);
		FIoFileBlockRequestList ToEnqueue = RandomList(Enqueued);

		// Act
		Queue.Enqueue(MoveTemp(ToEnqueue));

		TArray<FIoFileBlockRequest*> Dequeued;
		while (FIoFileBlockRequest* Request = Queue.Dequeue())
		{
			Dequeued.Add(Request);
		}

		// Assert
		CHECK(Dequeued.Num() == ExpectedReadCount);
		for (int32 Idx = 0; Idx < Dequeued.Num(); ++Idx) 
		{
			CHECK(Dequeued[Idx]->SeqNo == Enqueued[Idx].SeqNo);
		}
	}

	SECTION("CancelledComesFirst")
	{
		// Arrange
		const int32						ExpectedReadCount = 5;
		FPlatformIoDispatcherStats		Stats;
		FIoQueue						Queue(Stats);
		TArray<FIoFileBlockRequest> 	Enqueued;
		FIoFileHandle					FileHandle(1);

		Enqueued.SetNum(ExpectedReadCount);
		FIoFileBlockRequestList ToEnqueue;
		for (FIoFileBlockRequest& Request : Enqueued)
		{
			ToEnqueue.AddTail(&Request);
		}

		// Act
		Queue.Enqueue(MoveTemp(ToEnqueue));
		Enqueued[3].ErrorCode = EIoErrorCode::Cancelled;
		Enqueued[4].ErrorCode = EIoErrorCode::Cancelled;
		Queue.ReprioritizeCancelled();

		TArray<FIoFileBlockRequest*> Dequeued;
		while (FIoFileBlockRequest* Request = Queue.Dequeue())
		{
			Dequeued.Add(Request);
		}

		// Assert
		CHECK(Dequeued.Num() == ExpectedReadCount);
		CHECK(Dequeued[0]->SeqNo == Enqueued[3].SeqNo);
		CHECK(Dequeued[1]->SeqNo == Enqueued[4].SeqNo);
		CHECK(Dequeued[2]->SeqNo == Enqueued[0].SeqNo);
		CHECK(Dequeued[3]->SeqNo == Enqueued[1].SeqNo);
		CHECK(Dequeued[4]->SeqNo == Enqueued[2].SeqNo);
	}

	SECTION("HigherPriorityComesFirst")
	{
		// Arrange
		const int32						ExpectedReadCount = 5;
		FPlatformIoDispatcherStats		Stats;
		FIoQueue						Queue(Stats);
		TArray<FIoFileBlockRequest> 	Enqueued;
		FIoFileHandle					FileHandle(1);

		Enqueued.SetNum(ExpectedReadCount);
		FIoFileBlockRequestList ToEnqueue;
		for (FIoFileBlockRequest& Request : Enqueued)
		{
			ToEnqueue.AddTail(&Request);
		}

		// Act
		Queue.Enqueue(MoveTemp(ToEnqueue));
		Enqueued[0].Priority = IoDispatcherPriority_Min;
		Enqueued[1].Priority = IoDispatcherPriority_Low;
		Enqueued[2].Priority = IoDispatcherPriority_Medium;
		Enqueued[3].Priority = IoDispatcherPriority_High;
		Enqueued[4].Priority = IoDispatcherPriority_Max;
		Queue.Reprioritize();

		TArray<FIoFileBlockRequest*> Dequeued;
		while (FIoFileBlockRequest* Request = Queue.Dequeue())
		{
			Dequeued.Add(Request);
		}

		// Assert
		CHECK(Dequeued.Num() == ExpectedReadCount);
		CHECK(Dequeued[0]->SeqNo == Enqueued[4].SeqNo);
		CHECK(Dequeued[1]->SeqNo == Enqueued[3].SeqNo);
		CHECK(Dequeued[2]->SeqNo == Enqueued[2].SeqNo);
		CHECK(Dequeued[3]->SeqNo == Enqueued[1].SeqNo);
		CHECK(Dequeued[4]->SeqNo == Enqueued[0].SeqNo);
	}

	SECTION("DequeueByOffset")
	{
		// Arrange
		const int32						ExpectedReadCount = 20;
		FPlatformIoDispatcherStats		Stats;
		FIoQueue						Queue(Stats);
		TArray<FIoFileBlockRequest> 	Enqueued;
		FIoFileHandle					FileHandle(1);
		uint64							FileBlockOffset = 0; 

		Queue.SortByOffset(true);

		for (int32 Idx = 0; Idx < ExpectedReadCount; ++Idx) 
		{
			FIoFileBlockRequest& Request = Enqueued.AddDefaulted_GetRef();
			Request.FileHandle = FileHandle;
			Request.FileOffset = FileBlockOffset++;
		}

		FIoFileBlockRequestList ToEnqueue;
		ToEnqueue.AddTail(&Enqueued[0]); // We need one successful read before sorting on offset works
		for (int32 Idx = Enqueued.Num() - 1; Idx >= 1; --Idx)
		{
			ToEnqueue.AddTail(&Enqueued[Idx]);
		}

		// Act
		Queue.Enqueue(MoveTemp(ToEnqueue));

		TArray<FIoFileBlockRequest*> Dequeued;
		while (FIoFileBlockRequest* Request = Queue.Dequeue())
		{
			Dequeued.Add(Request);
		}

		// Assert
		CHECK(Dequeued.Num() == Enqueued.Num());
		for (int32 Idx = 0; Idx < Dequeued.Num(); ++Idx) 
		{
			CHECK(Dequeued[Idx]->SeqNo == Enqueued[Idx].SeqNo);
		}
	}

	SECTION("EmptyQueueReturnsNull")
	{
		// Arrange
		const bool					bSortByOffset = GENERATE(false, true);
		FPlatformIoDispatcherStats	Stats;
		FIoQueue					Queue(Stats);
		Queue.SortByOffset(bSortByOffset);

		// Act & Assert
		CHECK(Queue.Peek() == nullptr);
		CHECK(Queue.Dequeue() == nullptr);

		// Reprioritizing an empty queue must be harmless
		Queue.Reprioritize();
		Queue.ReprioritizeCancelled();
		CHECK(Queue.Peek() == nullptr);
		CHECK(Queue.Dequeue() == nullptr);
	}

	SECTION("EnqueueEmptyList")
	{
		// Arrange
		const bool					bSortByOffset = GENERATE(false, true);
		FPlatformIoDispatcherStats	Stats;
		FIoQueue					Queue(Stats);
		Queue.SortByOffset(bSortByOffset);

		// Act
		Queue.Enqueue(FIoFileBlockRequestList());

		// Assert
		CHECK(Queue.Peek() == nullptr);
		CHECK(Queue.Dequeue() == nullptr);
	}

	SECTION("QueueStatusIsUpdated")
	{
		// Arrange
		const bool					bSortByOffset = GENERATE(false, true);
		FPlatformIoDispatcherStats	Stats;
		FIoQueue					Queue(Stats);
		TArray<FIoFileBlockRequest>	Enqueued;
		Queue.SortByOffset(bSortByOffset);
		Enqueued.SetNum(2);
		CHECK(Enqueued[0].QueueStatus == FIoFileBlockRequest::EQueueStatus::None);

		// Act
		Queue.Enqueue(ToList(Enqueued));

		// Assert
		CHECK(Enqueued[0].QueueStatus == FIoFileBlockRequest::EQueueStatus::Enqueued);
		CHECK(Enqueued[1].QueueStatus == FIoFileBlockRequest::EQueueStatus::Enqueued);

		FIoFileBlockRequest* Peeked = Queue.Peek();
		REQUIRE(Peeked != nullptr);
		CHECK(Peeked->QueueStatus == FIoFileBlockRequest::EQueueStatus::Enqueued);

		FIoFileBlockRequest* Dequeued = Queue.Dequeue();
		REQUIRE(Dequeued != nullptr);
		CHECK(Dequeued->QueueStatus == FIoFileBlockRequest::EQueueStatus::Dequeued);

		const FIoFileBlockRequest* Remaining = Dequeued == &Enqueued[0] ? &Enqueued[1] : &Enqueued[0];
		CHECK(Remaining->QueueStatus == FIoFileBlockRequest::EQueueStatus::Enqueued);
	}

	SECTION("PeekDoesNotDequeue")
	{
		// Arrange
		const bool					bSortByOffset = GENERATE(false, true);
		const int32					ExpectedReadCount = 5;
		FPlatformIoDispatcherStats	Stats;
		FIoQueue					Queue(Stats);
		TArray<FIoFileBlockRequest>	Enqueued;
		FIoFileHandle				FileHandle(1);
		Queue.SortByOffset(bSortByOffset);

		for (int32 Idx = 0; Idx < ExpectedReadCount; ++Idx)
		{
			FIoFileBlockRequest& Request = Enqueued.AddDefaulted_GetRef();
			Request.FileHandle = FileHandle;
			Request.FileOffset = Idx;
		}
		Queue.Enqueue(ToList(Enqueued));

		// Act & Assert
		for (int32 Idx = 0; Idx < ExpectedReadCount; ++Idx)
		{
			FIoFileBlockRequest* Peeked = Queue.Peek();
			CHECK(Queue.Peek() == Peeked);
			CHECK(Queue.Dequeue() == Peeked);
		}

		CHECK(Queue.Peek() == nullptr);
		CHECK(Queue.Dequeue() == nullptr);
	}

	SECTION("PeekMatchesDequeueOrder")
	{
		// Arrange
		const bool					bSortByOffset = GENERATE(false, true);
		const int32					ExpectedReadCount = 20;
		FPlatformIoDispatcherStats	Stats;
		FIoQueue					Queue(Stats);
		TArray<FIoFileBlockRequest>	Enqueued;
		FIoFileHandle				FileHandle(1);
		Queue.SortByOffset(bSortByOffset);

		for (int32 Idx = 0; Idx < ExpectedReadCount; ++Idx)
		{
			FIoFileBlockRequest& Request = Enqueued.AddDefaulted_GetRef();
			Request.FileHandle = FileHandle;
			Request.FileOffset = (Idx * 7) % ExpectedReadCount;
			Request.Priority = Idx % 3;
		}
		Queue.Enqueue(RandomList(Enqueued));

		// Act & Assert
		int32 DequeuedCount = 0;
		while (FIoFileBlockRequest* Peeked = Queue.Peek())
		{
			CHECK(Queue.Dequeue() == Peeked);
			++DequeuedCount;
		}
		CHECK(DequeuedCount == ExpectedReadCount);
	}

	SECTION("EnqueueInMultipleBatches")
	{
		// Arrange
		const bool					bSortByOffset = GENERATE(false, true);
		FPlatformIoDispatcherStats	Stats;
		FIoQueue					Queue(Stats);
		TArray<FIoFileBlockRequest>	Enqueued;
		FIoFileHandle				FileHandle(1);
		Queue.SortByOffset(bSortByOffset);

		for (int32 Idx = 0; Idx < 6; ++Idx)
		{
			FIoFileBlockRequest& Request = Enqueued.AddDefaulted_GetRef();
			Request.FileHandle = FileHandle;
			Request.FileOffset = Idx;
		}

		// Act
		FIoFileBlockRequestList First;
		FIoFileBlockRequestList Second;
		for (int32 Idx = 0; Idx < Enqueued.Num(); ++Idx)
		{
			(Idx % 2 == 0 ? First : Second).AddTail(&Enqueued[Idx]);
		}
		Queue.Enqueue(MoveTemp(First));
		FIoFileBlockRequest* FirstDequeued = Queue.Dequeue();
		Queue.Enqueue(MoveTemp(Second));
		TArray<FIoFileBlockRequest*> Dequeued = DequeueAll(Queue);

		// Assert
		REQUIRE(FirstDequeued != nullptr);
		CHECK(FirstDequeued == &Enqueued[0]);
		CHECK(Dequeued.Num() == Enqueued.Num() - 1);
		for (int32 Idx = 0; Idx < Dequeued.Num(); ++Idx)
		{
			CHECK(Dequeued[Idx] == &Enqueued[Idx + 1]);
		}
	}

	SECTION("PriorityTakesPrecedenceOverSeqNo")
	{
		// Arrange
		const bool					bSortByOffset = GENERATE(false, true);
		FPlatformIoDispatcherStats	Stats;
		FIoQueue					Queue(Stats);
		TArray<FIoFileBlockRequest>	Enqueued;
		FIoFileHandle				FileHandle(1);
		Queue.SortByOffset(bSortByOffset);

		Enqueued.SetNum(3);
		for (FIoFileBlockRequest& Request : Enqueued)
		{
			Request.FileHandle = FileHandle;
		}
		Enqueued[0].Priority = IoDispatcherPriority_Low;
		Enqueued[1].Priority = IoDispatcherPriority_Max;
		Enqueued[2].Priority = IoDispatcherPriority_Medium;

		// Act
		Queue.Enqueue(ToList(Enqueued));
		TArray<FIoFileBlockRequest*> Dequeued = DequeueAll(Queue);

		// Assert
		REQUIRE(Dequeued.Num() == 3);
		CHECK(Dequeued[0] == &Enqueued[1]);
		CHECK(Dequeued[1] == &Enqueued[2]);
		CHECK(Dequeued[2] == &Enqueued[0]);
	}

	SECTION("ReprioritizeWithoutChangesKeepsOrder")
	{
		// Arrange
		const bool					bSortByOffset = GENERATE(false, true);
		FPlatformIoDispatcherStats	Stats;
		FIoQueue					Queue(Stats);
		TArray<FIoFileBlockRequest>	Enqueued;
		FIoFileHandle				FileHandle(1);
		Queue.SortByOffset(bSortByOffset);

		for (int32 Idx = 0; Idx < 5; ++Idx)
		{
			FIoFileBlockRequest& Request = Enqueued.AddDefaulted_GetRef();
			Request.FileHandle = FileHandle;
			Request.FileOffset = Idx;
		}
		Queue.Enqueue(ToList(Enqueued));

		// Act
		Queue.Reprioritize();
		TArray<FIoFileBlockRequest*> Dequeued = DequeueAll(Queue);

		// Assert
		REQUIRE(Dequeued.Num() == Enqueued.Num());
		for (int32 Idx = 0; Idx < Dequeued.Num(); ++Idx)
		{
			CHECK(Dequeued[Idx] == &Enqueued[Idx]);
		}
	}

	SECTION("ReprioritizeSortedByOffset")
	{
		// Arrange
		FScopedIntOverride			MaintainSorting(GIoDispatcherMaintainSortingOnPriorityChange, 1);
		FPlatformIoDispatcherStats	Stats;
		FIoQueue					Queue(Stats);
		TArray<FIoFileBlockRequest>	Enqueued;
		FIoFileHandle				FileHandle(1);
		Queue.SortByOffset(true);

		for (int32 Idx = 0; Idx < 5; ++Idx)
		{
			FIoFileBlockRequest& Request = Enqueued.AddDefaulted_GetRef();
			Request.FileHandle = FileHandle;
			Request.FileOffset = Idx;
		}
		Queue.Enqueue(ToList(Enqueued));

		// Act
		Enqueued[3].Priority = IoDispatcherPriority_Max;
		Enqueued[1].Priority = IoDispatcherPriority_Min;
		Queue.Reprioritize();
		TArray<FIoFileBlockRequest*> Dequeued = DequeueAll(Queue);

		// Assert
		// [3] is read first. The remaining default priority requests continue forward from its offset ([4]),
		// then wrap around to the oldest outstanding request. [1] is read last due to its low priority.
		REQUIRE(Dequeued.Num() == Enqueued.Num());
		CHECK(Dequeued[0] == &Enqueued[3]);
		CHECK(Dequeued[1] == &Enqueued[4]);
		CHECK(Dequeued[2] == &Enqueued[0]);
		CHECK(Dequeued[3] == &Enqueued[2]);
		CHECK(Dequeued[4] == &Enqueued[1]);
	}

	SECTION("ReprioritizeInvalidatesPeek")
	{
		// Arrange
		const bool					bSortByOffset = GENERATE(false, true);
		FPlatformIoDispatcherStats	Stats;
		FIoQueue					Queue(Stats);
		TArray<FIoFileBlockRequest>	Enqueued;
		FIoFileHandle				FileHandle(1);
		Queue.SortByOffset(bSortByOffset);

		for (int32 Idx = 0; Idx < 3; ++Idx)
		{
			FIoFileBlockRequest& Request = Enqueued.AddDefaulted_GetRef();
			Request.FileHandle = FileHandle;
			Request.FileOffset = Idx;
		}
		Queue.Enqueue(ToList(Enqueued));
		CHECK(Queue.Peek() == &Enqueued[0]);

		// Act
		Enqueued[2].Priority = IoDispatcherPriority_High;
		Queue.Reprioritize();

		// Assert
		CHECK(Queue.Peek() == &Enqueued[2]);
		CHECK(Queue.Dequeue() == &Enqueued[2]);
	}

	SECTION("CancelledOrderedBySeqNo")
	{
		// Arrange
		const bool					bSortByOffset = GENERATE(false, true);
		FPlatformIoDispatcherStats	Stats;
		FIoQueue					Queue(Stats);
		TArray<FIoFileBlockRequest>	Enqueued;
		FIoFileHandle				FileHandle(1);
		Queue.SortByOffset(bSortByOffset);

		for (int32 Idx = 0; Idx < 5; ++Idx)
		{
			FIoFileBlockRequest& Request = Enqueued.AddDefaulted_GetRef();
			Request.FileHandle = FileHandle;
			Request.FileOffset = Idx;
		}
		Queue.Enqueue(RandomList(Enqueued));

		// Act
		Enqueued[4].ErrorCode = EIoErrorCode::Cancelled;
		Enqueued[1].ErrorCode = EIoErrorCode::Cancelled;
		Queue.ReprioritizeCancelled();
		TArray<FIoFileBlockRequest*> Dequeued = DequeueAll(Queue);

		// Assert
		REQUIRE(Dequeued.Num() == Enqueued.Num());
		CHECK(Dequeued[0] == &Enqueued[1]);
		CHECK(Dequeued[1] == &Enqueued[4]);
	}

	SECTION("CancelledIgnoresPriority")
	{
		// Arrange
		const bool					bSortByOffset = GENERATE(false, true);
		FPlatformIoDispatcherStats	Stats;
		FIoQueue					Queue(Stats);
		TArray<FIoFileBlockRequest>	Enqueued;
		FIoFileHandle				FileHandle(1);
		Queue.SortByOffset(bSortByOffset);

		Enqueued.SetNum(3);
		for (FIoFileBlockRequest& Request : Enqueued)
		{
			Request.FileHandle = FileHandle;
		}
		Enqueued[0].Priority = IoDispatcherPriority_Max;
		Enqueued[1].Priority = IoDispatcherPriority_Medium;
		Enqueued[2].Priority = IoDispatcherPriority_Min;
		Queue.Enqueue(ToList(Enqueued));

		// Act
		Enqueued[2].ErrorCode = EIoErrorCode::Cancelled;
		Queue.ReprioritizeCancelled();
		TArray<FIoFileBlockRequest*> Dequeued = DequeueAll(Queue);

		// Assert
		REQUIRE(Dequeued.Num() == 3);
		CHECK(Dequeued[0] == &Enqueued[2]);
		CHECK(Dequeued[1] == &Enqueued[0]);
		CHECK(Dequeued[2] == &Enqueued[1]);
	}

	SECTION("PeekReturnsCancelledFirst")
	{
		// Arrange
		const bool					bSortByOffset = GENERATE(false, true);
		FPlatformIoDispatcherStats	Stats;
		FIoQueue					Queue(Stats);
		TArray<FIoFileBlockRequest>	Enqueued;
		FIoFileHandle				FileHandle(1);
		Queue.SortByOffset(bSortByOffset);

		for (int32 Idx = 0; Idx < 3; ++Idx)
		{
			FIoFileBlockRequest& Request = Enqueued.AddDefaulted_GetRef();
			Request.FileHandle = FileHandle;
			Request.FileOffset = Idx;
		}
		Queue.Enqueue(ToList(Enqueued));
		CHECK(Queue.Peek() == &Enqueued[0]);

		// Act
		Enqueued[2].ErrorCode = EIoErrorCode::Cancelled;
		Queue.ReprioritizeCancelled();

		// Assert
		CHECK(Queue.Peek() == &Enqueued[2]);
		CHECK(Queue.Peek() == &Enqueued[2]);
		CHECK(Enqueued[2].QueueStatus == FIoFileBlockRequest::EQueueStatus::Enqueued);
		CHECK(Queue.Dequeue() == &Enqueued[2]);
		CHECK(Queue.Peek() == &Enqueued[0]);
	}

	SECTION("CancelledNotMovedWithoutReprioritizeCancelled")
	{
		// Arrange
		const bool					bSortByOffset = GENERATE(false, true);
		FPlatformIoDispatcherStats	Stats;
		FIoQueue					Queue(Stats);
		TArray<FIoFileBlockRequest>	Enqueued;
		FIoFileHandle				FileHandle(1);
		Queue.SortByOffset(bSortByOffset);

		for (int32 Idx = 0; Idx < 3; ++Idx)
		{
			FIoFileBlockRequest& Request = Enqueued.AddDefaulted_GetRef();
			Request.FileHandle = FileHandle;
			Request.FileOffset = Idx;
		}
		Queue.Enqueue(ToList(Enqueued));

		// Act
		Enqueued[2].ErrorCode = EIoErrorCode::Cancelled;
		TArray<FIoFileBlockRequest*> Dequeued = DequeueAll(Queue);

		// Assert
		REQUIRE(Dequeued.Num() == 3);
		CHECK(Dequeued[0] == &Enqueued[0]);
		CHECK(Dequeued[1] == &Enqueued[1]);
		CHECK(Dequeued[2] == &Enqueued[2]);
	}

	SECTION("ReprioritizeCancelledIsConsumed")
	{
		// Arrange
		const bool					bSortByOffset = GENERATE(false, true);
		FPlatformIoDispatcherStats	Stats;
		FIoQueue					Queue(Stats);
		TArray<FIoFileBlockRequest>	Enqueued;
		FIoFileHandle				FileHandle(1);
		Queue.SortByOffset(bSortByOffset);

		for (int32 Idx = 0; Idx < 4; ++Idx)
		{
			FIoFileBlockRequest& Request = Enqueued.AddDefaulted_GetRef();
			Request.FileHandle = FileHandle;
			Request.FileOffset = Idx;
		}
		Queue.Enqueue(ToList(Enqueued));

		// Act
		Enqueued[2].ErrorCode = EIoErrorCode::Cancelled;
		Queue.ReprioritizeCancelled();
		FIoFileBlockRequest* First = Queue.Dequeue();

		// This request is cancelled after the queue already scanned for cancelled requests
		Enqueued[3].ErrorCode = EIoErrorCode::Cancelled;
		TArray<FIoFileBlockRequest*> Dequeued = DequeueAll(Queue);

		// Assert
		CHECK(First == &Enqueued[2]);
		REQUIRE(Dequeued.Num() == 3);
		CHECK(Dequeued[0] == &Enqueued[0]);
		CHECK(Dequeued[1] == &Enqueued[1]);
		CHECK(Dequeued[2] == &Enqueued[3]);
	}

	SECTION("EnqueueAfterCancelled")
	{
		// Arrange
		const bool					bSortByOffset = GENERATE(false, true);
		FPlatformIoDispatcherStats	Stats;
		FIoQueue					Queue(Stats);
		TArray<FIoFileBlockRequest>	Enqueued;
		FIoFileHandle				FileHandle(1);
		Queue.SortByOffset(bSortByOffset);

		for (int32 Idx = 0; Idx < 3; ++Idx)
		{
			FIoFileBlockRequest& Request = Enqueued.AddDefaulted_GetRef();
			Request.FileHandle = FileHandle;
			Request.FileOffset = Idx;
		}

		FIoFileBlockRequestList First;
		First.AddTail(&Enqueued[0]);
		First.AddTail(&Enqueued[1]);
		Queue.Enqueue(MoveTemp(First));
		Enqueued[1].ErrorCode = EIoErrorCode::Cancelled;
		Queue.ReprioritizeCancelled();

		// Act
		FIoFileBlockRequestList Second;
		Second.AddTail(&Enqueued[2]);
		Queue.Enqueue(MoveTemp(Second));
		TArray<FIoFileBlockRequest*> Dequeued = DequeueAll(Queue);

		// Assert
		REQUIRE(Dequeued.Num() == 3);
		CHECK(Dequeued[0] == &Enqueued[1]);
		CHECK(Dequeued[1] == &Enqueued[0]);
		CHECK(Dequeued[2] == &Enqueued[2]);
	}

	SECTION("DequeueByOffsetAcrossFiles")
	{
		// Arrange
		FPlatformIoDispatcherStats	Stats;
		FIoQueue					Queue(Stats);
		TArray<FIoFileBlockRequest>	Enqueued;
		FIoFileHandle				FileA(1);
		FIoFileHandle				FileB(2);
		Queue.SortByOffset(true);

		Enqueued.SetNum(4);
		Enqueued[0].FileHandle = FileB;	Enqueued[0].FileOffset = 0;
		Enqueued[1].FileHandle = FileA;	Enqueued[1].FileOffset = 0;
		Enqueued[2].FileHandle = FileB;	Enqueued[2].FileOffset = 10;
		Enqueued[3].FileHandle = FileA;	Enqueued[3].FileOffset = 10;

		// Act
		Queue.Enqueue(ToList(Enqueued));
		TArray<FIoFileBlockRequest*> Dequeued = DequeueAll(Queue);

		// Assert
		// The oldest request is read first, then reads continue forward in the same file. When no further reads
		// are available in that file the oldest outstanding request is picked.
		REQUIRE(Dequeued.Num() == 4);
		CHECK(Dequeued[0] == &Enqueued[0]);
		CHECK(Dequeued[1] == &Enqueued[2]);
		CHECK(Dequeued[2] == &Enqueued[1]);
		CHECK(Dequeued[3] == &Enqueued[3]);
	}

	SECTION("DequeueByOffsetHigherPriorityFirst")
	{
		// Arrange
		FPlatformIoDispatcherStats	Stats;
		FIoQueue					Queue(Stats);
		TArray<FIoFileBlockRequest>	Enqueued;
		FIoFileHandle				FileHandle(1);
		Queue.SortByOffset(true);

		for (int32 Idx = 0; Idx < 4; ++Idx)
		{
			FIoFileBlockRequest& Request = Enqueued.AddDefaulted_GetRef();
			Request.FileHandle = FileHandle;
			Request.FileOffset = Idx;
			Request.Priority = Idx < 2 ? IoDispatcherPriority_Low : IoDispatcherPriority_High;
		}

		// Act
		Queue.Enqueue(ToList(Enqueued));
		TArray<FIoFileBlockRequest*> Dequeued = DequeueAll(Queue);

		// Assert
		REQUIRE(Dequeued.Num() == 4);
		CHECK(Dequeued[0]->Priority == IoDispatcherPriority_High);
		CHECK(Dequeued[1]->Priority == IoDispatcherPriority_High);
		CHECK(Dequeued[2]->Priority == IoDispatcherPriority_Low);
		CHECK(Dequeued[3]->Priority == IoDispatcherPriority_Low);
		CHECK(Dequeued[0]->FileOffset < Dequeued[1]->FileOffset);
		CHECK(Dequeued[2]->FileOffset < Dequeued[3]->FileOffset);
	}

	SECTION("MaintainSortingOnPriorityChange")
	{
		// Arrange
		const bool					bMaintainSorting = GENERATE(false, true);
		FScopedIntOverride			MaintainSorting(GIoDispatcherMaintainSortingOnPriorityChange, bMaintainSorting ? 1 : 0);
		FPlatformIoDispatcherStats	Stats;
		FIoQueue					Queue(Stats);
		TArray<FIoFileBlockRequest>	Enqueued;
		FIoFileHandle				FileHandle(1);
		Queue.SortByOffset(true);

		// Enqueued[0] is the only high priority request and is read first. Of the low priority requests,
		// [1] is the oldest while [2] is the closest to the last read offset.
		Enqueued.SetNum(3);
		for (FIoFileBlockRequest& Request : Enqueued)
		{
			Request.FileHandle = FileHandle;
		}
		Enqueued[0].FileOffset	= 0;
		Enqueued[0].Priority	= IoDispatcherPriority_High;
		Enqueued[1].FileOffset	= 50;
		Enqueued[1].Priority	= IoDispatcherPriority_Low;
		Enqueued[2].FileOffset	= 10;
		Enqueued[2].Priority	= IoDispatcherPriority_Low;

		// Act
		Queue.Enqueue(ToList(Enqueued));
		TArray<FIoFileBlockRequest*> Dequeued = DequeueAll(Queue);

		// Assert
		REQUIRE(Dequeued.Num() == 3);
		CHECK(Dequeued[0] == &Enqueued[0]);
		if (bMaintainSorting)
		{
			CHECK(Dequeued[1] == &Enqueued[2]);
			CHECK(Dequeued[2] == &Enqueued[1]);
		}
		else
		{
			CHECK(Dequeued[1] == &Enqueued[1]);
			CHECK(Dequeued[2] == &Enqueued[2]);
		}
	}

	SECTION("RequestLatencyCircuitBreaker")
	{
		// Arrange
		const bool					bCircuitBreaker = GENERATE(false, true);
		FScopedIntOverride			CircuitBreaker(GIoDispatcherRequestLatencyCircuitBreakerMS, bCircuitBreaker ? 1 : 0);
		FPlatformIoDispatcherStats	Stats;
		FIoQueue					Queue(Stats);
		TArray<FIoFileBlockRequest>	Enqueued;
		FIoFileHandle				FileHandle(1);
		Queue.SortByOffset(true);

		// Reads normally continue forward from the last offset: [0], [2], [1]. When the oldest outstanding
		// request ([1]) has waited too long it is read before the next sequential read.
		Enqueued.SetNum(3);
		for (FIoFileBlockRequest& Request : Enqueued)
		{
			Request.FileHandle = FileHandle;
		}
		Enqueued[0].FileOffset	= 0;
		Enqueued[1].FileOffset	= 50;
		Enqueued[2].FileOffset	= 10;
		Enqueued[1].TimeCreated	= FPlatformTime::Cycles64() - FPlatformTime::SecondsToCycles64(24.0 * 60.0 * 60.0);

		// Act
		Queue.Enqueue(ToList(Enqueued));
		TArray<FIoFileBlockRequest*> Dequeued = DequeueAll(Queue);

		// Assert
		REQUIRE(Dequeued.Num() == 3);
		CHECK(Dequeued[0] == &Enqueued[0]);
		if (bCircuitBreaker)
		{
			CHECK(Dequeued[1] == &Enqueued[1]);
			CHECK(Dequeued[2] == &Enqueued[2]);
		}
		else
		{
			CHECK(Dequeued[1] == &Enqueued[2]);
			CHECK(Dequeued[2] == &Enqueued[1]);
		}
	}

	SECTION("LockUnlock")
	{
		// Arrange
		FPlatformIoDispatcherStats	Stats;
		FIoQueue					Queue(Stats);
		TArray<FIoFileBlockRequest>	Enqueued;
		Enqueued.SetNum(2);

		// Act
		Queue.Lock();
		Queue.Enqueue(ToList(Enqueued));
		FIoFileBlockRequest* Peeked = Queue.Peek();
		FIoFileBlockRequest* Dequeued = Queue.Dequeue();
		Queue.Unlock();

		// Assert
		CHECK(Peeked == &Enqueued[0]);
		CHECK(Dequeued == Peeked);

		// The lock must be reusable after being released
		Queue.Lock();
		CHECK(Queue.Dequeue() == &Enqueued[1]);
		Queue.Unlock();
	}
}

TEST_CASE("Core::IO::Platform::RequestMgr", "[Core][IO]")
{
	using namespace PlatformIoDispatcherTest;

	SECTION("CreateScatterGatherRequest")
	{
		// Arrange
		FRequestMgrFixture	Fixture;
		int32				UserData = 0;

		// Act
		FIoPlatformReadRequest& ReadRequest = Fixture.CreateScatterGather(7, &UserData, 1024);

		// Assert
		CHECK(ReadRequest.IsScatterGather());
		CHECK_FALSE(ReadRequest.IsDirectRead());
		CHECK(ReadRequest.FileId == 7);
		CHECK(ReadRequest.UserData == &UserData);
		CHECK(ReadRequest.DstSize == 1024);
		CHECK(&ReadRequest.Dst == &Fixture.Dst);
		CHECK(ReadRequest.RefCount == 1);
		CHECK(ReadRequest.RemainingBlocks.load() == 0);
		CHECK(ReadRequest.ErrorCode.load() == EIoErrorCode::Ok);
		CHECK(ReadRequest.FileBlockLink.FileBlockCount == 0);
		CHECK(ReadRequest.FileBlockLink.NextLink == nullptr);
	}

	SECTION("CreateDirectReadRequest")
	{
		// Arrange
		FRequestMgrFixture	Fixture;
		int32				UserData = 0;

		// Act
		FIoPlatformReadRequest& ReadRequest = Fixture.CreateDirectRead(3, &UserData, 512);

		// Assert
		CHECK(ReadRequest.IsDirectRead());
		CHECK_FALSE(ReadRequest.IsScatterGather());
		CHECK(ReadRequest.FileId == 3);
		CHECK(ReadRequest.UserData == &UserData);
		CHECK(ReadRequest.DstSize == 512);
		CHECK(ReadRequest.RefCount == 1);
	}

	SECTION("DestroyReadRequestReleasesReference")
	{
		// Arrange
		FRequestMgrFixture		Fixture;
		FIoPlatformReadRequest&	ReadRequest = Fixture.CreateScatterGather();
		ReadRequest.RefCount = 2;

		// Act
		Fixture.Mgr.Destroy(ReadRequest);

		// Assert
		CHECK(ReadRequest.RefCount == 1);
		// The fixture destroys the request, and its last reference, when going out of scope
	}

	SECTION("DestroyReadRequestFreesBlockLinks")
	{
		// Arrange
		FRequestMgrFixture		Fixture;
		FIoPlatformReadRequest&	ReadRequest = Fixture.CreateScatterGather();
		for (uint32 BlockId = 0; BlockId < LinkCapacity * 3; ++BlockId)
		{
			Fixture.Mgr.AddFileBlockRequest(ReadRequest, FIoBlockKey(1, BlockId));
		}

		// Act
		Fixture.Forget(ReadRequest);
		Fixture.Mgr.Destroy(ReadRequest);

		// Assert
		// Nothing to check on the destroyed request, the request allocators verify that all requests were freed
	}

	SECTION("GetOrCreateFileBlockRequest")
	{
		// Arrange
		FRequestMgrFixture		Fixture;
		FIoPlatformReadRequest&	ReadRequest = Fixture.CreateScatterGather();
		const FIoBlockKey		BlockKey(1, 5);
		bool					bCreated = false;
		CHECK(Fixture.Mgr.GetFileBlockRequest(BlockKey) == nullptr);

		// Act
		FIoFileBlockRequest& FileBlockRequest = Fixture.GetOrCreateFileBlock(ReadRequest, BlockKey, bCreated);

		// Assert
		CHECK(bCreated);
		CHECK(FileBlockRequest.BlockKey == BlockKey);
		CHECK(Fixture.Mgr.GetFileBlockRequest(BlockKey) == &FileBlockRequest);
		CHECK(ReadRequest.FileBlockLink.FileBlockCount == 1);
		CHECK(ReadRequest.FileBlockLink.FileBlockIds[0] == 5);
	}

	SECTION("GetOrCreateFileBlockRequestReturnsExisting")
	{
		// Arrange
		FRequestMgrFixture		Fixture;
		FIoPlatformReadRequest&	ReadRequestA = Fixture.CreateScatterGather();
		FIoPlatformReadRequest&	ReadRequestB = Fixture.CreateScatterGather();
		const FIoBlockKey		BlockKey(1, 5);
		bool					bCreatedA = false;
		bool					bCreatedB = true;

		// Act
		FIoFileBlockRequest& FileBlockA = Fixture.GetOrCreateFileBlock(ReadRequestA, BlockKey, bCreatedA);
		FIoFileBlockRequest& FileBlockB = Fixture.GetOrCreateFileBlock(ReadRequestB, BlockKey, bCreatedB);

		// Assert
		CHECK(bCreatedA);
		CHECK_FALSE(bCreatedB);
		CHECK(&FileBlockA == &FileBlockB);
		CHECK(ReadRequestA.FileBlockLink.FileBlockCount == 1);
		CHECK(ReadRequestB.FileBlockLink.FileBlockCount == 1);
	}

	SECTION("GetOrCreateFileBlockRequestSameReadRequestTwice")
	{
		// Arrange
		FRequestMgrFixture		Fixture;
		FIoPlatformReadRequest&	ReadRequest = Fixture.CreateScatterGather();
		const FIoBlockKey		BlockKey(1, 5);
		bool					bCreated = false;

		// Act
		Fixture.GetOrCreateFileBlock(ReadRequest, BlockKey, bCreated);
		Fixture.GetOrCreateFileBlock(ReadRequest, BlockKey, bCreated);

		// Assert
		CHECK_FALSE(bCreated);
		CHECK(ReadRequest.FileBlockLink.FileBlockCount == 1);
	}

	SECTION("GetFileBlockRequestUnknownKey")
	{
		// Arrange
		FRequestMgrFixture		Fixture;
		FIoPlatformReadRequest&	ReadRequest = Fixture.CreateScatterGather();
		bool					bCreated = false;
		Fixture.GetOrCreateFileBlock(ReadRequest, FIoBlockKey(1, 5), bCreated);

		// Act & Assert
		CHECK(Fixture.Mgr.GetFileBlockRequest(FIoBlockKey(1, 6)) == nullptr);
		CHECK(Fixture.Mgr.GetFileBlockRequest(FIoBlockKey(2, 5)) == nullptr);
	}

	SECTION("CreateFileBlockRequestIsNotLookedUp")
	{
		// Arrange
		FRequestMgrFixture	Fixture;
		const FIoBlockKey	BlockKey(1, 5);

		// Act
		FIoFileBlockRequest& FileBlockRequest = Fixture.CreateFileBlock();
		FileBlockRequest.BlockKey = BlockKey;

		// Assert
		CHECK(Fixture.Mgr.GetFileBlockRequest(BlockKey) == nullptr);
	}

	SECTION("AddFileBlockRequestToLinkChain")
	{
		// Arrange
		FRequestMgrFixture		Fixture;
		FIoPlatformReadRequest&	ReadRequest = Fixture.CreateScatterGather();
		const uint32			BlockCount = LinkCapacity + 2;

		// Act
		for (uint32 BlockId = 0; BlockId < BlockCount; ++BlockId)
		{
			Fixture.Mgr.AddFileBlockRequest(ReadRequest, FIoBlockKey(1, BlockId));
		}

		// Assert
		CHECK(ReadRequest.FileBlockLink.FileBlockCount == LinkCapacity);
		REQUIRE(ReadRequest.FileBlockLink.NextLink != nullptr);
		CHECK(ReadRequest.FileBlockLink.NextLink->FileBlockCount == 2);
		CHECK(ReadRequest.FileBlockLink.NextLink->NextLink == nullptr);
		for (uint32 Idx = 0; Idx < LinkCapacity; ++Idx)
		{
			CHECK(ReadRequest.FileBlockLink.FileBlockIds[Idx] == Idx);
		}
		CHECK(ReadRequest.FileBlockLink.NextLink->FileBlockIds[0] == LinkCapacity);
		CHECK(ReadRequest.FileBlockLink.NextLink->FileBlockIds[1] == LinkCapacity + 1);
	}

	SECTION("AddFileBlockRequestIgnoresDuplicates")
	{
		// Arrange
		FRequestMgrFixture		Fixture;
		FIoPlatformReadRequest&	ReadRequest = Fixture.CreateScatterGather();

		// Act
		for (uint32 Round = 0; Round < 3; ++Round)
		{
			for (uint32 BlockId = 0; BlockId < LinkCapacity + 1; ++BlockId)
			{
				Fixture.Mgr.AddFileBlockRequest(ReadRequest, FIoBlockKey(1, BlockId));
			}
		}

		// Assert
		CHECK(ReadRequest.FileBlockLink.FileBlockCount == LinkCapacity);
		REQUIRE(ReadRequest.FileBlockLink.NextLink != nullptr);
		CHECK(ReadRequest.FileBlockLink.NextLink->FileBlockCount == 1);
	}

	SECTION("AddFileBlockRequestByRequest")
	{
		// Arrange
		FRequestMgrFixture		Fixture;
		FIoPlatformReadRequest&	ReadRequest = Fixture.CreateScatterGather();
		FIoFileBlockRequest&	FileBlockRequest = Fixture.CreateFileBlock();
		FileBlockRequest.BlockKey = FIoBlockKey(1, 9);

		// Act
		Fixture.Mgr.AddFileBlockRequest(ReadRequest, FileBlockRequest);

		// Assert
		CHECK(ReadRequest.FileBlockLink.FileBlockCount == 1);
		CHECK(ReadRequest.FileBlockLink.FileBlockIds[0] == 9);
	}

	SECTION("GetFileBlockRequests")
	{
		// Arrange
		FRequestMgrFixture		Fixture;
		FIoPlatformReadRequest&	ReadRequest = Fixture.CreateScatterGather();
		const uint32			BlockCount = LinkCapacity + 3;
		TArray<FIoFileBlockRequest*> Expected;
		bool					bCreated = false;

		for (uint32 BlockId = 0; BlockId < BlockCount; ++BlockId)
		{
			Expected.Add(&Fixture.GetOrCreateFileBlock(ReadRequest, FIoBlockKey(1, BlockId), bCreated));
		}
		// Linked to the read request but with no file block request to look up
		Fixture.Mgr.AddFileBlockRequest(ReadRequest, FIoBlockKey(1, 100));

		// Act
		FTempArray<FIoFileBlockRequest*> Actual;
		Fixture.Mgr.GetFileBlockRequests(ReadRequest, Actual);

		// Assert
		REQUIRE(Actual.Num() == Expected.Num());
		for (int32 Idx = 0; Idx < Expected.Num(); ++Idx)
		{
			CHECK(Actual[Idx] == Expected[Idx]);
		}
	}

	SECTION("GetFileBlockRequestsNoneInLookup")
	{
		// Arrange
		FRequestMgrFixture		Fixture;
		FIoPlatformReadRequest&	ReadRequest = Fixture.CreateScatterGather();
		Fixture.Mgr.AddFileBlockRequest(ReadRequest, FIoBlockKey(1, 0));

		// Act
		FTempArray<FIoFileBlockRequest*> Actual;
		Fixture.Mgr.GetFileBlockRequests(ReadRequest, Actual);

		// Assert
		CHECK(Actual.IsEmpty());
	}

	SECTION("DestroyFileBlockRequestRemovesLookup")
	{
		// Arrange
		FRequestMgrFixture		Fixture;
		FIoPlatformReadRequest&	ReadRequest = Fixture.CreateScatterGather();
		const FIoBlockKey		BlockKey(1, 5);
		bool					bCreated = false;
		FIoFileBlockRequest&	FileBlockRequest = Fixture.GetOrCreateFileBlock(ReadRequest, BlockKey, bCreated);
		FileBlockRequest.ErrorCode = EIoErrorCode::Ok;

		// Act
		Fixture.Forget(FileBlockRequest);
		Fixture.Mgr.Destroy(FileBlockRequest);

		// Assert
		CHECK(Fixture.Mgr.GetFileBlockRequest(BlockKey) == nullptr);
	}

	SECTION("DestroyCancelledFileBlockRequestKeepsLookup")
	{
		// Arrange
		FRequestMgrFixture		Fixture;
		FIoPlatformReadRequest&	ReadRequest = Fixture.CreateScatterGather();
		const FIoBlockKey		BlockKey(1, 5);
		bool					bCreated = false;
		FIoFileBlockRequest&	Current = Fixture.GetOrCreateFileBlock(ReadRequest, BlockKey, bCreated);

		// A cancelled file block request is removed from the lookup when cancelled, the block key can then be
		// reused by a new request that must not be affected when the cancelled request is destroyed.
		FIoFileBlockRequest& Cancelled = Fixture.CreateFileBlock();
		Cancelled.BlockKey = BlockKey;
		Cancelled.ErrorCode = EIoErrorCode::Cancelled;

		// Act
		Fixture.Forget(Cancelled);
		Fixture.Mgr.Destroy(Cancelled);

		// Assert
		CHECK(Fixture.Mgr.GetFileBlockRequest(BlockKey) == &Current);
	}

	SECTION("GetOrCreateEncodedBlockRequest")
	{
		// Arrange
		FRequestMgrFixture	Fixture;
		const FIoBlockKey	BlockKey(1, 5);
		bool				bCreatedFirst = false;
		bool				bCreatedSecond = true;
		bool				bCreatedOther = false;

		// Act
		FIoEncodedBlockRequest& First = Fixture.GetOrCreateEncodedBlock(BlockKey, bCreatedFirst);
		FIoEncodedBlockRequest& Second = Fixture.GetOrCreateEncodedBlock(BlockKey, bCreatedSecond);
		FIoEncodedBlockRequest& Other = Fixture.GetOrCreateEncodedBlock(FIoBlockKey(1, 6), bCreatedOther);

		// Assert
		CHECK(bCreatedFirst);
		CHECK_FALSE(bCreatedSecond);
		CHECK(bCreatedOther);
		CHECK(&First == &Second);
		CHECK(&First != &Other);
		CHECK(First.BlockKey == BlockKey);
		CHECK(Other.BlockKey == FIoBlockKey(1, 6));
	}

	SECTION("CreateEncodedBlockRequestIsNotLookedUp")
	{
		// Arrange
		FRequestMgrFixture	Fixture;
		const FIoBlockKey	BlockKey(1, 5);
		bool				bCreated = false;

		// Act
		FIoEncodedBlockRequest& Standalone = Fixture.CreateEncodedBlock();
		Standalone.BlockKey = BlockKey;
		FIoEncodedBlockRequest& Looked = Fixture.GetOrCreateEncodedBlock(BlockKey, bCreated);

		// Assert
		CHECK(bCreated);
		CHECK(&Standalone != &Looked);
	}

	SECTION("RemoveEncodedBlockRequest")
	{
		// Arrange
		FRequestMgrFixture	Fixture;
		const FIoBlockKey	BlockKey(1, 5);
		bool				bCreated = false;
		FIoEncodedBlockRequest& Original = Fixture.GetOrCreateEncodedBlock(BlockKey, bCreated);

		// Act
		Fixture.Mgr.Remove(Original);
		FIoEncodedBlockRequest& Replacement = Fixture.GetOrCreateEncodedBlock(BlockKey, bCreated);

		// Assert
		CHECK(bCreated);
		CHECK(&Replacement != &Original);
	}

	SECTION("RemoveCancelledEncodedBlockRequestKeepsLookup")
	{
		// Arrange
		FRequestMgrFixture	Fixture;
		const FIoBlockKey	BlockKey(1, 5);
		bool				bCreated = false;
		FIoEncodedBlockRequest& Original = Fixture.GetOrCreateEncodedBlock(BlockKey, bCreated);
		Original.ErrorCode = EIoErrorCode::Cancelled;

		// Act
		Fixture.Mgr.Remove(Original);
		FIoEncodedBlockRequest& Looked = Fixture.GetOrCreateEncodedBlock(BlockKey, bCreated);

		// Assert
		CHECK_FALSE(bCreated);
		CHECK(&Looked == &Original);
	}

	SECTION("DestroyEncodedBlockRequestFreesMultiBlockData")
	{
		// Arrange
		FRequestMgrFixture		Fixture;
		FIoEncodedBlockRequest&	EncodedBlockRequest = Fixture.CreateEncodedBlock();
		EncodedBlockRequest.EncodedData		= FMemory::Malloc(16);
		EncodedBlockRequest.FileBlockCount	= 2;

		// Act
		Fixture.Forget(EncodedBlockRequest);
		Fixture.Mgr.Destroy(EncodedBlockRequest);

		// Assert
		// The encoded data is freed by the manager, verified by leak and address sanitizers
	}

	SECTION("DestroyEncodedBlockRequestKeepsSingleBlockData")
	{
		// Arrange
		FRequestMgrFixture		Fixture;
		TArray<uint8>			FileBlockData;
		FileBlockData.Init(0xab, 16);
		FIoEncodedBlockRequest&	EncodedBlockRequest = Fixture.CreateEncodedBlock();
		EncodedBlockRequest.EncodedData		= FileBlockData.GetData();
		EncodedBlockRequest.FileBlockCount	= 1;

		// Act
		Fixture.Forget(EncodedBlockRequest);
		Fixture.Mgr.Destroy(EncodedBlockRequest);

		// Assert
		// With a single file block the encoded data points into the file block buffer, which is not owned
		CHECK(FileBlockData[0] == 0xab);
	}

	SECTION("TryCancelReadRequestWithNoRemainingBlocks")
	{
		// Arrange
		FRequestMgrFixture		Fixture;
		FIoPlatformReadRequest&	ReadRequest = Fixture.CreateScatterGather();
		FIoFileBlockRequest&	FileBlockRequest = Fixture.AddBlock(ReadRequest, 0, 10);
		ReadRequest.RemainingBlocks = 0;
		bool bAnyBlockCancelled = true;

		// Act
		const bool bComplete = Fixture.Mgr.TryCancelReadRequest(ReadRequest, bAnyBlockCancelled);

		// Assert
		CHECK_FALSE(bComplete);
		CHECK_FALSE(bAnyBlockCancelled);
		CHECK(FileBlockRequest.ErrorCode != EIoErrorCode::Cancelled);
		CHECK(Fixture.Mgr.GetFileBlockRequest(FileBlockRequest.BlockKey) == &FileBlockRequest);
	}

	SECTION("TryCancelReadRequest")
	{
		// Arrange
		FRequestMgrFixture		Fixture;
		FIoPlatformReadRequest&	ReadRequest = Fixture.CreateScatterGather();
		FIoFileBlockRequest&	FileBlockA = Fixture.AddBlock(ReadRequest, 0, 10);
		FIoFileBlockRequest&	FileBlockB = Fixture.AddBlock(ReadRequest, 1, 20);
		ReadRequest.RemainingBlocks = 2;
		bool bAnyBlockCancelled = false;

		// Act
		const bool bComplete = Fixture.Mgr.TryCancelReadRequest(ReadRequest, bAnyBlockCancelled);

		// Assert
		CHECK(bComplete);
		CHECK(bAnyBlockCancelled);
		for (FIoFileBlockRequest* FileBlockRequest : { &FileBlockA, &FileBlockB })
		{
			CHECK(FileBlockRequest->ErrorCode == EIoErrorCode::Cancelled);
			CHECK(Fixture.Mgr.GetFileBlockRequest(FileBlockRequest->BlockKey) == nullptr);
			REQUIRE(FileBlockRequest->EncodedBlockRequests.Num() == 1);
			FIoEncodedBlockRequest* EncodedBlockRequest = FileBlockRequest->EncodedBlockRequests[0];
			CHECK(EncodedBlockRequest->ErrorCode == EIoErrorCode::Cancelled);
			REQUIRE(EncodedBlockRequest->ScatterTargets.Num() == 1);
			CHECK(EncodedBlockRequest->ScatterTargets[0].SizeInBlock == 0);
		}
	}

	SECTION("TryCancelReadRequestRemovesEncodedBlockLookup")
	{
		// Arrange
		FRequestMgrFixture		Fixture;
		FIoPlatformReadRequest&	ReadRequest = Fixture.CreateScatterGather();
		FIoFileBlockRequest&	FileBlockRequest = Fixture.AddBlock(ReadRequest, 0, 10);
		ReadRequest.RemainingBlocks = 1;
		bool bAnyBlockCancelled = false;

		// Act
		Fixture.Mgr.TryCancelReadRequest(ReadRequest, bAnyBlockCancelled);

		// Assert
		// A new request reading the same block must not be attached to the cancelled encoded block
		bool bCreated = false;
		FIoEncodedBlockRequest& EncodedBlockRequest = Fixture.GetOrCreateEncodedBlock(FileBlockRequest.BlockKey, bCreated);
		CHECK(bCreated);
		CHECK(&EncodedBlockRequest != FileBlockRequest.EncodedBlockRequests[0]);
		CHECK(EncodedBlockRequest.ErrorCode != EIoErrorCode::Cancelled);
	}

	SECTION("TryCancelReadRequestWithSharedBlock")
	{
		// Arrange
		FRequestMgrFixture		Fixture;
		FIoPlatformReadRequest&	ReadRequestA = Fixture.CreateScatterGather();
		FIoPlatformReadRequest&	ReadRequestB = Fixture.CreateScatterGather();
		FIoFileBlockRequest&	Shared = Fixture.AddBlock(ReadRequestA, 0, 10);
		Fixture.AddBlock(ReadRequestB, 0, 20);
		FIoFileBlockRequest&	Exclusive = Fixture.AddBlock(ReadRequestA, 1, 30);
		ReadRequestA.RemainingBlocks = 2;
		bool bAnyBlockCancelled = false;

		// Act
		const bool bComplete = Fixture.Mgr.TryCancelReadRequest(ReadRequestA, bAnyBlockCancelled);

		// Assert
		CHECK(bComplete);
		CHECK(bAnyBlockCancelled);

		// The block that is also needed by the other read request must be kept, but the cancelled request must not be scattered to
		CHECK(Shared.ErrorCode != EIoErrorCode::Cancelled);
		CHECK(Fixture.Mgr.GetFileBlockRequest(Shared.BlockKey) == &Shared);
		REQUIRE(Shared.EncodedBlockRequests.Num() == 1);
		const FIoEncodedBlockRequest::FScatterTargets& Targets = Shared.EncodedBlockRequests[0]->ScatterTargets;
		REQUIRE(Targets.Num() == 2);
		CHECK(Targets[0].Request == &ReadRequestA);
		CHECK(Targets[0].SizeInBlock == 0);
		CHECK(Targets[1].Request == &ReadRequestB);
		CHECK(Targets[1].SizeInBlock == 20);
		CHECK(Shared.EncodedBlockRequests[0]->ErrorCode != EIoErrorCode::Cancelled);

		CHECK(Exclusive.ErrorCode == EIoErrorCode::Cancelled);
		CHECK(Fixture.Mgr.GetFileBlockRequest(Exclusive.BlockKey) == nullptr);
	}

	SECTION("TryCancelReadRequestAfterFileBlockReadStarted")
	{
		// Arrange
		FRequestMgrFixture		Fixture;
		FIoPlatformReadRequest&	ReadRequest = Fixture.CreateScatterGather();
		FIoFileBlockRequest&	FileBlockRequest = Fixture.AddBlock(ReadRequest, 0, 10);
		ReadRequest.RemainingBlocks				= 1;
		ReadRequest.bAnyFileBlockReadStarted	= true;
		bool bAnyBlockCancelled = false;

		// Act
		const bool bComplete = Fixture.Mgr.TryCancelReadRequest(ReadRequest, bAnyBlockCancelled);

		// Assert
		// The request must complete through the regular path but its queued blocks can still be cancelled
		CHECK_FALSE(bComplete);
		CHECK(bAnyBlockCancelled);
		CHECK(FileBlockRequest.ErrorCode == EIoErrorCode::Cancelled);
	}

	SECTION("TryCancelReadRequestWithDequeuedFileBlock")
	{
		// Arrange
		FRequestMgrFixture		Fixture;
		FIoPlatformReadRequest&	ReadRequest = Fixture.CreateScatterGather();
		FIoFileBlockRequest&	Queued = Fixture.AddBlock(ReadRequest, 0, 10);
		FIoFileBlockRequest&	Dequeued = Fixture.AddBlock(ReadRequest, 1, 10);
		Dequeued.QueueStatus = FIoFileBlockRequest::EQueueStatus::Dequeued;
		ReadRequest.RemainingBlocks = 2;
		bool bAnyBlockCancelled = false;

		// Act
		const bool bComplete = Fixture.Mgr.TryCancelReadRequest(ReadRequest, bAnyBlockCancelled);

		// Assert
		CHECK_FALSE(bComplete);
		CHECK(bAnyBlockCancelled);
		CHECK(Queued.ErrorCode == EIoErrorCode::Cancelled);
		CHECK(Dequeued.ErrorCode != EIoErrorCode::Cancelled);
		CHECK(Fixture.Mgr.GetFileBlockRequest(Dequeued.BlockKey) == &Dequeued);
	}

	SECTION("TryCancelReadRequestWithMissingFileBlock")
	{
		// Arrange
		FRequestMgrFixture		Fixture;
		FIoPlatformReadRequest&	ReadRequest = Fixture.CreateScatterGather();
		Fixture.Mgr.AddFileBlockRequest(ReadRequest, FIoBlockKey(1, 0));
		ReadRequest.RemainingBlocks = 1;
		bool bAnyBlockCancelled = true;

		// Act
		const bool bComplete = Fixture.Mgr.TryCancelReadRequest(ReadRequest, bAnyBlockCancelled);

		// Assert
		CHECK_FALSE(bComplete);
		CHECK_FALSE(bAnyBlockCancelled);
	}

	SECTION("TryCancelAllReadRequests")
	{
		// Arrange
		FRequestMgrFixture		Fixture;
		FIoPlatformReadRequest&	ReadRequest = Fixture.CreateScatterGather();
		FIoFileHandle			FileA(1);
		FIoFileHandle			FileB(2);
		FIoFileBlockRequest&	BlockA = Fixture.AddBlock(ReadRequest, 0, 10);
		FIoFileBlockRequest&	BlockB = Fixture.AddBlock(ReadRequest, 1, 10);
		FIoFileBlockRequest&	BlockADequeued = Fixture.AddBlock(ReadRequest, 2, 10);
		BlockA.FileHandle			= FileA;
		BlockB.FileHandle			= FileB;
		BlockADequeued.FileHandle	= FileA;
		BlockADequeued.QueueStatus	= FIoFileBlockRequest::EQueueStatus::Dequeued;

		// Act
		const bool bCancelled = Fixture.Mgr.TryCancelAllReadRequests(FileA);

		// Assert
		CHECK(bCancelled);
		CHECK(BlockA.ErrorCode == EIoErrorCode::Cancelled);
		CHECK(Fixture.Mgr.GetFileBlockRequest(BlockA.BlockKey) == nullptr);
		REQUIRE(BlockA.EncodedBlockRequests.Num() == 1);
		CHECK(BlockA.EncodedBlockRequests[0]->ErrorCode == EIoErrorCode::Cancelled);
		CHECK(BlockA.EncodedBlockRequests[0]->ScatterTargets[0].SizeInBlock == 0);

		// Other files and blocks that are already being read are left alone
		CHECK(BlockB.ErrorCode != EIoErrorCode::Cancelled);
		CHECK(Fixture.Mgr.GetFileBlockRequest(BlockB.BlockKey) == &BlockB);
		CHECK(BlockB.EncodedBlockRequests[0]->ScatterTargets[0].SizeInBlock == 10);
		CHECK(BlockADequeued.ErrorCode != EIoErrorCode::Cancelled);
		CHECK(Fixture.Mgr.GetFileBlockRequest(BlockADequeued.BlockKey) == &BlockADequeued);

		// Nothing left to cancel for the file
		CHECK_FALSE(Fixture.Mgr.TryCancelAllReadRequests(FileA));
	}

	SECTION("TryCancelAllReadRequestsAcrossReadRequests")
	{
		// Arrange
		FRequestMgrFixture		Fixture;
		FIoPlatformReadRequest&	ReadRequestA = Fixture.CreateScatterGather(1);
		FIoPlatformReadRequest&	ReadRequestB = Fixture.CreateScatterGather(2);
		FIoFileHandle			File(1);
		FIoFileBlockRequest&	BlockA = Fixture.AddBlock(ReadRequestA, 0, 10);
		FIoFileBlockRequest&	BlockB = Fixture.AddBlock(ReadRequestB, 0, 10);
		BlockA.FileHandle = File;
		BlockB.FileHandle = File;

		// Act
		const bool bCancelled = Fixture.Mgr.TryCancelAllReadRequests(File);

		// Assert
		CHECK(bCancelled);
		CHECK(BlockA.ErrorCode == EIoErrorCode::Cancelled);
		CHECK(BlockB.ErrorCode == EIoErrorCode::Cancelled);
	}

	SECTION("TryCancelAllReadRequestsUnknownFile")
	{
		// Arrange
		FRequestMgrFixture		Fixture;
		FIoPlatformReadRequest&	ReadRequest = Fixture.CreateScatterGather();
		FIoFileBlockRequest&	FileBlockRequest = Fixture.AddBlock(ReadRequest, 0, 10);
		FileBlockRequest.FileHandle = FIoFileHandle(1);

		// Act & Assert
		CHECK_FALSE(Fixture.Mgr.TryCancelAllReadRequests(FIoFileHandle(2)));
		CHECK(FileBlockRequest.ErrorCode != EIoErrorCode::Cancelled);
	}

	SECTION("TryCancelAllReadRequestsEmpty")
	{
		// Arrange
		FRequestMgrFixture Fixture;

		// Act & Assert
		CHECK_FALSE(Fixture.Mgr.TryCancelAllReadRequests(FIoFileHandle(1)));
	}

	SECTION("LockUnlock")
	{
		// Arrange
		FRequestMgrFixture Fixture;

		// Act
		Fixture.Mgr.Lock();
		FIoPlatformReadRequest& ReadRequest = Fixture.CreateScatterGather();
		Fixture.Mgr.Unlock();

		// Assert
		// The lock must be reusable after being released
		Fixture.Mgr.Lock();
		CHECK(ReadRequest.RefCount == 1);
		Fixture.Mgr.Unlock();
	}
}

} // namespace UE

#endif // WITH_LOW_LEVEL_TESTS
