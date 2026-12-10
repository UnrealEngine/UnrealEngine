// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RHIResidency.h"
#include "Misc/ScopeLock.h"

namespace UE::RHICore::Residency
{
#if DO_CHECK
	// Prepare and Tick may run on different threads over time (e.g. inline submission), but never concurrently.
	struct FCheckNotConcurrentScope
	{
		std::atomic<bool>& bBusy;
		explicit FCheckNotConcurrentScope(std::atomic<bool>& InBusy)
			: bBusy(InBusy)
		{
			checkf(!bBusy.exchange(true), TEXT("FResidencyTracker::Prepare/Tick ran concurrently on two threads; the caller must serialize them."));
		}

		~FCheckNotConcurrentScope()
		{
			bBusy.store(false);
		}
	};
	#define RHI_RESIDENCY_CHECK_NOT_CONCURRENT() FCheckNotConcurrentScope CheckNotConcurrent(bCallInProgress)
#else // DO_CHECK
	#define RHI_RESIDENCY_CHECK_NOT_CONCURRENT()
#endif // DO_CHECK

	FResidencyTracker::FResidencyTracker(IResidencyBackend& InBackend, uint32 InNumQueues)
		: Backend(InBackend)
		, NumQueues(InNumQueues)
	{
		checkf(NumQueues > 0 && NumQueues <= MaxQueues, TEXT("FResidencyTracker supports 1-%u queues, got %u. Raise MaxQueues to track more queues."), MaxQueues, NumQueues);
	}

	FResidencyTracker::~FResidencyTracker()
	{
		for (std::atomic<FPageableState*>& Chunk : Chunks)
		{
			delete[] Chunk.load(std::memory_order_relaxed);
		}
	}

	FResidencyTracker::FPageableState& FResidencyTracker::GetPageableState(FPageableId Id) const
	{
		FPageableState* Chunk = Chunks[Id >> ChunkSizeLog2].load(std::memory_order_acquire);
		checkfSlow(Chunk, TEXT("Pageable %u was never registered (no state storage); the ID is stale or corrupt."), Id);
		return Chunk[Id & (ChunkSize - 1)];
	}

	FPageableId FResidencyTracker::Register(const FPageableDesc& Desc)
	{
		checkf(Desc.Object, TEXT("Registering a pageable requires a backend object (size %llu)."), Desc.Size);

		FScopeLock Lock(&PendingCS);

		FPageableId Id;
		if (FreeIds.Num())
		{
			Id = FreeIds.Pop(EAllowShrinking::No);
		}
		else
		{
			Id = NextId++;
			const uint32 ChunkIndex = Id >> ChunkSizeLog2;
			if (ChunkIndex >= MaxChunks)
			{
				LowLevelFatalError(TEXT("More than %u pageables registered; they are probably leaking (BeginTracking without EndTracking)."), MaxChunks * ChunkSize);
			}
			if (!Chunks[ChunkIndex].load(std::memory_order_relaxed))
			{
				Chunks[ChunkIndex].store(new FPageableState[ChunkSize], std::memory_order_release);
			}
		}

		FPageableState& Pageable = Chunks[Id >> ChunkSizeLog2].load(std::memory_order_relaxed)[Id & (ChunkSize - 1)];
		Pageable.LastPrepareEpoch = 0;
		Pageable.PagingValue = NoPagingWait;
		FMemory::Memzero(Pageable.LastUse);
		Pageable.Object = Desc.Object;
		Pageable.Size = Desc.Size;
		// Not added to UsageDelta: the native object already exists, so the OS query may have counted it already.
		Pageable.bResident.store(Desc.bCreatedResident, std::memory_order_relaxed);
		Pageable.QueueMask = 0;

		PendingRegister.Add(Id);
		return Id;
	}

	void FResidencyTracker::Unregister(FPageableId Id)
	{
		if (Id != InvalidPageableId)
		{
			{
				// The caller releases the native object once this returns, so it must not reach an eviction in progress.
				FScopeLock Lock(&EvictCS);
				FPageableState& Pageable = GetPageableState(Id);
				Pageable.Object = nullptr;
				if (Pageable.bResident.load(std::memory_order_relaxed))
				{
					UsageDelta.fetch_sub(int64(Pageable.Size), std::memory_order_relaxed);
				}
			}
			FScopeLock Lock(&PendingCS);
			PendingUnregister.Add(Id);
		}
	}

	void FResidencyTracker::DrainPending()
	{
		{
			FScopeLock Lock(&PendingCS);
			if (PendingRegister.IsEmpty() && PendingUnregister.IsEmpty())
			{
				return;
			}
			Swap(DrainRegistered, PendingRegister);
			Swap(DrainUnregistered, PendingUnregister);
		}

		int64 ResidentDelta = 0;
		int64 EvictedDelta = 0;
		for (FPageableId Id : DrainRegistered)
		{
			FPageableState& Pageable = GetPageableState(Id);
			Pageable.LastUseTime = Now;
			Pageable.LiveIndex = LivePageables.Add(Id);
			(Pageable.bResident.load(std::memory_order_relaxed) ? ResidentDelta : EvictedDelta) += Pageable.Size;
		}

		for (FPageableId Id : DrainUnregistered)
		{
			FPageableState& Pageable = GetPageableState(Id);
			checkf(Pageable.LiveIndex != MAX_uint32, TEXT("Pageable %u was unregistered twice (EndTracking called twice for the same allocation?)."), Id);
			const FPageableId Last = LivePageables.Last();
			GetPageableState(Last).LiveIndex = Pageable.LiveIndex;
			LivePageables.RemoveAtSwap(Pageable.LiveIndex, EAllowShrinking::No);
			Pageable.LiveIndex = MAX_uint32;
			(Pageable.bResident.load(std::memory_order_relaxed) ? ResidentDelta : EvictedDelta) -= Pageable.Size;
		}

		{
			FScopeLock StatsLock(&StatsCS);
			Stats.ResidentBytes += ResidentDelta;
			Stats.EvictedBytes += EvictedDelta;
			Stats.NumPageables += DrainRegistered.Num() - DrainUnregistered.Num();
		}

		if (DrainUnregistered.Num())
		{
			FScopeLock Lock(&PendingCS);
			FreeIds.Append(DrainUnregistered);
		}

		DrainRegistered.Reset();
		DrainUnregistered.Reset();
	}

	uint64 FResidencyTracker::Prepare(uint32 Queue, TConstArrayView<const FResidencySet*> Sets, uint64 QueueFenceValue)
	{
		checkf(Queue < NumQueues, TEXT("Queue index %u is out of range; the tracker was created for %u queues."), Queue, NumQueues);
		RHI_RESIDENCY_CHECK_NOT_CONCURRENT();

		Now = Backend.GetSeconds();
		DrainPending();
		++PrepareEpoch;

		PageInIds.Reset();
		uint64 MaxPaging = NoPagingWait;
		for (const FResidencySet* Set : Sets)
		{
			for (FPageableId Id : Set->GetPageables())
			{
				FPageableState& Pageable = GetPageableState(Id);
				checkfSlow(Pageable.LiveIndex != MAX_uint32, TEXT("Pageable %u is used by a submission but is no longer registered; it was released while a command list still referenced it."), Id);
				if (Pageable.LastPrepareEpoch == PrepareEpoch)
				{
					continue;
				}
				Pageable.LastPrepareEpoch = PrepareEpoch;
				Pageable.LastUse[Queue] = QueueFenceValue;
				Pageable.LastUseTime = Now;
				Pageable.QueueMask |= 1u << Queue;

				if (Pageable.bResident.load(std::memory_order_relaxed))
				{
					MaxPaging = FMath::Max(MaxPaging, Pageable.PagingValue);
				}
				else
				{
					PageInIds.Add(Id);
				}
			}
		}

		if (PageInIds.Num())
		{
			MaxPaging = FMath::Max(MaxPaging, PageIn());
		}

		TickInternal();

		// Every queue that uses a pageable still paging in waits for it, not just the queue that started the paging.
		if (MaxPaging > LastWaitedPaging[Queue] && MaxPaging > Backend.GetCompletedPagingValue())
		{
			LastWaitedPaging[Queue] = MaxPaging;
			return MaxPaging;
		}
		return NoPagingWait;
	}

	uint64 FResidencyTracker::PageIn()
	{
		uint64 Bytes = 0;
		ObjectScratch.Reset();
		for (FPageableId Id : PageInIds)
		{
			const FPageableState& Pageable = GetPageableState(Id);
			ObjectScratch.Add(Pageable.Object);
			Bytes += Pageable.Size;
		}

		// Counted before paging starts, so a memory query that misses the change (see GetUsageDelta) undercounts rather than double counts.
		// Paging in can't fail: the last resort below pages in over budget.
		UsageDelta.fetch_add(int64(Bytes), std::memory_order_relaxed);
		bool bOverBudget = false;
		TOptional<uint64> PagingValue = Backend.MakeResident(ObjectScratch, Bytes, false);
		if (!PagingValue.IsSet() && Now >= NextPageInTrimTime)
		{
			const bool bFreedAny = TrimIdle(Bytes, PageInMinIdleSeconds) > 0;
			// TrimIdle clobbers ObjectScratch, even when it frees nothing; rebuild the page-in list.
			ObjectScratch.Reset();
			for (FPageableId Id : PageInIds)
			{
				ObjectScratch.Add(GetPageableState(Id).Object);
			}
			if (bFreedAny)
			{
				PagingValue = Backend.MakeResident(ObjectScratch, Bytes, false);
			}
			// Back off when trimming didn't make the page-in fit, so repeated refusals don't rescan and evict every submit.
			if (!PagingValue.IsSet())
			{
				NextPageInTrimTime = Now + TrimRetrySeconds;
			}
		}
		if (!PagingValue.IsSet())
		{
			PagingValue = Backend.MakeResident(ObjectScratch, Bytes, true);
			checkf(PagingValue.IsSet(), TEXT("Making %d pageables (%llu bytes) resident failed with over-budget paging allowed; the backend must fail fatally instead."), ObjectScratch.Num(), Bytes);
			bOverBudget = true;
		}

		for (FPageableId Id : PageInIds)
		{
			FPageableState& Pageable = GetPageableState(Id);
			Pageable.bResident.store(true, std::memory_order_relaxed);
			Pageable.PagingValue = *PagingValue;
		}
		{
			FScopeLock StatsLock(&StatsCS);
			Stats.ResidentBytes += Bytes;
			Stats.EvictedBytes -= Bytes;
			Stats.PagedInBytes += Bytes;
			Stats.NumOverBudget += bOverBudget;
		}
		return *PagingValue;
	}

	void FResidencyTracker::Tick()
	{
		RHI_RESIDENCY_CHECK_NOT_CONCURRENT();
		Now = Backend.GetSeconds();
		DrainPending();
		TickInternal();
	}

	void FResidencyTracker::TickInternal()
	{
		// Back off after every trim, so a sustained over-budget state doesn't rescan every submit.
		if (Now < NextTrimTime)
		{
			return;
		}

		const uint64 Excess = bEvictIdle.load(std::memory_order_relaxed) ? MAX_uint64 : GetBytesOverBudget();
		if (Excess)
		{
			TrimIdle(Excess, MinIdleSeconds);
			NextTrimTime = Now + TrimRetrySeconds;
		}
	}

	uint64 FResidencyTracker::GetBytesOverBudget() const
	{
		const uint64 CurrentBudget = Budget.load(std::memory_order_relaxed);
		if (CurrentBudget == 0)
		{
			return 0;
		}
		// Usage before delta, pairing with SetMemoryInfo's release store.
		const int64 OsUsage = int64(ProcessUsage.load(std::memory_order_acquire));
		const int64 Usage = OsUsage + UsageDelta.load(std::memory_order_relaxed);
		const int64 Target = int64(double(CurrentBudget) * (1.0 - BudgetHeadroom));
		return Usage > Target ? uint64(Usage - Target) : 0;
	}

	uint64 FResidencyTracker::TrimIdle(uint64 BytesToFree, double MinIdle)
	{
		if (BytesToFree == 0)
		{
			return 0;
		}

		uint64 Completed[MaxQueues] = {};
		for (uint32 Queue = 0; Queue < NumQueues; ++Queue)
		{
			Completed[Queue] = CompletedFence[Queue].load(std::memory_order_acquire);
		}

		TrimScratch.Reset();
		for (FPageableId Id : LivePageables)
		{
			const FPageableState& Pageable = GetPageableState(Id);
			if (!Pageable.bResident.load(std::memory_order_relaxed) || Now - Pageable.LastUseTime < MinIdle)
			{
				continue;
			}

			bool bIdle = true;
			for (uint32 Mask = Pageable.QueueMask; Mask; Mask &= Mask - 1)
			{
				const uint32 Queue = FMath::CountTrailingZeros(Mask);
				bIdle &= Pageable.LastUse[Queue] <= Completed[Queue];
			}
			if (bIdle)
			{
				TrimScratch.Add(Id);
			}
		}

		if (TrimScratch.IsEmpty())
		{
			return 0;
		}

		if (BytesToFree != MAX_uint64)
		{
			TrimScratch.Sort([this](FPageableId A, FPageableId B) { return GetPageableState(A).LastUseTime < GetPageableState(B).LastUseTime; });
		}

		uint64 Freed = 0;
		ObjectScratch.Reset();
		int32 NumToEvict = 0;
		{
			FScopeLock EvictLock(&EvictCS);
			for (int32 Index = 0; Index < TrimScratch.Num() && Freed < BytesToFree; ++Index)
			{
				const FPageableState& Pageable = GetPageableState(TrimScratch[Index]);
				if (Pageable.Object)
				{
					ObjectScratch.Add(Pageable.Object);
					Freed += Pageable.Size;
					TrimScratch[NumToEvict++] = TrimScratch[Index];
				}
			}
			if (NumToEvict)
			{
				Backend.Evict(ObjectScratch);
			}
			// Still under EvictCS, so a concurrent Unregister sees these as evicted and doesn't subtract them again.
			for (int32 Index = 0; Index < NumToEvict; ++Index)
			{
				GetPageableState(TrimScratch[Index]).bResident.store(false, std::memory_order_relaxed);
			}
			UsageDelta.fetch_sub(int64(Freed), std::memory_order_relaxed);
		}

		{
			FScopeLock StatsLock(&StatsCS);
			Stats.ResidentBytes -= Freed;
			Stats.EvictedBytes += Freed;
			Stats.TrimmedBytes += Freed;
		}
		return Freed;
	}

	void FResidencyTracker::SetCompletedFenceValue(uint32 Queue, uint64 Value)
	{
		checkf(Queue < NumQueues, TEXT("Queue index %u is out of range; the tracker was created for %u queues."), Queue, NumQueues);
		CompletedFence[Queue].store(Value, std::memory_order_release);
	}

	int64 FResidencyTracker::GetUsageDelta() const
	{
		return UsageDelta.load(std::memory_order_relaxed);
	}

	void FResidencyTracker::SetMemoryInfo(uint64 InBudget, uint64 InProcessUsage, int64 UsageDeltaAtQuery)
	{
		// Update the delta before the usage, so a reader in between sees usage briefly too low rather than too high.
		UsageDelta.fetch_sub(UsageDeltaAtQuery, std::memory_order_relaxed);
		ProcessUsage.store(InProcessUsage, std::memory_order_release);
		Budget.store(InBudget, std::memory_order_relaxed);
	}

	void FResidencyTracker::SetEvictIdle(bool bEnable)
	{
		bEvictIdle.store(bEnable, std::memory_order_relaxed);
	}

	bool FResidencyTracker::IsResident(FPageableId Id) const
	{
		// Lock-free: state chunks are never moved or freed, and bResident is atomic.
		return Id != InvalidPageableId && GetPageableState(Id).bResident.load(std::memory_order_relaxed);
	}

	FResidencyStats FResidencyTracker::GetStats() const
	{
		FScopeLock StatsLock(&StatsCS);
		return Stats;
	}
}

#undef RHI_RESIDENCY_CHECK_NOT_CONCURRENT
