// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "GenericPlatform/GenericPlatformTLS.h"

#if WITH_EXTENDED_TLS
#include "Async/SharedLock.h"
#include "Async/UniqueLock.h"
#include "AtomicQueue.h"
#include "Containers/ArrayView.h"
#include "Containers/LockFreeList.h"
#include "CoreGlobals.h"
#include "HAL/MallocAnsi.h"
#include "HAL/PlatformMutex.h"
#include "HAL/UnrealMemory.h"
#include "Logging/StructuredLog.h"

namespace GenericPlatformTLS_Private
{
	/** A cap to the number of threads. If non-zero, attemping to use more threads than this will fatally assert. */
	constexpr uint32 MaxThreadsToSupport = PLATFORM_THREADS_WITH_TLS_SLOTS_MAX;
	/**
	 * How many per-thread datas are initially allocated. These are populated via global static memory and do
	 * not use dynamic allocation.
	 */
	constexpr uint32 InitialThreadCount = PLATFORM_THREADS_WITH_TLS_SLOTS_INITIAL;
	/**
	 * How many new datas are allocated whenever we run out of existing ones; this uses dynamic allocation.
	 * MinBatchSize is 1 (some callsites assume we get at least one new element). If preventing dynamic allocation
	 * is desired, set MaxThreadsToSupport == InitialThreadCount, which will cause a fatal assertion about too many
	 * threads when we run out of InitialThreadCount.
	 */
	constexpr uint32 ThreadAllocationBatchSize = (PLATFORM_THREADS_WITH_TLS_SLOTS_BATCHSIZE) > 0
		? (PLATFORM_THREADS_WITH_TLS_SLOTS_BATCHSIZE) : 1U;
}

namespace UE::PlatformTLS
{

/**
 * The allocator used for our dynamic threadatas, and for the memory of our containers. We presize our data with
 * inline buffers to avoid needing to use this allocator during c++ PreMain. This allocator currently uses
 * AnsiMallocUntracked API because some of our memory tracking tools such as LLM use the PlatformTLS and we 
 * therefore need to be untracked to avoid infinite recursion.
 */
class FAllocator
{
public:
	static void* Malloc(SIZE_T Size, uint32 Alignment)
	{
		return AnsiMallocUntracked(Size, Alignment);
	}
	static void Free(void* Ptr)
	{
		return AnsiFreeUntracked(Ptr);
	}
	static void* Realloc(void* Ptr, SIZE_T NewSize, uint32 Alignment)
	{
		return AnsiReallocUntracked(Ptr, NewSize, Alignment);
	}
};


/**
 * Threadsafe lockless container for indices in the range [0..Size); memory for elements is allocated in the
 * class instance data and is not growable.
 */
template<uint32 Size>
class TIndexFreeListFixedCount
{
public:
	TIndexFreeListFixedCount()
	{
		// initially all indices are available
		for (uint32 i = 0; i != Size; ++i)
		{
			// `0` is a special value for AtomicQueue, shift away from it
			Queue.push(i + 1);
		}
	}

	uint32 Alloc()
	{
		return Queue.pop() - 1;
	}

	bool TryAlloc(uint32& OutIndex)
	{
		if (!Queue.try_pop(OutIndex))
		{
			return false;
		}
		OutIndex -= 1;
		return true;
	}

	void Free(uint32 Value)
	{
		Queue.push(Value + 1);
	}

private:
	atomic_queue::AtomicQueue<uint32, Size> Queue;
};

/** The per-thread data given to each thread for its data about each slot. */
struct FThreadData
{
	void* Slots[GenericPlatformTLS_Private::MaxSlots]{ 0 };
};

/** Container type for our ungrowable set of available slot indices. */
template<uint32 FixedCount>
using TSlotFreeListFixedCount = TIndexFreeListFixedCount<FixedCount>;
/** Container type for our growable set of available threaddatas. */
template<uint32 InitialSize>
using TThreadFreeListDynamicCount = TDynamicLockFreePointerListLIFO<FThreadData, UE::PlatformTLS::FAllocator, InitialSize, PLATFORM_CACHE_LINE_SIZE>;

/**
 * Holder of the threaddata for all threads. The list of pointers to free threaddatas within this structure is held
 * in a separate container.
 */
class FThreadStorage
{
public:
	~FThreadStorage();

	TArrayView<FThreadData> GetInitialBatch();
	TConstArrayView<FThreadData> GetInitialBatch() const;
	TArrayView<FThreadData*> AllocateBatch();

	void ResetSlot(uint32 SlotIndex);
	void ResetThread(FThreadData* ThreadData);

	uint32 NumThreads() const;

private:
	static constexpr uint32 ClampedInitialThreadCount = GenericPlatformTLS_Private::InitialThreadCount > 1U ?
		GenericPlatformTLS_Private::InitialThreadCount : 1U;
	FThreadData InitialThreadBuffer[ClampedInitialThreadCount];

	/**
	 * The list of allocated FThreadData, if any. Each element is a pointer from FAllocator::Malloc,
	 * and the pointer to the array of elements is also from FAllocator::Malloc.
	 * Caller is responsible for holding a UniqueLock when calling functions that modify this array,
	 * and holding a UniqueOrShared lock when calling functions that read it.
	 */
	TArrayView<FThreadData*> AllocatedThreads;
};

/** The singleton data and implementation for WITH_EXTENDED_TLS. */
class FSingletonImpl : public FGenericPlatformTLS::FSingleton
{
public:
	FSingletonImpl();

	void** AllocThreadStorage();
	void FreeThreadStorage(void** ThreadStorage);

	uint32 TryAllocSlot(uint32& OutIndex);
	void FreeSlot(uint32 SlotIndex);

private:
	TSlotFreeListFixedCount<GenericPlatformTLS_Private::MaxSlots> FreeSlots;
	TThreadFreeListDynamicCount<GenericPlatformTLS_Private::InitialThreadCount> FreeThreads;
	FThreadStorage Storage;

	FPlatformSharedMutex Lock;
};


FThreadStorage::~FThreadStorage()
{
	if (!AllocatedThreads.IsEmpty())
	{
		for (FThreadData* ThreadData : AllocatedThreads)
		{
			FAllocator::Free(ThreadData);
		}
		FAllocator::Free(AllocatedThreads.GetData());
		AllocatedThreads = TArrayView<FThreadData*>();
	}
}

TArrayView<FThreadData> FThreadStorage::GetInitialBatch()
{
	return TArrayView<FThreadData>(InitialThreadBuffer, GenericPlatformTLS_Private::InitialThreadCount);
}

TConstArrayView<FThreadData> FThreadStorage::GetInitialBatch() const
{
	return TConstArrayView<FThreadData>(InitialThreadBuffer, GenericPlatformTLS_Private::InitialThreadCount);
}

TArrayView<FThreadData*> FThreadStorage::AllocateBatch()
{
	uint32 OldNum = AllocatedThreads.Num();
	uint32 NewNum = OldNum + GenericPlatformTLS_Private::ThreadAllocationBatchSize;
	FThreadData** NewData = reinterpret_cast<FThreadData**>(
		FAllocator::Realloc(AllocatedThreads.GetData(), NewNum * sizeof(FThreadData*), alignof(FThreadData*)));
	AllocatedThreads = TArrayView<FThreadData*>(NewData, NewNum);
	TArrayView<FThreadData*> Batch = AllocatedThreads.RightChop(OldNum);
	for (FThreadData*& ThreadData : Batch)
	{
		// These ThreadDatas are allocated but not "constructed". ThreadDatas are plain old data; "construction"
		// means mem-zeroing their slots. The slots are memzeroed by ResetThread, which is called each time one of
		// our existing ThreadDatas is claimed via FSingletonImpl::AllocThreadStorage.
		ThreadData = reinterpret_cast<FThreadData*>(FAllocator::Malloc(sizeof(FThreadData), alignof(FThreadData)));
	}
	return Batch;
}

void FThreadStorage::ResetSlot(uint32 SlotIndex)
{
	// This function wastefully does extra work: it zeroes out the slot even for ThreadDatas that are not
	// in use, and the slot will be zeroed out again when the ThreadData is claimed. This hasn't shown up in profiles
	// yet so we have not optimized it.
	for (FThreadData& ThreadData : GetInitialBatch())
	{
		ThreadData.Slots[SlotIndex] = nullptr;
	}
	for (FThreadData* ThreadData : AllocatedThreads)
	{
		ThreadData->Slots[SlotIndex] = nullptr;
	}
}

void FThreadStorage::ResetThread(FThreadData* ThreadData)
{
	FMemory::Memzero(ThreadData->Slots, GenericPlatformTLS_Private::MaxSlots * sizeof(void*));
}

uint32 FThreadStorage::NumThreads() const
{
	return GetInitialBatch().Num() + AllocatedThreads.Num();
}

FSingletonImpl::FSingletonImpl()
	: FreeThreads(GenericPlatformTLS_Private::ThreadAllocationBatchSize)
{
	for (FThreadData& ThreadData : Storage.GetInitialBatch())
	{
		FreeThreads.Push(&ThreadData);
	}
}

void** FSingletonImpl::AllocThreadStorage()
{
	{
		UE::TSharedLock SharedScopeLock(Lock);
		FThreadData* ThreadData = FreeThreads.Pop();
		if (ThreadData)
		{
			Storage.ResetThread(ThreadData);
			return &ThreadData->Slots[0];
		}
	}
	{
		UE::TUniqueLock UniqueScopeLock(Lock);
		FThreadData* ThreadData = FreeThreads.Pop();
		if (ThreadData)
		{
			Storage.ResetThread(ThreadData);
			return &ThreadData->Slots[0];
		}

		TArrayView<FThreadData*> Batch = Storage.AllocateBatch();
		for (FThreadData* BatchData : Batch)
		{
			FreeThreads.Push(BatchData);
		}
		if (GenericPlatformTLS_Private::MaxThreadsToSupport > 0 && Storage.NumThreads() > GenericPlatformTLS_Private::MaxThreadsToSupport)
		{
			UE_LOGFMT(LogCore, Fatal,
				"Maximum number of Threads exceeded, for threads that use FPlatformTLS::AllocThreadStorage. (MaxThreadsToSupport == {MaxThreads}) exceeded when calling AllocThreadStorage.",
				GenericPlatformTLS_Private::MaxThreadsToSupport);
		}
		ThreadData = FreeThreads.Pop();
		if (ThreadData)
		{
			Storage.ResetThread(ThreadData);
			return &ThreadData->Slots[0];
		}
		UE_LOGFMT(LogCore, Fatal,
			"Unexpected failure to Allocate new threads. Storage.NumThreads() == {NumThreads}. BatchSize == {BatchSize}.",
			Storage.NumThreads(), Batch.Num());
	}
}

void FSingletonImpl::FreeThreadStorage(void** ThreadStorage)
{
	// Callers of AllocThreadStorage and FreeThreadStorage use the Slots field on a ThreadData, and that is what has
	// been passed in as ThreadStorage. Get the base ThreadData pointer from that pointer to the Slots field.
	FThreadData* ThreadData = (FThreadData*)((intptr_t)ThreadStorage - offsetof(FThreadData, Slots));

	UE::TSharedLock SharedScopeLock(Lock);
	FreeThreads.Push(ThreadData);
}

uint32 FSingletonImpl::TryAllocSlot(uint32& OutIndex)
{
	return FreeSlots.TryAlloc(OutIndex);
}

void FSingletonImpl::FreeSlot(uint32 SlotIndex)
{
	{
		// ResetSlot writes Slots[SlotIndex] on every ThreadData, and AllocThreadStorage calls Memzero
		// on all slots, so a uniquelock is required to avoid a race condition, even if it is benign in practice
		// since both written values are zeros.
		UE::TUniqueLock UniqueScopeLock(Lock);
		Storage.ResetSlot(SlotIndex);
	}
	FreeSlots.Free(SlotIndex);
}

} // namespace UE::PlatformTLS

FGenericPlatformTLS::FSingleton& FGenericPlatformTLS::GetSingleton()
{
	// Immortal singleton: the singleton owns per-thread TLS backing store that the allocator/LLM and
	// lingering threads can still touch during process teardown. If ~FSingletonImpl (and its
	// ~FThreadStorage) ran at static-destruction time via __cxa_atexit, it would free that store out from
	// under those still-live users, causing a use-after-free. Constructing into static aligned storage and
	// never destroying it avoids that. No heap allocation, and C++11 guarantees thread-safe initialization
	// of the function-local static pointer.
	alignas(UE::PlatformTLS::FSingletonImpl) static uint8 SingletonStorage[sizeof(UE::PlatformTLS::FSingletonImpl)];
	static UE::PlatformTLS::FSingletonImpl* Singleton = new (SingletonStorage) UE::PlatformTLS::FSingletonImpl();
	return *Singleton;
}

void** FGenericPlatformTLS::FSingleton::AllocThreadStorage()
{
	UE::PlatformTLS::FSingletonImpl& Impl = static_cast<UE::PlatformTLS::FSingletonImpl&>(*this);
	return Impl.AllocThreadStorage();
}

void FGenericPlatformTLS::FSingleton::FreeThreadStorage(void** ThreadStorage)
{
	UE::PlatformTLS::FSingletonImpl& Impl = static_cast<UE::PlatformTLS::FSingletonImpl&>(*this);
	Impl.FreeThreadStorage(ThreadStorage);
}

uint32 FGenericPlatformTLS::FSingleton::AllocSlot()
{
	UE::PlatformTLS::FSingletonImpl& Impl = static_cast<UE::PlatformTLS::FSingletonImpl&>(*this);

	uint32 OutIndex;
	if (TryAllocSlot(OutIndex))
	{
		return OutIndex;
	}
	UE_LOGFMT(LogCore, Fatal, "Maximum number of TlsSlots (PLATFORM_MAX_NUM_TLS_SLOTS == {MaxSlots}) exceeded when calling AllocSlot.",
		GenericPlatformTLS_Private::MaxSlots);
}

uint32 FGenericPlatformTLS::FSingleton::TryAllocSlot(uint32& OutIndex)
{
	UE::PlatformTLS::FSingletonImpl& Impl = static_cast<UE::PlatformTLS::FSingletonImpl&>(*this);
	return Impl.TryAllocSlot(OutIndex);
}

void FGenericPlatformTLS::FSingleton::FreeSlot(uint32 SlotIndex)
{
	UE::PlatformTLS::FSingletonImpl& Impl = static_cast<UE::PlatformTLS::FSingletonImpl&>(*this);
	Impl.FreeSlot(SlotIndex);
}

#endif // WITH_EXTENDED_TLS
