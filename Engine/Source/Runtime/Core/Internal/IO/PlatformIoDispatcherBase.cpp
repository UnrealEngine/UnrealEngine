// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PlatformIoDispatcherBase.h"

#include "Algo/BinarySearch.h"
#include "Algo/Heapify.h"
#include "Algo/HeapPop.h"
#include "Algo/HeapPush.h"
#include "Algo/IsSorted.h"
#include "Async/UniqueLock.h"
#include "HAL/Event.h"
#include "HAL/LowLevelMemTracker.h"
#include "HAL/PlatformFile.h"
#include "HAL/PlatformProcess.h"
#include "IO/IoChunkEncoding.h"
#include "IO/IoElasticBlockCache.h"
#include "IO/IoStatus.h"
#include "IO/IoDispatcherConfig.h"
#include "IO/PlatformIoDispatcher.h"
#include "Math/NumericLimits.h"
#include "Misc/AES.h"
#include "Templates/Dereference.h"

#include <atomic>

namespace UE
{

////////////////////////////////////////////////////////////////////////////////
template<typename... Args>
bool IsIoErrorAnyOf(EIoErrorCode ErrorCode, Args... Expected)
{
	return ((ErrorCode == Expected) || ...);
}

////////////////////////////////////////////////////////////////////////////////
uint32 FIoFileBlockRequest::NextSeqNo = 0;

////////////////////////////////////////////////////////////////////////////////
FIoQueue::FIoQueue(FPlatformIoDispatcherStats& InStats)
	: Stats(InStats)
{
}

void FIoQueue::Enqueue(FIoFileBlockRequestList&& FileBlockRequests)
{
	while (FIoFileBlockRequest* Request = FileBlockRequests.PopHead())
	{
		check(Request->QueueStatus == FIoFileBlockRequest::EQueueStatus::None);
		Request->QueueStatus = FIoFileBlockRequest::EQueueStatus::Enqueued;
		if (bSortByOffset)
		{
			AddToPrioQueue(*Request);
		}
		else
		{
			Heap.Add(Request);
			Algo::HeapPushBy(Heap, UE::Dereference, SeqNoLess);
		}

		Stats.OnFileBlockRequestEnqueued(*Request);
	}
}

FIoFileBlockRequest* FIoQueue::Dequeue()
{
	const bool bDequeue = true;
	FIoFileBlockRequest* Request = GetCancelled(bDequeue);
	if (Request == nullptr)
	{
		if (bSortByOffset)
		{
			Request = GetByOffset(bDequeue);
		}
		else if (Heap.IsEmpty() == false)
		{
			Algo::HeapPopBy(Heap, UE::Dereference, SeqNoLess);
			Request = Heap.Pop(EAllowShrinking::No);
		}
	}

	if (Request != nullptr)
	{
		Request->QueueStatus = FIoFileBlockRequest::EQueueStatus::Dequeued;
		Stats.OnFileBlockRequestDequeued(*Request);
	}

	return Request;
}

FIoFileBlockRequest* FIoQueue::Peek()
{
	const bool bDequeue = false;
	FIoFileBlockRequest* Request = GetCancelled(bDequeue);
	if (Request == nullptr)
	{
		if (bSortByOffset)
		{
			Request = GetByOffset(bDequeue);
		}
		else if (Heap.IsEmpty() == false)
		{
			Request = Heap[0];
		}
	}

	return Request;
}

void FIoQueue::Reprioritize()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(RequestQueueUpdateOrder);

	if (bSortByOffset)
	{
		TArray<FIoFileBlockRequest*> RequestsToReprioritize;
		for (FPrioQueue& PrioQueue : PrioQueues)
		{
			PrioQueue.PeekIndex = INDEX_NONE;

			for (int32 RequestIdx = PrioQueue.ByOffset.Num() - 1; RequestIdx >= 0; --RequestIdx)
			{
				FIoFileBlockRequest* Request = PrioQueue.ByOffset[RequestIdx];
				if (Request->Priority != PrioQueue.Priority)
				{
					RequestsToReprioritize.Add(Request);
					PrioQueue.ByOffset.RemoveAt(RequestIdx, EAllowShrinking::No);
					PrioQueue.BySequence.Remove(Request);
				}
			}
		}

		PrioQueues.RemoveAll([](FPrioQueue& PrioQueue) { return PrioQueue.ByOffset.IsEmpty(); });

		for (FIoFileBlockRequest* Request : RequestsToReprioritize)
		{
			AddToPrioQueue(*Request);
		}
	}
	else if (Heap.IsEmpty() == false)
	{
		Algo::HeapifyBy(Heap, UE::Dereference, SeqNoLess);
	}
}

void FIoQueue::AddToPrioQueue(FIoFileBlockRequest& Request)
{
	const int32 QueueIndex = Algo::LowerBoundBy(PrioQueues, Request.Priority, QueueToPriority, TLess<int32>());
	if (!PrioQueues.IsValidIndex(QueueIndex) || PrioQueues[QueueIndex].Priority != Request.Priority)
	{
		PrioQueues.Insert(FPrioQueue(Request.Priority), QueueIndex);
	}

	check(PrioQueues.IsValidIndex(QueueIndex));
	check(Algo::IsSortedBy(PrioQueues, QueueToPriority, TLess<int32>()));
	FPrioQueue& PrioQueue	= PrioQueues[QueueIndex];
	const int32 Idx			= Algo::UpperBoundBy(PrioQueue.ByOffset, ToFileOffset(&Request), ToFileOffset, FileOffsetLess);

	check(PrioQueue.Priority == Request.Priority);
	PrioQueue.ByOffset.Insert(&Request, Idx);
	PrioQueue.BySequence.AddTail(&Request);
	PrioQueue.PeekIndex = INDEX_NONE;
}

FIoFileBlockRequest* FIoQueue::GetByOffset(bool bDequeue)
{
	FIoFileBlockRequest* Request = nullptr;
	if (!PrioQueues.IsEmpty()) 
	{
		FPrioQueue& PrioQueue	= PrioQueues.Last();
		Request					= GetByOffset(PrioQueue, bDequeue);

		if (PrioQueue.ByOffset.IsEmpty())
		{
			PrioQueues.Pop();
		}
	}

	return Request;
}

FIoFileBlockRequest* FIoQueue::GetByOffset(FPrioQueue& PrioQueue, bool bDequeue)
{
	check(!PrioQueue.ByOffset.IsEmpty() && !PrioQueue.BySequence.IsEmpty());

	int32 RequestIndex = INDEX_NONE;
	if (PrioQueue.PeekIndex != INDEX_NONE)
	{
		RequestIndex = PrioQueue.PeekIndex;
	}
	else 
	{
		bool bHeadRequestTooOld = false;
		if (GIoDispatcherRequestLatencyCircuitBreakerMS > 0)
		{
			// If our oldest request has been unserviced for too long, grab that instead of the next sequential read
			const uint64 ThresholdCycles = FPlatformTime::SecondsToCycles64(GIoDispatcherRequestLatencyCircuitBreakerMS / 1000.0);
			bHeadRequestTooOld = (FPlatformTime::Cycles64() - PrioQueue.BySequence.PeekHead()->TimeCreated) >= ThresholdCycles;
		}

		const bool bChooseByOffset = 
				LastFileOffset.FileHandle.IsValid()
			&&	!bHeadRequestTooOld 
			&&  (GIoDispatcherMaintainSortingOnPriorityChange || LastFileOffset.Priority == PrioQueue.Priority);
		if (bChooseByOffset)
		{
			RequestIndex = Algo::LowerBoundBy(PrioQueue.ByOffset, LastFileOffset, ToFileOffset, FileOffsetLess);
			if (PrioQueue.ByOffset.IsValidIndex(RequestIndex)) 
			{
				if (PrioQueue.ByOffset[RequestIndex]->FileHandle.Value() != LastFileOffset.FileHandle.Value())
				{
					// Changing file handle so switch back to the oldest outstanding request 
					RequestIndex = INDEX_NONE;
				}
			}
		}

		if (PrioQueue.ByOffset.IsValidIndex(RequestIndex) == false)
		{
			RequestIndex = PrioQueue.ByOffset.Find(PrioQueue.BySequence.PeekHead());
			check(PrioQueue.ByOffset[RequestIndex] == PrioQueue.BySequence.PeekHead());
		}
	}

	check(PrioQueue.ByOffset.IsValidIndex(RequestIndex));
	FIoFileBlockRequest* Request = PrioQueue.ByOffset[RequestIndex];
	if (bDequeue)
	{
		PrioQueue.ByOffset.RemoveAt(RequestIndex, EAllowShrinking::No);
		PrioQueue.BySequence.Remove(Request);
		PrioQueue.PeekIndex = INDEX_NONE;
		LastFileOffset		= ToFileOffset(Request);
	}
	else
	{
		PrioQueue.PeekIndex = RequestIndex;
	}

	return Request;
}

FIoFileBlockRequest* FIoQueue::GetCancelled(bool bDequeue)
{
	if (bReprioritizeCancelled)
	{
		bReprioritizeCancelled = false;
		TRACE_CPUPROFILER_EVENT_SCOPE(RequestQueueRemoveCancelled);
		if (bSortByOffset)
		{
			for (FPrioQueue& PrioQueue : PrioQueues)
			{
				PrioQueue.PeekIndex = INDEX_NONE;
				for (int32 RequestIdx = PrioQueue.ByOffset.Num() - 1; RequestIdx >= 0; --RequestIdx)
				{
					FIoFileBlockRequest* Request = PrioQueue.ByOffset[RequestIdx];
					if (Request->ErrorCode == EIoErrorCode::Cancelled)
					{
						CancelledHeap.Add(Request);
						Algo::HeapPushBy(CancelledHeap, UE::Dereference, SeqNoLess);
						PrioQueue.ByOffset.RemoveAt(RequestIdx, EAllowShrinking::No);
						PrioQueue.BySequence.Remove(Request);
					}
				}
			}

			PrioQueues.RemoveAll([](FPrioQueue& PrioQueue) { return PrioQueue.ByOffset.IsEmpty(); });
		}
		else
		{
			for (int32 Idx = Heap.Num() - 1; Idx >= 0; --Idx)
			{
				FIoFileBlockRequest* Request = Heap[Idx];
				if (Request->ErrorCode == EIoErrorCode::Cancelled)
				{
					CancelledHeap.Add(Request);
					Algo::HeapPushBy(CancelledHeap, UE::Dereference, SeqNoLess);
					Heap.RemoveAt(Idx, EAllowShrinking::No);
				}
			}
			Algo::HeapifyBy(Heap, UE::Dereference, SeqNoLess);
		}
	}

	FIoFileBlockRequest* Cancelled = nullptr;
	if (CancelledHeap.IsEmpty() == false)
	{
		if (bDequeue)
		{
			Algo::HeapPopBy(CancelledHeap, UE::Dereference, SeqNoLess);
			Cancelled = CancelledHeap.Pop(EAllowShrinking::No);
		}
		else
		{
			Cancelled = CancelledHeap[0];
		}
	}

	return Cancelled;
}

////////////////////////////////////////////////////////////////////////////////
FIoFileBlockMemoryPool::FIoFileBlockMemoryPool(FPlatformIoDispatcherStats& InStats)
	: Stats(InStats)
{
}

void FIoFileBlockMemoryPool::Initialize(uint32 FileBlockSize, uint32 FilePoolSize, uint32 Alignment)
{
	check(FileBlockSize > 0 && FilePoolSize > 0);

	const uint32 Padding		= Alignment - sizeof(FMemoryBlock);
	const uint32 BlockCount		= FilePoolSize / FileBlockSize;
	const uint32 MemorySize		= FileBlockSize * BlockCount;

	BlockSize = FileBlockSize;
	BlockMemory.Reset(FMemory::Malloc(MemorySize, Alignment));
	MemoryBlocks.SetNum(BlockCount);

	uint8* Memory = reinterpret_cast<uint8*>(BlockMemory.Get());
	for (int32 Idx = 0; Idx < MemoryBlocks.Num(); ++Idx)
	{
		FMemoryBlock& Block = MemoryBlocks[Idx];
		Block.Next		= FreeBlock;
		Block.Memory	= Memory;
		Block.Index		= Idx;

		FreeBlock		= &Block;
		Memory			+= FileBlockSize;

		Stats.OnFileBlockMemoryFreed(BlockSize);
	}
}

void* FIoFileBlockMemoryPool::Alloc(FIoBufferHandle& OutHandle)
{
	TUniqueLock Lock(Mutex);

	if (FMemoryBlock* Block = FreeBlock)
	{
		check(Block->RefCount == 0);

		FreeBlock		= Block->Next;
		Block->Next		= nullptr;
		Block->RefCount = 1;
		OutHandle	= FIoBufferHandle(Block->Index);

		Stats.OnFileBlockMemoryAllocated(BlockSize);
		return Block->Memory;
	}

	OutHandle = FIoBufferHandle();
	return nullptr;
}

bool FIoFileBlockMemoryPool::Free(FIoBufferHandle& Handle)
{
	bool bFreed = false;
	TUniqueLock Lock(Mutex);

	if (Handle.IsValid() == false)
	{
		return bFreed;
	}

	FMemoryBlock& Block = MemoryBlocks[Handle.Value()];
	check(Block.Next == nullptr);
	check(Block.RefCount > 0);

	if (--Block.RefCount == 0)
	{
		Block.Next	= FreeBlock;
		FreeBlock	= &Block;
		bFreed		= true;

		Stats.OnFileBlockMemoryFreed(BlockSize);
	}

	Handle = FIoBufferHandle();
	return bFreed;
}

void FIoFileBlockMemoryPool::AddRef(FIoBufferHandle Handle)
{
	TUniqueLock Lock(Mutex);
	check(Handle.IsValid());
	FMemoryBlock& Block = MemoryBlocks[Handle.Value()];
	Block.RefCount++;
}

bool FIoFileBlockMemoryPool::HasFreeBlock()
{
	TUniqueLock Lock(Mutex);
	return FreeBlock != nullptr;
}

////////////////////////////////////////////////////////////////////////////////
FIoChunkBlockMemoryPool::FIoChunkBlockMemoryPool()
{
}

void FIoChunkBlockMemoryPool::Initialize(uint32 MaxBlockCount, uint32 DefaultBlockSize)
{
	MemoryBlocks.SetNum(MaxBlockCount);
	for (uint32 Idx = 0; Idx < MaxBlockCount; ++Idx)
	{
		FMemoryBlock& Block = MemoryBlocks[Idx];
		Block.Next			= FreeBlock;
		Block.Memory		= FMemory::Malloc(DefaultBlockSize);
		Block.Size			= DefaultBlockSize;
		Block.Index			= Idx;
		FreeBlock			= &Block;
	}
}

void* FIoChunkBlockMemoryPool::Alloc(uint32 BlockSize, FIoBufferHandle& OutHandle)
{
	if (FMemoryBlock* Block = FreeBlock)
	{
		FreeBlock	= Block->Next;
		Block->Next	= nullptr;

		if (Block->Size < BlockSize)
		{
			LLM_SCOPE_BYNAME(TEXT("FileSystem/FileIoStore"));
			Block->Memory	= FMemory::Realloc(Block->Memory, BlockSize);
			Block->Size		= BlockSize;
		}

		OutHandle = FIoBufferHandle(Block->Index);
		return Block->Memory;
	}

	OutHandle = FIoBufferHandle();
	return nullptr;
}

void* FIoChunkBlockMemoryPool::Realloc(FIoBufferHandle Handle, uint32 BlockSize)
{
	check(Handle.Value() < MemoryBlocks.Num());
	FMemoryBlock& Block = MemoryBlocks[Handle.Value()];

	if (Block.Size < BlockSize)
	{
		LLM_SCOPE_BYNAME(TEXT("FileSystem/FileIoStore"));
		Block.Memory	= FMemory::Realloc(Block.Memory, BlockSize);
		Block.Size		= BlockSize;
	}

	return Block.Memory;
}

void FIoChunkBlockMemoryPool::Free(FIoBufferHandle& Handle)
{
	if (Handle.IsValid() == false)
	{
		return;
	}

	check(Handle.Value() < MemoryBlocks.Num());
	FMemoryBlock& Block = MemoryBlocks[Handle.Value()];
	Block.Next			= FreeBlock;
	FreeBlock			= &Block;

	Handle = FIoBufferHandle();
}

////////////////////////////////////////////////////////////////////////////////
FIoFileBlockCache::FIoFileBlockCache(FPlatformIoDispatcherStats& InStats)
	: Stats(InStats)
{
}

FIoFileBlockCache::~FIoFileBlockCache()
{
}

void FIoFileBlockCache::Initialize(uint64 InCacheBlockSize, uint64 InCacheSize)
{
	CacheBlockSize					= InCacheBlockSize;

#if PLATFORM_SUPPORTS_ELASTIC_IO_CACHE
	if (FIoElasticBlockCache::Get().Initialize(InCacheBlockSize).IsOk())
	{
		return;
	}
#endif

	const uint64 CacheBlockCount	= InCacheSize / InCacheBlockSize;
	if (CacheBlockCount > 0)
	{
		const uint64 TotalCacheSize	= CacheBlockCount * InCacheBlockSize;
		CacheMemory					= MakeUnique<uint8[]>(TotalCacheSize);

		FCachedBlock* Prev	= &CacheLruHead;
		for (uint64 CacheBlockIndex = 0; CacheBlockIndex < CacheBlockCount; ++CacheBlockIndex)
		{
			FCachedBlock* CachedBlock	= new FCachedBlock();
			CachedBlock->Key			= uint64(-1);
			CachedBlock->Buffer			= CacheMemory.Get() + CacheBlockIndex * InCacheBlockSize;
			Prev->LruNext				= CachedBlock;
			CachedBlock->LruPrev		= Prev;
			Prev						= CachedBlock;
		}
		Prev->LruNext			= &CacheLruTail;
		CacheLruTail.LruPrev	= Prev;
	}
}

bool FIoFileBlockCache::Get(FIoFileBlockRequest& FileBlockRequest)
{
#if PLATFORM_SUPPORTS_ELASTIC_IO_CACHE
	if (FIoElasticBlockCache::Get().IsValid())
	{
		check(FileBlockRequest.BlockKey.IsValid());
		check(FileBlockRequest.Buffer);
		if (FIoElasticBlockCache::Get().Read(FileBlockRequest.BlockKey.GetHash(), reinterpret_cast<uint8*>(FileBlockRequest.Buffer)))
		{
			Stats.OnFileBlockCacheHit(CacheBlockSize);
			return true;
		}
		Stats.OnFileBlockCacheMiss(CacheBlockSize);
		return false;
	}
#endif

	if (CacheMemory == nullptr)
	{
		return false;
	}

	check(FileBlockRequest.BlockKey.IsValid());
	check(FileBlockRequest.BufferHandle.IsValid());

	FCachedBlock* CachedBlock = CachedBlocks.FindRef(FileBlockRequest.BlockKey.GetHash());
	if (CachedBlock == nullptr)
	{
		Stats.OnFileBlockCacheMiss(CacheBlockSize);
		return false;
	}
	
	CachedBlock->LruPrev->LruNext = CachedBlock->LruNext;
	CachedBlock->LruNext->LruPrev = CachedBlock->LruPrev;

	CachedBlock->LruPrev = &CacheLruHead;
	CachedBlock->LruNext = CacheLruHead.LruNext;

	CachedBlock->LruPrev->LruNext = CachedBlock;
	CachedBlock->LruNext->LruPrev = CachedBlock;

	check(CachedBlock->Buffer);
	Stats.OnFileBlockCacheHit(CacheBlockSize);
	FMemory::Memcpy(FileBlockRequest.Buffer, CachedBlock->Buffer, CacheBlockSize);

	return true;
}

void FIoFileBlockCache::Put(FIoFileBlockRequest& FileBlockRequest)
{
	const bool bIsRetainableBlock = GIoDispatcherCacheFullyUsedBlocks != 0 || FileBlockRequest.BytesUsed < FileBlockRequest.Size;

#if PLATFORM_SUPPORTS_ELASTIC_IO_CACHE
	if (FIoElasticBlockCache::Get().IsValid())
	{
		if (bIsRetainableBlock)
		{
			check(FileBlockRequest.Buffer);
			if (FIoElasticBlockCache::Get().Write(FileBlockRequest.BlockKey.GetHash(), reinterpret_cast<const uint8*>(FileBlockRequest.Buffer)))
			{
				Stats.OnFileBlockCacheStore(CacheBlockSize);
			}
		}
		return;
	}
#endif

	bool bIsCacheableBlock = CacheMemory != nullptr && bIsRetainableBlock;
	if (!bIsCacheableBlock)
	{
		return;
	}
	check(FileBlockRequest.BufferHandle.IsValid());
	FCachedBlock* BlockToReplace = CacheLruTail.LruPrev;
	if (BlockToReplace == &CacheLruHead)
	{
		return;
	}
	check(BlockToReplace);
	CachedBlocks.Remove(BlockToReplace->Key);
	BlockToReplace->Key = FileBlockRequest.BlockKey.GetHash(); 

	BlockToReplace->LruPrev->LruNext = BlockToReplace->LruNext;
	BlockToReplace->LruNext->LruPrev = BlockToReplace->LruPrev;

	BlockToReplace->LruPrev = &CacheLruHead;
	BlockToReplace->LruNext = CacheLruHead.LruNext;

	BlockToReplace->LruPrev->LruNext = BlockToReplace;
	BlockToReplace->LruNext->LruPrev = BlockToReplace;

	check(BlockToReplace->Buffer);
	FMemory::Memcpy(BlockToReplace->Buffer, FileBlockRequest.Buffer, CacheBlockSize);
	CachedBlocks.Add(BlockToReplace->Key, BlockToReplace);
	Stats.OnFileBlockCacheStore(CacheBlockSize);
}

////////////////////////////////////////////////////////////////////////////////
FPlatformIoDispatcherRequestMgr::FPlatformIoDispatcherRequestMgr()
{
}

FIoPlatformReadRequest& FPlatformIoDispatcherRequestMgr::CreateScatterGatherRequest(
	FIoFileReadRequestCompleted&& OnCompleted,
	FIoBuffer& Dst,
	uint64 DstSize,
	void* UserData,
	uint32 FileId,
	FInheritedContextBase* OriginContext)
{
	FIoPlatformReadRequest* ReadRequest = ReadRequestAllocator.Construct(
		MoveTemp(OnCompleted),
		Dst,
		DstSize,
		UserData,
		FileId,
		FIoPlatformReadRequest::EType::ScatterGather,
		OriginContext);

	return *ReadRequest;
}

FIoPlatformReadRequest& FPlatformIoDispatcherRequestMgr::CreateDirectReadRequest(
	FIoFileReadRequestCompleted&& OnCompleted,
	FIoBuffer& Dst,
	uint64 DstSize,
	void* UserData,
	uint32 FileId,
	FInheritedContextBase* OriginContext)
{
	FIoPlatformReadRequest* ReadRequest = ReadRequestAllocator.Construct(
		MoveTemp(OnCompleted),
		Dst,
		DstSize,
		UserData,
		FileId,
		FIoPlatformReadRequest::EType::DirectRead,
		OriginContext);

	return *ReadRequest;
}

bool FPlatformIoDispatcherRequestMgr::TryCancelReadRequest(FIoPlatformReadRequest& ReadRequest, bool& bAnyBlockCancelled)
{
	bAnyBlockCancelled			= false;
	bool bCompleteReadRequest	= false;

	if (ReadRequest.RemainingBlocks.load(std::memory_order_seq_cst) == 0)
	{
		return bCompleteReadRequest;
	}

	// File block keys can be reused once a file block has completed, so the lookup below can't tell if data for this request is
	// already being decoded. Once any file block read has started the request must complete through the regular path.
	bCompleteReadRequest = ReadRequest.bAnyFileBlockReadStarted == false;
	for (FIoFileBlockLink* Link = &ReadRequest.FileBlockLink; Link != nullptr; Link = Link->NextLink)
	{
		check(Link->FileBlockCount > 0);
		for (uint32 Idx = 0; Idx < Link->FileBlockCount; ++Idx)
		{
			// The file block request is removed and destroyed after reading from the filesystem is completed
			const FIoBlockKey FileBlockKey			= FIoBlockKey(ReadRequest.FileId, Link->FileBlockIds[Idx]);
			FIoFileBlockRequest* FileBlockRequest	= FileBlockLookup.FindRef(FileBlockKey);
			if (FileBlockRequest == nullptr || FileBlockRequest->QueueStatus == FIoFileBlockRequest::EQueueStatus::Dequeued)
			{
				// Only cancel the read request if all file blocks can be found
				bCompleteReadRequest = false;
				continue;
			}

			// Cancel the file block request if all encoded block requests has been cancelled
			bool bCancelFileBlock = true;
			for (FIoEncodedBlockRequest* EncodedBlockRequest : FileBlockRequest->EncodedBlockRequests)
			{
				bool bCancelEncodedBlock = true;
				for (FIoEncodedBlockRequest::FScatterTarget& ScatterTarget : EncodedBlockRequest->ScatterTargets)
				{
					if (ScatterTarget.Request == &ReadRequest)
					{
						ScatterTarget.SizeInBlock = 0;
					}
					else if (ScatterTarget.SizeInBlock > 0)
					{
						bCancelEncodedBlock = false;
						bCancelFileBlock	= false;
					}
				}
				if (bCancelEncodedBlock)
				{
					IO_DEBUGLOGF("EncodedBlockRequest: Cancelled EncodedBlock=%p, BlockId=%u, Request=%p",
						EncodedBlockRequest, EncodedBlockRequest->BlockKey.GetBlockId(), &ReadRequest);
					EncodedBlockRequest->ErrorCode = EIoErrorCode::Cancelled;
					EncodedBlockLookup.Remove(EncodedBlockRequest->BlockKey);
				}
			}

			if (bCancelFileBlock)
			{
				IO_DEBUGLOGF("FileBlockRequest: Cancelled FileBlock=%p, BlockId=%u, Request=%p",
					FileBlockRequest, FileBlockRequest->BlockKey.GetBlockId(), &ReadRequest);
				FileBlockRequest->ErrorCode = EIoErrorCode::Cancelled;
				FileBlockLookup.Remove(FileBlockRequest->BlockKey);
				bAnyBlockCancelled = true;
			}
		}
	}

	return bCompleteReadRequest;
}

bool FPlatformIoDispatcherRequestMgr::TryCancelAllReadRequests(FIoFileHandle FileHandle)
{
	// Assumes file queue lock
	TArray<FIoFileBlockRequest*> BlocksToCancel;
	for (TTuple<FIoBlockKey, FIoFileBlockRequest*>& Kv : FileBlockLookup)
	{
		FIoFileBlockRequest* FileBlockRequest = Kv.Value;
		if (FileBlockRequest->FileHandle == FileHandle && FileBlockRequest->QueueStatus == FIoFileBlockRequest::EQueueStatus::Enqueued)
		{
			BlocksToCancel.Add(FileBlockRequest);
		}
	}
	
	for (FIoFileBlockRequest* FileBlockRequest : BlocksToCancel)
	{
		for (FIoEncodedBlockRequest* EncodedBlockRequest : FileBlockRequest->EncodedBlockRequests)
		{
			for (FIoEncodedBlockRequest::FScatterTarget& ScatterTarget : EncodedBlockRequest->ScatterTargets)
			{
				ScatterTarget.SizeInBlock = 0;
			}

			IO_DEBUGLOGF("EncodedBlockRequest: Cancelled (all) EncodedBlock=%p, BlockId=%u",
				EncodedBlockRequest, EncodedBlockRequest->BlockKey.GetBlockId());
			EncodedBlockRequest->ErrorCode = EIoErrorCode::Cancelled;
			EncodedBlockLookup.Remove(EncodedBlockRequest->BlockKey);
		}

		IO_DEBUGLOGF("FileBlockRequest: Cancelled (all) FileBlock=%p, BlockId=%u",
			FileBlockRequest, FileBlockRequest->BlockKey.GetBlockId());
		FileBlockRequest->ErrorCode = EIoErrorCode::Cancelled;
		FileBlockLookup.Remove(FileBlockRequest->BlockKey);
	}

	return BlocksToCancel.IsEmpty() == false;
}

void FPlatformIoDispatcherRequestMgr::Destroy(FIoPlatformReadRequest& ReadRequest)
{
	check(ReadRequest.RefCount > 0);
	if (--ReadRequest.RefCount == 0)
	{
		IO_DEBUGLOGF("ScatterGather: Destroy Request=%p", &ReadRequest);
		DestroyBlockLinkChain(ReadRequest.FileBlockLink);
		ReadRequestAllocator.Destroy(&ReadRequest);
	}
}

FIoFileBlockRequest& FPlatformIoDispatcherRequestMgr::GetOrCreateFileBlockRequest(FIoPlatformReadRequest& ReadRequest, FIoBlockKey BlockKey, bool& bCreated)
{
	check(BlockKey.IsValid());

	FIoFileBlockRequest* Request = FileBlockLookup.FindRef(BlockKey);
	bCreated = (Request == nullptr);
	if (bCreated)
	{
		Request = FileBlockAllocator.Construct();
		Request->BlockKey = BlockKey;
		FileBlockLookup.Add(BlockKey, Request);
	}

	AddToLink(ReadRequest.FileBlockLink, BlockKey);
	return *Request;
}

FIoFileBlockRequest& FPlatformIoDispatcherRequestMgr::CreateFileBlockRequest()
{
	return *FileBlockAllocator.Construct();
}

FIoFileBlockRequest* FPlatformIoDispatcherRequestMgr::GetFileBlockRequest(FIoBlockKey BlockKey)
{
	return FileBlockLookup.FindRef(BlockKey);
}

void FPlatformIoDispatcherRequestMgr::GetFileBlockRequests(FIoPlatformReadRequest& ReadRequest, FTempArray<FIoFileBlockRequest*>& OutRequests)
{
	for (FIoFileBlockLink* Link = &ReadRequest.FileBlockLink; Link != nullptr; Link = Link->NextLink)
	{
		check(Link->FileBlockCount > 0);
		for (uint32 Idx = 0; Idx < Link->FileBlockCount; ++Idx)
		{
			const FIoBlockKey FileBlockKey = FIoBlockKey(ReadRequest.FileId, Link->FileBlockIds[Idx]);
			if (FIoFileBlockRequest* FileBlockRequest = FileBlockLookup.FindRef(FileBlockKey))
			{
				OutRequests.Add(FileBlockRequest);
			}
		}
	}
}

void FPlatformIoDispatcherRequestMgr::AddFileBlockRequest(FIoPlatformReadRequest& ReadRequest, FIoFileBlockRequest& FileBlockRequest)
{
	AddToLink(ReadRequest.FileBlockLink, FileBlockRequest.BlockKey);
}

void FPlatformIoDispatcherRequestMgr::AddFileBlockRequest(FIoPlatformReadRequest& ReadRequest, FIoBlockKey FileBlockKey)
{
	AddToLink(ReadRequest.FileBlockLink, FileBlockKey);
}

FIoEncodedBlockRequest& FPlatformIoDispatcherRequestMgr::GetOrCreateEncodedBlockRequest(FIoBlockKey BlockKey, bool& bCreated)
{
	check(BlockKey.IsValid());
	if (FIoEncodedBlockRequest* Existing = EncodedBlockLookup.FindRef(BlockKey))
	{
		bCreated = false;
		return *Existing;
	}

	FIoEncodedBlockRequest* Request	= EncodedBlockAllocator.Construct();
	Request->BlockKey				= BlockKey;
	bCreated						= true;

	EncodedBlockLookup.Add(BlockKey, Request);
	return *Request;
}

FIoEncodedBlockRequest& FPlatformIoDispatcherRequestMgr::CreateEncodedBlockRequest()
{
	return *EncodedBlockAllocator.Construct();
}

void FPlatformIoDispatcherRequestMgr::Remove(FIoEncodedBlockRequest& Request)
{
	// Only remove non cancelled blocks
	if (Request.ErrorCode != EIoErrorCode::Cancelled)
	{
		EncodedBlockLookup.Remove(Request.BlockKey);
		if (EncodedBlockLookup.IsEmpty())
		{
			EncodedBlockLookup.Empty(128);
		}
	}
}

void FPlatformIoDispatcherRequestMgr::Destroy(FIoFileBlockRequest& Request)
{
	// Only remove non cancelled blocks
	if (Request.ErrorCode != EIoErrorCode::Cancelled)
	{
		FileBlockLookup.Remove(Request.BlockKey);
		if (FileBlockLookup.IsEmpty())
		{
			FileBlockLookup.Empty(128);
		}
	}
	IO_DEBUGLOGF("FileBlockRequest: Destroy FileBlock=%p, BlockId=%u", &Request, Request.BlockKey.GetBlockId());
	FileBlockAllocator.Destroy(&Request);
}

void FPlatformIoDispatcherRequestMgr::Destroy(FIoEncodedBlockRequest& Request)
{
	IO_DEBUGLOGF("EncodedBlockRequest: Destroy EncodedBlock=%p, BlockId=%u", &Request, Request.BlockKey.GetBlockId());
	if (Request.FileBlockCount > 1 && Request.EncodedData != nullptr)
	{
		FMemory::Free(Request.EncodedData);
	}
	EncodedBlockAllocator.Destroy(&Request);
}

void FPlatformIoDispatcherRequestMgr::DestroyBlockLinkChain(FIoFileBlockLink& LinkHead)
{
	FIoFileBlockLink* Link = LinkHead.NextLink;
	while (Link != nullptr)
	{
		FIoFileBlockLink* ToDestroy = Link;
		Link = Link->NextLink;
		FileBlockLinkAllocator.Destroy(ToDestroy);
	}
}

void FPlatformIoDispatcherRequestMgr::AddToLink(FIoFileBlockLink& LinkHead, FIoBlockKey FileBlockKey)
{
	FIoFileBlockLink* Link = &LinkHead;

	for (;;)
	{
		for (uint32 Idx = 0; Idx < Link->FileBlockCount; ++Idx)
		{
			if (Link->FileBlockIds[Idx] == FileBlockKey.GetBlockId())
			{
				return;
			}
		}

		if (Link->FileBlockCount < FIoFileBlockLink::MaxFileCount)
		{
			check(Link->NextLink == nullptr);
			Link->FileBlockIds[Link->FileBlockCount++] = FileBlockKey.GetBlockId();
			return;
		}

		if (Link->NextLink == nullptr)
		{
			Link->NextLink = FileBlockLinkAllocator.Construct();
		}

		Link = Link->NextLink;
	}
}

////////////////////////////////////////////////////////////////////////////////
class FIoServiceThread final
	: public FRunnable
{
public:
	typedef bool(FPlatformIoDispatcherBase::* FThreadEntry)();

	FIoServiceThread(FPlatformIoDispatcherBase* InDispatcher, FThreadEntry InThreadEntry, const TCHAR* InName, EThreadPriority InPriority)
		: Dispatcher(InDispatcher)
		, ThreadEntry(InThreadEntry)
		, Thread(FRunnableThread::Create(this, InName, 0, InPriority))
	{ }

	virtual void	Stop() override	{ bStopRequested.store(true, std::memory_order_seq_cst); WakeUpEvent->Trigger(); }
	void			WakeUp() const	{ WakeUpEvent->Trigger(); }
	void			Join() const	{ Thread->WaitForCompletion(); }

private:
	virtual uint32	Run() override;

	FPlatformIoDispatcherBase*		Dispatcher;
	FThreadEntry					ThreadEntry;
	FEventRef						WakeUpEvent;
	std::atomic_bool				bStopRequested{false};
	TUniquePtr<FRunnableThread>		Thread;
};

////////////////////////////////////////////////////////////////////////////////
uint32 FIoServiceThread::Run() 
{
	for (;;)
	{
		while((Dispatcher->*ThreadEntry)())
		{ }

		if (bStopRequested.load(std::memory_order_relaxed))
		{
			break;
		}
		WakeUpEvent->Wait();
	}

	return 0;
}

////////////////////////////////////////////////////////////////////////////////
FPlatformIoDispatcherBase::FPlatformIoDispatcherBase(FPlatformIoDispatcherCreateParams&& Params)
	: FileBlockMemoryPool(Stats)
	, IoQueue(Stats)
	, FileBlockCache(Stats)
{
	bMultithreaded = Params.bMultithreaded;
}

FPlatformIoDispatcherBase::~FPlatformIoDispatcherBase()
{
	check(bStopRequested);
	check(Thread.IsValid() == false);
	if (SupportThread.IsValid())
	{
		SupportThread->Stop();
		SupportThread->Join();
	}
}

bool FPlatformIoDispatcherBase::Init()
{
	return true;
}

uint32 FPlatformIoDispatcherBase::Run()
{
	return OnIoThreadEntry();
}

void FPlatformIoDispatcherBase::Stop()
{
	bStopRequested = true;
	if (SupportThread.IsValid())
	{
		SupportThread->Stop();
	}
}

FIoStatus FPlatformIoDispatcherBase::Initialize()
{
	FIoStatus Status = OnInitialize();
	if (Status.IsOk() && bMultithreaded)
	{
		Thread.Reset(FRunnableThread::Create(this, TEXT("IoService #1"), 0, TPri_AboveNormal));
		SupportThread = MakeUnique<FIoServiceThread>(this, &FPlatformIoDispatcherBase::ProcessBlocks, TEXT("IoService #2"), TPri_BelowNormal);
	}

	return Status;
}

FIoFileReadRequest FPlatformIoDispatcherBase::ReadScatterGather(FIoScatterGatherRequestParams&& Params, FIoFileReadRequestCompleted&& OnCompleted)
{
	const FIoPlatformFileInfo FileInfo = GetPlatformFileInfo(Params.FileHandle);
	if (FileInfo.FileSize <= 0 || FileInfo.FileId == 0)
	{
		UE_LOGF(LogPlatformIoDispatcher, Warning, "Failed to create file read request, FileId=%u, FileSize=%lld",
			FileInfo.FileId, FileInfo.FileSize);

		//TODO: Return a valid request and invoke the callback asynchronously to get easier error handling?
		return FIoFileReadRequest();
	}

	FIoFileReadRequest		RequestHandle;
	FIoFileBlockRequestList CreatedFileBlockRequests;
	bool					bReprioritizeReadQueue = false;
	{
		TUniqueLock Lock(RequestMgr);

		check(FileInfo.FileId > 0);

		FIoPlatformReadRequest& ReadRequest = RequestMgr.CreateScatterGatherRequest(
			MoveTemp(OnCompleted),
			Params.Destination,
			Params.DestinationSize,
			Params.UserData,
			FileInfo.FileId,
			Params.InheritedContext);

		// The caller and the dispatcher has shared ownership of the read request
		++ReadRequest.RefCount;
		RequestHandle = FIoFileReadRequest(UPTRINT(&ReadRequest));

		IO_DEBUGLOGF("ScatterGather: Request=%p, FileId=%u, DstSize=%llu, Blocks=%d, Priority=%d, UserData=%p",
			&ReadRequest, FileInfo.FileId, Params.DestinationSize, Params.Params.Num(), Params.Priority, Params.UserData);

		for (FIoScatterGatherRequestParams::FScatterParams& ScatterParams : Params.Params)
		{
			const FIoBlockKey			EncodedBlockKey				= FIoBlockKey(FileInfo.FileId, ScatterParams.BlockIndex);
			bool						bEncodedBlockRequestCreated	= false;
			FIoEncodedBlockRequest&		BlockRequest				= RequestMgr.GetOrCreateEncodedBlockRequest(EncodedBlockKey, bEncodedBlockRequestCreated);

			// Scatter info from the encoded block to destination buffer
			BlockRequest.ScatterTargets.Add(FIoEncodedBlockRequest::FScatterTarget
			{
				.Request		= &ReadRequest,
				.OffsetInDst	= ScatterParams.DestinationOffset,
				.OffsetInBlock	= IntCastChecked<uint32>(ScatterParams.ScatterOffset),
				.SizeInBlock	= IntCastChecked<uint32>(ScatterParams.ScatterSize)
			});
			ReadRequest.RemainingBlocks.fetch_add(1, std::memory_order_relaxed);

			IO_DEBUGLOGF("ScatterGather: Scatter Request=%p, EncodedBlock=%p, BlockId=%u, Created=%d, OffsetInDst=%llu, OffsetInBlock=%u, SizeInBlock=%u",
				&ReadRequest, &BlockRequest, ScatterParams.BlockIndex, bEncodedBlockRequestCreated ? 1 : 0,
				ScatterParams.DestinationOffset, IntCastChecked<uint32>(ScatterParams.ScatterOffset), IntCastChecked<uint32>(ScatterParams.ScatterSize));

			// The encoded/compressed block size are always aligned to AES block size typically 16B
			const uint64 EncodedBlockFileSize	= Align(ScatterParams.BlockCompressedSize, FAES::AESBlockSize);
			const uint64 FirstFileBlockIndex	= ScatterParams.BlockFileOffset / FileBlockSize;
			const uint64 LastFileBlockIndex		= (ScatterParams.BlockFileOffset + EncodedBlockFileSize - 1) / FileBlockSize;
			check(FirstFileBlockIndex < MAX_uint32);
			check(LastFileBlockIndex < MAX_uint32);

			if (bEncodedBlockRequestCreated == false)
			{
				for (uint64 FileBlockIndex = FirstFileBlockIndex; FileBlockIndex <= LastFileBlockIndex; ++FileBlockIndex)
				{
					const FIoBlockKey FileBlockKey			= FIoBlockKey(FileInfo.FileId, IntCastChecked<uint32>(FileBlockIndex));
					FIoFileBlockRequest* FileBlockRequest	= RequestMgr.GetFileBlockRequest(FileBlockKey);

					if (FileBlockRequest != nullptr && Params.Priority > FileBlockRequest->Priority)
					{
						FileBlockRequest->Priority	= Params.Priority;
						bReprioritizeReadQueue 		= true;
					}
					RequestMgr.AddFileBlockRequest(ReadRequest, FileBlockKey);
				}

				continue;
			}

			BlockRequest.FileOffset				= ScatterParams.BlockFileOffset;
			BlockRequest.EncryptionKey			= ScatterParams.EncryptionKey;
			BlockRequest.BlockHash				= ScatterParams.BlockHash;
			BlockRequest.Cipher					= ScatterParams.Cipher;
			BlockRequest.BlockCompressedSize	= ScatterParams.BlockCompressedSize;
			BlockRequest.BlockUncompressedSize	= ScatterParams.BlockUncompressedSize; 
			BlockRequest.CompressionMethod		= ScatterParams.CompressionMethod;
			BlockRequest.HashFunction			= ScatterParams.HashFunction;

			IO_DEBUGLOGF("EncodedBlockRequest: Created EncodedBlock=%p, FileId=%u, BlockId=%u, FileOffset=%llu, CompressedSize=%u, UncompressedSize=%u, Compression=%ls",
				&BlockRequest, FileInfo.FileId, ScatterParams.BlockIndex, BlockRequest.FileOffset, BlockRequest.BlockCompressedSize,
				BlockRequest.BlockUncompressedSize, *ScatterParams.CompressionMethod.ToString());

			for (uint64 FileBlockIndex = FirstFileBlockIndex; FileBlockIndex <= LastFileBlockIndex; ++FileBlockIndex)
			{
				check(FileInfo.FileSize > 0);

				bool bFileBlockRequestCreated			= false;
				const FIoBlockKey FileBlockKey			= FIoBlockKey(FileInfo.FileId, IntCastChecked<uint32>(FileBlockIndex));
				FIoFileBlockRequest& FileBlockRequest	= RequestMgr.GetOrCreateFileBlockRequest(ReadRequest, FileBlockKey, bFileBlockRequestCreated);

				FileBlockRequest.EncodedBlockRequests.Add(&BlockRequest);

				if (bFileBlockRequestCreated)
				{
					const uint64 FileBlockOffset	= FileBlockIndex * FileBlockSize;
					const uint64 LocalFileBlockSize	= FMath::Min(FileBlockOffset + FileBlockSize, uint64(FileInfo.FileSize)) - FileBlockOffset;

					FileBlockRequest.FileHandle		= Params.FileHandle;
					FileBlockRequest.FileOffset		= FileBlockOffset;
					FileBlockRequest.FileSize		= FileInfo.FileSize;
					FileBlockRequest.Size			= LocalFileBlockSize;
					FileBlockRequest.Priority		= Params.Priority;

					IO_DEBUGLOGF("FileBlockRequest: Created FileBlock=%p, FileId=%u, BlockId=%u, FileOffset=%llu, Size=%llu, Priority=%d, Request=%p",
						&FileBlockRequest, FileInfo.FileId, IntCastChecked<uint32>(FileBlockIndex), FileBlockRequest.FileOffset,
						FileBlockRequest.Size, FileBlockRequest.Priority, &ReadRequest);

					CreatedFileBlockRequests.AddTail(&FileBlockRequest);
				}
				else if (Params.Priority > FileBlockRequest.Priority)
				{
					FileBlockRequest.Priority	= Params.Priority;
					bReprioritizeReadQueue		= true;
				}

				FileBlockRequest.BytesUsed += 
					uint32(FMath::Min(BlockRequest.FileOffset + Align(BlockRequest.BlockCompressedSize, FAES::AESBlockSize), FileBlockRequest.FileOffset + FileBlockRequest.FileSize) -
						   FMath::Max(BlockRequest.FileOffset, FileBlockRequest.FileOffset));

				check(BlockRequest.RemainingFileBlocks < MAX_uint8);
				check(BlockRequest.FileBlockCount < MAX_uint8);
				BlockRequest.RemainingFileBlocks++;
				BlockRequest.FileBlockCount++;
			}
		}
	}
	{
		TUniqueLock QueueLock(IoQueue);
		if (bReprioritizeReadQueue)
		{
			IoQueue.Reprioritize();
		}
		IoQueue.Enqueue(MoveTemp(CreatedFileBlockRequests));
	}
	OnWakeUp();

	return RequestHandle;
}

void FPlatformIoDispatcherBase::CancelRequest(FIoFileReadRequest Request)
{
	if (Request.IsValid() == false)
	{
		UE_LOGF(LogPlatformIoDispatcher, Warning, "Trying to cancel an invalid file read request");
		return;
	}

	FIoPlatformReadRequest& ReadRequest = *reinterpret_cast<FIoPlatformReadRequest*>(Request.Value());
	if (ReadRequest.RemainingBlocks.load(std::memory_order_relaxed) == 0)
	{
		IO_DEBUGLOGF("CancelRequest: Request=%p ignored, already completed", &ReadRequest);
		return;
	}

	EIoErrorCode Expected = EIoErrorCode::Ok;
	if (ReadRequest.ErrorCode.compare_exchange_strong(Expected, EIoErrorCode::Cancelled) == false)
	{
		IO_DEBUGLOGF("CancelRequest: Request=%p ignored, ErrorCode=%ls", &ReadRequest, GetIoErrorText(Expected));
		return;
	}

	FIoFileReadRequestCompleted OnCompleted; 
	{
		TUniqueLock MgrLock(RequestMgr);
		TUniqueLock QueueLock(IoQueue);

		bool bAnyBlockCancelled = false;
		const bool bCompleteReadRequest = RequestMgr.TryCancelReadRequest(ReadRequest, bAnyBlockCancelled);
		if (bCompleteReadRequest)
		{
			OnCompleted = MoveTemp(ReadRequest.OnCompleted);
		}
		IO_DEBUGLOGF("CancelRequest: Request=%p, CompleteImmediately=%d, AnyFileBlockCancelled=%d",
			&ReadRequest, bCompleteReadRequest ? 1 : 0, bAnyBlockCancelled ? 1 : 0);
		if (bAnyBlockCancelled)
		{
			IoQueue.ReprioritizeCancelled();
		}
	}

	if (OnCompleted)
	{
		IO_DEBUGLOGF("CompleteRequest: Request=%p, ErrorCode=%ls (cancelled before any read)", &ReadRequest, GetIoErrorText(EIoErrorCode::Cancelled));
		OnCompleted(FIoFileReadResult
		{
			.UserData	= ReadRequest.UserData,
			.ErrorCode	= EIoErrorCode::Cancelled
		});
	}
}

void FPlatformIoDispatcherBase::CancelAllRequests(FIoFileHandle FileHandle)
{
	if (FileHandle.IsValid() == false)
	{
		UE_LOGF(LogPlatformIoDispatcher, Warning, "Trying to cancel I/O requests for an invalid file");
		return;
	}

	{
		TUniqueLock MgrLock(RequestMgr);
		TUniqueLock QueueLock(IoQueue);
		if (RequestMgr.TryCancelAllReadRequests(FileHandle))
		{
			IoQueue.ReprioritizeCancelled();
		}
	}
}

void FPlatformIoDispatcherBase::UpdatePriority(FIoFileReadRequest Request, int32 NewPriority)
{
	if (Request.IsValid() == false)
	{
		UE_LOGF(LogPlatformIoDispatcher, Warning, "Trying to update priority for an invalid file read request");
		return;
	}

	FIoPlatformReadRequest& ReadRequest = *reinterpret_cast<FIoPlatformReadRequest*>(Request.Value());
	bool bReprioritize = false;
	{
		TUniqueLock MgrLock(RequestMgr);
		TUniqueLock QueueLock(IoQueue);

		FTempArray<FIoFileBlockRequest*> FileBlockRequests;
		RequestMgr.GetFileBlockRequests(ReadRequest, FileBlockRequests);

		for (FIoFileBlockRequest* FileBlockRequest : FileBlockRequests)
		{
			if (NewPriority > FileBlockRequest->Priority)
			{
				FileBlockRequest->Priority	= NewPriority;
				bReprioritize				= true;
			}
		}
		if (bReprioritize)
		{
			IoQueue.Reprioritize();
		}
	}
}

void FPlatformIoDispatcherBase::DeleteRequest(FIoFileReadRequest Request)
{
	if (Request.IsValid())
	{
		FIoPlatformReadRequest* ReadRequest = reinterpret_cast<FIoPlatformReadRequest*>(Request.Value());
		TUniqueLock Lock(RequestMgr);
		RequestMgr.Destroy(*ReadRequest);
	}
}

void FPlatformIoDispatcherBase::DeleteRequests(TConstArrayView<FIoFileReadRequest> Requests)
{
	if (Requests.IsEmpty())
	{
		return;
	}

	TUniqueLock Lock(RequestMgr);
	for (FIoFileReadRequest Request : Requests)
	{
		if (Request.IsValid())
		{
			RequestMgr.Destroy(*reinterpret_cast<FIoPlatformReadRequest*>(Request.Value()));
		}
	}
}

FIoStatus FPlatformIoDispatcherBase::OnInitialize()
{
	return FIoStatus::Ok;
}

uint32 FPlatformIoDispatcherBase::GetNextFileId()
{
	const uint32 FileId = NextFileId.fetch_add(1);
	if (FileId > 0)
	{
		return FileId;
	}
	return NextFileId.fetch_add(1);
}

void FPlatformIoDispatcherBase::EnqueueCompletedFileBlock(FIoFileBlockRequest& FileBlockRequest)
{
	if (bMultithreaded)
	{
		{
			TUniqueLock Lock(FileBlockMutex);
			FileBlocksToComplete.AddTail(&FileBlockRequest);
		}
		SupportThread->WakeUp();
	}
	else
	{
		FileBlocksToComplete.AddTail(&FileBlockRequest);
		while (ProcessBlocks())
		{ }
	}
}

void FPlatformIoDispatcherBase::ReadFileBlockFromFile(
	FIoFileBlockRequest&		FileBlockRequest,
	IPlatformFile&				PlatformFile,
	const FString&				Filename,
	TUniquePtr<IFileHandle>&	InOutFileHandle,
	int64&						InOutFileSize,
	bool						bIsWriteable)
{
	FileBlockRequest.ErrorCode = EIoErrorCode::Ok;

	const bool bFileBlockCacheHit = FileBlockCache.Get(FileBlockRequest);
	IO_DEBUGLOGF("FileBlockRequest: Read FileBlock=%p, BlockId=%u, FileOffset=%llu, Size=%llu, CacheHit=%d",
		&FileBlockRequest, FileBlockRequest.BlockKey.GetBlockId(), FileBlockRequest.FileOffset, FileBlockRequest.Size, bFileBlockCacheHit ? 1 : 0);

	if (bFileBlockCacheHit == false)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(ReadBlockFromFile);

		int32 RetryCount = 0;
		if (bIsWriteable)
		{
			if (InOutFileSize < int64(FileBlockRequest.FileOffset + FileBlockRequest.Size))
			{
				UE_LOGF(LogPlatformIoDispatcher, Log, "Reopening file, Filename='%ls', Mode=Read/Write", *Filename);

				FFileOpenResult OpenReadResult = PlatformFile.OpenReadNoBuffering(*Filename, IPlatformFile::EOpenReadFlags::AllowWrite);
				while (OpenReadResult.HasError() && RetryCount++ < 5)
				{
					FPlatformProcess::SleepNoStats(0.005f);
					OpenReadResult = PlatformFile.OpenReadNoBuffering(*Filename, IPlatformFile::EOpenReadFlags::AllowWrite);
				}

				if (OpenReadResult.HasValue())
				{
					InOutFileHandle	= OpenReadResult.StealValue();
					InOutFileSize	= InOutFileHandle->Size();
				}
				else
				{
					UE_LOGF(LogPlatformIoDispatcher, Error, "Failed to re-open file '%ls', reason '%ls'",
						*Filename, *OpenReadResult.GetError().GetMessage());

					FileBlockRequest.ErrorCode = EIoErrorCode::FileOpenFailed;
					EnqueueCompletedFileBlock(FileBlockRequest);
					return;
				}
			}
		}

		Stats.OnFileBlockReadStarted(FileBlockRequest);
		FileBlockRequest.ErrorCode	= EIoErrorCode::ReadError;
		RetryCount					= 0;

		while (RetryCount++ < 10)
		{
			if (InOutFileHandle->Seek(int64(FileBlockRequest.FileOffset)) == false)
			{
				UE_LOGF(LogPlatformIoDispatcher, Warning, "File seek failed, Filename='%ls', Offset=%lld",
					*Filename, int64(FileBlockRequest.FileOffset));
				continue;
			}
			if (InOutFileHandle->Read(reinterpret_cast<uint8*>(FileBlockRequest.Buffer), int64(FileBlockRequest.Size)) == false)
			{
				UE_LOGF(LogPlatformIoDispatcher, Warning, "File read failed, Filename='%ls', Offset=%lld, Size=%lld",
					*Filename, int64(FileBlockRequest.FileOffset), int64(FileBlockRequest.Size));
				continue;
			}
			FileBlockRequest.ErrorCode = EIoErrorCode::Ok;

			// Don't cache blocks from writeable files to avoid partially filled blocks in the cache
			if (bIsWriteable == false)
			{
				FileBlockCache.Put(FileBlockRequest);
			}
			break;
		}
		Stats.OnFileBlockReadCompleted(FileBlockRequest);
		IO_DEBUGLOGF("FileBlockRequest: Read done FileBlock=%p, BlockId=%u, ErrorCode=%ls, Attempts=%d",
			&FileBlockRequest, FileBlockRequest.BlockKey.GetBlockId(), GetIoErrorText(FileBlockRequest.ErrorCode), RetryCount);
	}

	EnqueueCompletedFileBlock(FileBlockRequest);
}

bool FPlatformIoDispatcherBase::ShouldWaitOnFileBlockMemory()
{
	if (GIoDispatcherServiceThreadDecodeOnIdle == false)
	{
		return true;
	}

	bool bWaitOnMemory = FileBlockMemoryPool.HasFreeBlock() == false;
	while (bWaitOnMemory && FIoChunkBlockDecoder::Get().TryExecuteDecodeRequest())
	{
		bWaitOnMemory = FileBlockMemoryPool.HasFreeBlock() == false;
	}

	return bWaitOnMemory;
}

int64 FPlatformIoDispatcherBase::TryGetFileSize(IPlatformFile& PlatformFile, const FString& Filename)
{
	int64 FileSize = PlatformFile.FileSize(*Filename);
	for (int32 Attempt = 0, MaxAttempts = 5; Attempt < MaxAttempts && FileSize < 0; ++Attempt)
	{
		FPlatformProcess::SleepNoStats(0.005f);
		FileSize = PlatformFile.FileSize(*Filename);
	}
	UE_CLOGF(FileSize < 0, LogPlatformIoDispatcher, Error, "Failed to retrieve current file size for writeable file, Filename='%ls'", *Filename);

	return FileSize;
}

void FPlatformIoDispatcherBase::CompleteFileBlock(FIoFileBlockRequest& FileBlockRequest)
{
	LLM_SCOPE_BYNAME(TEXT("FileSystem/FileIoStore"));
	TRACE_CPUPROFILER_EVENT_SCOPE(CompleteFileBlock);
	check(IsIoErrorAnyOf(FileBlockRequest.ErrorCode, EIoErrorCode::Ok, EIoErrorCode::Cancelled, EIoErrorCode::ReadError, EIoErrorCode::FileOpenFailed));

	const EIoErrorCode							FileBlockErrorCode = FileBlockRequest.ErrorCode;
	const uint64								FileBlockOffset = FileBlockRequest.FileOffset;
	FIoBufferHandle								FileBlockBufferHandle = FileBlockRequest.BufferHandle;
	FMutableMemoryView							FileBlockBufferView(FileBlockRequest.Buffer, FileBlockRequest.Size);
	FIoFileBlockRequest::FEncodedBlocksArray	EncodedBlockRequests;
	FTempArray<EIoErrorCode, 16>				EncodedBlockStatus;
	FIoEncodedBlockRequestList					CancelledOrFailedBlocks;

	Stats.OnFileBlockCompleted(FileBlockRequest);
	{
		TUniqueLock Lock(RequestMgr);
		EncodedBlockRequests = MoveTemp(FileBlockRequest.EncodedBlockRequests);
		IO_DEBUGLOGF("FileBlockRequest: Completed FileBlock=%p, BlockId=%u, ErrorCode=%ls, EncodedBlocks=%d",
			&FileBlockRequest, FileBlockRequest.BlockKey.GetBlockId(), GetIoErrorText(FileBlockErrorCode), EncodedBlockRequests.Num());
		RequestMgr.Destroy(FileBlockRequest);

		EncodedBlockStatus.Reserve(EncodedBlockRequests.Num());
		for (FIoEncodedBlockRequest* EncodedBlockRequest : EncodedBlockRequests)
		{
			check(IsIoErrorAnyOf(EncodedBlockRequest->ErrorCode, EIoErrorCode::Unknown, EIoErrorCode::Cancelled, EIoErrorCode::ReadError, EIoErrorCode::FileOpenFailed));
			check(EncodedBlockRequest->RemainingFileBlocks > 0);

			if (FileBlockErrorCode != EIoErrorCode::Ok && EncodedBlockRequest->ErrorCode == EIoErrorCode::Unknown)
			{
				EncodedBlockRequest->ErrorCode = FileBlockErrorCode;
			}
			EncodedBlockStatus.Add(EncodedBlockRequest->ErrorCode);

			for (FIoEncodedBlockRequest::FScatterTarget& ScatterTarget : EncodedBlockRequest->ScatterTargets)
			{
				ScatterTarget.Request->bAnyFileBlockReadStarted = true;
			}

			if (--EncodedBlockRequest->RemainingFileBlocks == 0)
			{
				RequestMgr.Remove(*EncodedBlockRequest);
			}
		}
	}

	// Copy or reference data from the file block for all requests still pending
	for (int32 Idx = 0; FIoEncodedBlockRequest* EncodedBlockRequest : EncodedBlockRequests)
	{
		const EIoErrorCode ErrorCode = EncodedBlockStatus[Idx++];
		if (ErrorCode == EIoErrorCode::Unknown)
		{
			const uint64 EncodedBlockFileSize	= Align(EncodedBlockRequest->BlockCompressedSize, FAES::AESBlockSize);
			const int64 OffsetInFileBlock		= EncodedBlockRequest->FileOffset - FileBlockOffset;

			// Is the encoded block crossing file block boundaries
			if (EncodedBlockRequest->FileBlockCount > 1)
			{
				// When crossing file blocks we need to allocate a temp buffer to hold the data
				if (EncodedBlockRequest->EncodedData == nullptr)
				{
					LLM_SCOPE_BYNAME(TEXT("FileSystem/FileIoStore"));
					EncodedBlockRequest->EncodedData = FMemory::Malloc(EncodedBlockFileSize);
				}

				FMemoryView FileBlock = FileBlockBufferView;
				FMutableMemoryView EncodedBlock(EncodedBlockRequest->EncodedData, EncodedBlockFileSize);

				if (OffsetInFileBlock < 0)
				{
					// Second or third or ... 
					EncodedBlock.RightChopInline(FMath::Abs(OffsetInFileBlock));
					FileBlock.LeftInline(EncodedBlock.GetSize());
				}
				else
				{
					// First file block
					FileBlock.MidInline(OffsetInFileBlock, EncodedBlock.GetSize());
				}
				EncodedBlock.CopyFrom(FileBlock);
			}
			else
			{
				// When the encoded block is completely wihtin the file block we use and keep a reference to the file block memory
				check(OffsetInFileBlock >= 0);
				EncodedBlockRequest->FileBufferHandle	= FileBlockBufferHandle; 
				EncodedBlockRequest->EncodedData		= FileBlockBufferView.Mid(OffsetInFileBlock, EncodedBlockFileSize).GetData();
				FileBlockMemoryPool.AddRef(EncodedBlockRequest->FileBufferHandle);
			}
		}

		if (EncodedBlockRequest->RemainingFileBlocks == 0)
		{
			if (ErrorCode == EIoErrorCode::Unknown)
			{
				BlocksToDecode.AddTail(EncodedBlockRequest);
				Stats.OnDecodeRequestEnqueued(*EncodedBlockRequest);
			}
			else
			{
				check(IsIoErrorAnyOf(EncodedBlockRequest->ErrorCode, EIoErrorCode::Cancelled, EIoErrorCode::ReadError, EIoErrorCode::FileOpenFailed));
				CancelledOrFailedBlocks.AddTail(EncodedBlockRequest);
			}
		}
	}

	if (FileBlockMemoryPool.Free(FileBlockBufferHandle))
	{
		OnWakeUp();
	}

	if (CancelledOrFailedBlocks.IsEmpty() == false)
	{
		FIoPlatformReadRequestList CompletedReadRequests;
		for (FIoEncodedBlockRequest& ToComplete : CancelledOrFailedBlocks)
		{
			for (FIoEncodedBlockRequest::FScatterTarget& ScatterTarget : ToComplete.ScatterTargets)
			{
				ScatterTarget.Request->ErrorCode = ToComplete.ErrorCode;
			}
			CompleteDecodedBlock(ToComplete, CompletedReadRequests);
		}

		{
			TUniqueLock Lock(RequestMgr);
			while (FIoPlatformReadRequest* ReadRequest = CompletedReadRequests.PopHead())
			{
				RequestMgr.Destroy(*ReadRequest);
			}

			while (FIoEncodedBlockRequest* ToComplete = CancelledOrFailedBlocks.PopHead())
			{
				RequestMgr.Destroy(*ToComplete);
			}
		}
	}
}

void FPlatformIoDispatcherBase::EnqueueBlockToDecode(FIoEncodedBlockRequest& EncodedBlockRequest)
{
	// Cancelled or failed requests should never reach blocks to decode
	check(EncodedBlockRequest.ErrorCode == EIoErrorCode::Unknown);
	check(EncodedBlockRequest.EncodedData != nullptr);
	check(EncodedBlockRequest.DecodedData != nullptr && EncodedBlockRequest.BufferHandle.IsValid());

	auto OnBlockDecoded = [this, &EncodedBlockRequest](FIoChunkBlockDecodeResult&& DecodeResult)
	{
		ProcessDecodedBlock(EncodedBlockRequest, MoveTemp(DecodeResult));
	};
	FIoChunkBlockDecoder::Get().Enqueue(
		FIoChunkBlockDecodeRequest
		{
			.Params = FIoChunkBlockDecodingParams
			{
				.EncryptionKey		= EncodedBlockRequest.EncryptionKey,
				.BlockHash			= EncodedBlockRequest.BlockHash,
				.CompressionFormat	= EncodedBlockRequest.CompressionMethod,
				.HashFunction		= EncodedBlockRequest.HashFunction,
				.Cipher				= EncodedBlockRequest.Cipher
			},
			.EncodedBlock			= FMutableMemoryView(EncodedBlockRequest.EncodedData, EncodedBlockRequest.BlockCompressedSize),
			.DecodedBlock			= FMutableMemoryView(EncodedBlockRequest.DecodedData, EncodedBlockRequest.BlockUncompressedSize),
			.OnDecoded				= MoveTemp(OnBlockDecoded)
		});
}

void FPlatformIoDispatcherBase::ProcessDecodedBlock(FIoEncodedBlockRequest& EncodedBlockRequest, FIoChunkBlockDecodeResult&& Result)
{
	check(Result.ErrorCode == EIoErrorCode::Ok || Result.ErrorCode == EIoErrorCode::SignatureError || Result.ErrorCode == EIoErrorCode::CompressionError);
	EncodedBlockRequest.DecodedData	= Result.DecodedBlock.GetData();
	EncodedBlockRequest.ErrorCode	= Result.ErrorCode;
	check(EncodedBlockRequest.ErrorCode != EIoErrorCode::Unknown);

	ScatterDecodedBlock(EncodedBlockRequest); 

	// Free the file block memory and wake up dispatcher to start the next file read request
	if (FileBlockMemoryPool.Free(EncodedBlockRequest.FileBufferHandle))
	{
		OnWakeUp();
	}

	{
		TUniqueLock Lock(EncodedBlockMutex);
		BlocksToComplete.AddTail(&EncodedBlockRequest);
		Stats.OnDecodeRequestCompleted(EncodedBlockRequest);
	}

	// Wakeup support thread to start next decoding request
	if (SupportThread.IsValid())
	{
		SupportThread->WakeUp();
	}
}

void FPlatformIoDispatcherBase::ScatterDecodedBlock(FIoEncodedBlockRequest& EncodedBlockRequest)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(IoDispatcherScatter);
	check(EncodedBlockRequest.ErrorCode != EIoErrorCode::Unknown);

	FMemoryView DecodedBlock(EncodedBlockRequest.DecodedData, EncodedBlockRequest.BlockUncompressedSize);
	for (FIoEncodedBlockRequest::FScatterTarget& ScatterTarget : EncodedBlockRequest.ScatterTargets)
	{
		FIoPlatformReadRequest& Request = *ScatterTarget.Request;
		check(Request.RemainingBlocks > 0);

		const bool bScatterBlock = ScatterTarget.SizeInBlock > 0 && EncodedBlockRequest.ErrorCode == EIoErrorCode::Ok;
		if (bScatterBlock)
		{
			check(ScatterTarget.Request->Dst.GetSize() > 0);
			FMutableMemoryView	Dst = Request.Dst.GetMutableView().RightChop(ScatterTarget.OffsetInDst);
			FMemoryView			Src = DecodedBlock.Mid(ScatterTarget.OffsetInBlock, ScatterTarget.SizeInBlock);
			Dst.CopyFrom(Src);
			Stats.OnBytesScattered(ScatterTarget.SizeInBlock);
		}
		IO_DEBUGLOGF("EncodedBlockRequest: Scatter EncodedBlock=%p, BlockId=%u, Request=%p, Scattered=%d, Bytes=%u, ErrorCode=%ls",
			&EncodedBlockRequest, EncodedBlockRequest.BlockKey.GetBlockId(), &Request, bScatterBlock ? 1 : 0,
			bScatterBlock ? ScatterTarget.SizeInBlock : 0u, GetIoErrorText(EncodedBlockRequest.ErrorCode));
	}
}

void FPlatformIoDispatcherBase::CompleteDecodedBlock(FIoEncodedBlockRequest& EncodedBlockRequest, FIoPlatformReadRequestList& OutCompletedReadRequests)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(CompleteDecodedBlock);
	for (FIoEncodedBlockRequest::FScatterTarget& ScatterTarget : EncodedBlockRequest.ScatterTargets)
	{
		FIoPlatformReadRequest& Request = *ScatterTarget.Request;
		check(Request.RemainingBlocks > 0);
		
		if (EncodedBlockRequest.ErrorCode != EIoErrorCode::Ok)
		{
			Request.ErrorCode.store(EncodedBlockRequest.ErrorCode, std::memory_order_relaxed);
			Request.FailedBlockId = EncodedBlockRequest.BlockKey.GetBlockId();
		}
		else
		{
			EIoErrorCode Expected = EIoErrorCode::Ok;
			Request.ErrorCode.compare_exchange_strong(Expected, EncodedBlockRequest.ErrorCode);
		}

		if (1 == Request.RemainingBlocks.fetch_sub(1, std::memory_order_relaxed))
		{
			FIoFileReadRequestCompleted OnCompleted = MoveTemp(Request.OnCompleted);
			if (OnCompleted)
			{
				IO_DEBUGLOGF("CompleteRequest: Request=%p, ErrorCode=%ls, FailedBlockId=%u, UserData=%p",
					&Request, GetIoErrorText(Request.ErrorCode.load(std::memory_order_relaxed)), Request.FailedBlockId, Request.UserData);
				OnCompleted(FIoFileReadResult
				{
					.UserData		= Request.UserData,
					.FailedBlockId	= Request.FailedBlockId,
					.ErrorCode		= Request.ErrorCode.load(std::memory_order_relaxed),
				});
			}
			OutCompletedReadRequests.AddTail(&Request);
		}
	}
}

bool FPlatformIoDispatcherBase::ProcessCompletedFileBlocks()
{
	FIoFileBlockRequestList ToComplete;
	{
		UE::TUniqueLock Lock(FileBlockMutex);
		ToComplete				= MoveTemp(FileBlocksToComplete);
		FileBlocksToComplete	= FIoFileBlockRequestList();
	}

	if (ToComplete.IsEmpty())
	{
		return false;
	}

	while (FIoFileBlockRequest* FileBlock = ToComplete.PopHead())
	{
		CompleteFileBlock(*FileBlock);
	}

	return true;
}

bool FPlatformIoDispatcherBase::ProcessBlocksToDecode()
{
	bool bDidSomething = false;
	FIoPlatformReadRequestList	ReadRequestsToDestroy;
	FIoEncodedBlockRequestList	EncodedBlockRequestsToDestroy;

	while (FIoEncodedBlockRequest* NextEncodedBlockRequest = BlocksToDecode.PeekHead())
	{
		check(NextEncodedBlockRequest->ErrorCode == EIoErrorCode::Unknown);
		check(NextEncodedBlockRequest->BufferHandle.IsValid() == false);

		// Try allocate temporary decoding memory for the encoded block
		NextEncodedBlockRequest->DecodedData = ChunkBlockMemoryPool.Alloc(NextEncodedBlockRequest->BlockUncompressedSize, NextEncodedBlockRequest->BufferHandle);
		if (NextEncodedBlockRequest->BufferHandle.IsValid() == false)
		{
			break;
		}

		FIoEncodedBlockRequest* EncodedBlockRequest = BlocksToDecode.PopHead();
		bDidSomething = true;

		// Allocate target memory
		{
			for (FIoEncodedBlockRequest::FScatterTarget& ScatterTarget : EncodedBlockRequest->ScatterTargets)
			{
				FIoPlatformReadRequest& Request = *ScatterTarget.Request;
				// If the size in block is zero the request was cancelled
				if (ScatterTarget.SizeInBlock > 0)
				{
					check(Request.IsScatterGather());
					if (Request.Dst.GetSize() == 0)
					{
						if (Request.OriginContext != nullptr)
						{
							UE::FInheritedContextScope InheritedContextScope = Request.OriginContext->RestoreInheritedContext();
							Request.Dst = FIoBuffer(Request.DstSize);
						}
						else
						{
							LLM_SCOPE_BYNAME(TEXT("FileSystem/FileIoStore"));
							Request.Dst = FIoBuffer(Request.DstSize);
						}
					}
				}
			}
		}

		const bool bDecodeAndScatterAsync = bMultithreaded &&
			(!EncodedBlockRequest->CompressionMethod.IsNone() ||
			 !EncodedBlockRequest->EncryptionKey.IsEmpty() ||
			 !EncodedBlockRequest->BlockHash.IsEmpty());

		if (bDecodeAndScatterAsync)
		{
			EnqueueBlockToDecode(*EncodedBlockRequest);
		}
		else
		{
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(IoDispatcherDecodeBlock);
				const FIoChunkBlockDecodeResult Result = FIoChunkEncoding::DecodeBlock(
					FIoChunkBlockDecodingParams
					{
						.EncryptionKey		= EncodedBlockRequest->EncryptionKey,
						.BlockHash			= EncodedBlockRequest->BlockHash,
						.CompressionFormat	= EncodedBlockRequest->CompressionMethod,
						.HashFunction		= EncodedBlockRequest->HashFunction,
						.Cipher				= EncodedBlockRequest->Cipher
					},
					FMutableMemoryView(EncodedBlockRequest->EncodedData, EncodedBlockRequest->BlockCompressedSize),
					FMutableMemoryView(EncodedBlockRequest->DecodedData, EncodedBlockRequest->BlockUncompressedSize));

				EncodedBlockRequest->DecodedData	= Result.DecodedBlock.GetData();
				EncodedBlockRequest->ErrorCode		= Result.ErrorCode;
			}

			ScatterDecodedBlock(*EncodedBlockRequest);
			CompleteDecodedBlock(*EncodedBlockRequest, ReadRequestsToDestroy);
			EncodedBlockRequestsToDestroy.AddTail(EncodedBlockRequest);

			// Free the file block memory and wake up the dispatcher to start the next file read request
			if (FileBlockMemoryPool.Free(EncodedBlockRequest->FileBufferHandle))
			{
				OnWakeUp();
			}

			ChunkBlockMemoryPool.Free(EncodedBlockRequest->BufferHandle);
			EncodedBlockRequest->DecodedData = nullptr;
			Stats.OnDecodeRequestCompleted(*EncodedBlockRequest);
		}
	}

	// Destroy the block request and completed read request(s)
	{
		TUniqueLock Lock(RequestMgr);
		while (FIoPlatformReadRequest* ToDestroy = ReadRequestsToDestroy.PopHead())
		{
			RequestMgr.Destroy(*ToDestroy);
		}

		while (FIoEncodedBlockRequest* ToDestroy = EncodedBlockRequestsToDestroy.PopHead())
		{
			RequestMgr.Destroy(*ToDestroy);
		}
	}

	return bDidSomething;
}

bool FPlatformIoDispatcherBase::ProcessBlocksToComplete()
{
	FIoEncodedBlockRequestList ToComplete;
	{
		TUniqueLock Lock(EncodedBlockMutex);
		ToComplete			= MoveTemp(BlocksToComplete);
		BlocksToComplete	= FIoEncodedBlockRequestList();
	}

	if (ToComplete.IsEmpty())
	{
		return false;
	}

	FIoPlatformReadRequestList CompletedReadRequests;
	for (FIoEncodedBlockRequest& EncodedBlockRequest : ToComplete)
	{
		ChunkBlockMemoryPool.Free(EncodedBlockRequest.BufferHandle);
		EncodedBlockRequest.DecodedData = nullptr;
		CompleteDecodedBlock(EncodedBlockRequest, CompletedReadRequests);
	}

	{
		TUniqueLock Lock(RequestMgr);
		while (FIoPlatformReadRequest* ReadRequest = CompletedReadRequests.PopHead())
		{
			RequestMgr.Destroy(*ReadRequest);
		}

		while (FIoEncodedBlockRequest* EncodedBlockRequest = ToComplete.PopHead())
		{
			RequestMgr.Destroy(*EncodedBlockRequest);
		}
	}

	return true;
}

bool FPlatformIoDispatcherBase::ProcessBlocks()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(ProcessIO);

	bool bDidSomething = false;

	bDidSomething |= ProcessCompletedFileBlocks();
	bDidSomething |= ProcessBlocksToComplete();
	bDidSomething |= ProcessBlocksToDecode();

	if (bDidSomething == false && GIoDispatcherServiceThreadDecodeOnIdle && ChunkBlockMemoryPool.IsEmpty() && bMultithreaded)
	{
		bDidSomething = FIoChunkBlockDecoder::Get().TryExecuteDecodeRequest();
	}

	return bDidSomething;
}

} // namespace UE
