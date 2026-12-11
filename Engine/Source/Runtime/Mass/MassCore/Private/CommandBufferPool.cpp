// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Mass/CommandBufferPool.h"
#include "Algo/StableSort.h"
#include "AutoRTFM.h"
#include "Mass/CommandBuffer.h"
#include "Mass/TestableEnsures.h"
#include "Misc/ScopeRWLock.h"

namespace UE::Mass
{

//-----------------------------------------------------------------------------
// FCommandBufferPool::FScopedCommandBuffer
//-----------------------------------------------------------------------------
FCommandBufferPool::FScopedCommandBuffer::FScopedCommandBuffer(FCommandBufferPool& InPool)
	: Pool(InPool)
	, CommandBuffer(InPool.Acquire())
{
#if WITH_MASSENTITY_DEBUG
	UE_AUTORTFM_OPEN
	{
		++Pool.DebugLiveHandleCount;
	};
#endif // WITH_MASSENTITY_DEBUG
}

FCommandBufferPool::FScopedCommandBuffer::~FScopedCommandBuffer()
{
	Pool.Release(MoveTemp(CommandBuffer));
#if WITH_MASSENTITY_DEBUG
	UE_AUTORTFM_OPEN
	{
		--Pool.DebugLiveHandleCount;
	};
#endif // WITH_MASSENTITY_DEBUG
}

//-----------------------------------------------------------------------------
// FCommandBufferPool
//-----------------------------------------------------------------------------
TSharedPtr<FMassCommandBuffer> FCommandBufferPool::Acquire()
{
	if (PoolLock.TryWriteLock())
	{
		if (Pool.IsEmpty())
		{
			PoolLock.WriteUnlock();
			return MakeShared<FMassCommandBuffer>();
		}

		TSharedPtr<FMassCommandBuffer> CommandBuffer = Pool.Pop(EAllowShrinking::No);
		PoolLock.WriteUnlock();
		// a pooled buffer could have been created on any thread, and only its bound thread may push to it
		CommandBuffer->ForceUpdateCurrentThreadID();
		return CommandBuffer;
	}

#if WITH_MASSENTITY_DEBUG
	UE_AUTORTFM_OPEN
	{
		++DebugContentionMissCount;
	};
#endif // WITH_MASSENTITY_DEBUG
	// allocate rather than block on the contended lock
	return MakeShared<FMassCommandBuffer>();
}

void FCommandBufferPool::Release(TSharedPtr<FMassCommandBuffer>&& InCommandBuffer)
{
	check(InCommandBuffer.IsValid());
	checkf(InCommandBuffer->HasPendingCommands() == false
		, TEXT("Only empty command buffers can be returned to the pool. Move the commands out first (see FMassCommandBuffer::MoveAppend)."));
	checkf(InCommandBuffer.IsUnique()
		, TEXT("The command buffer being returned to the pool is still referenced elsewhere. ")
			TEXT("Recycling it would hand the buffer to another thread while aliased."));

	// keeps the pool sound where the checks above compile out
	if (InCommandBuffer.IsValid() == false || InCommandBuffer->HasPendingCommands() || InCommandBuffer.IsUnique() == false)
	{
		InCommandBuffer.Reset();
		return;
	}

	{
		UE::TWriteScopeLock ScopeLock(PoolLock);
		if (Pool.Num() < MaxPooledBuffers)
		{
			Pool.Add(MoveTemp(InCommandBuffer));
			return;
		}
	}
	InCommandBuffer.Reset();
}

void FCommandBufferPool::ReleaseRange(TArrayView<TSharedPtr<FMassCommandBuffer>> InOutCommandBuffers)
{
	// eligibility outside the lock: none of these checks read pool state
	int32 EligibleCount = 0;
	for (TSharedPtr<FMassCommandBuffer>& CommandBuffer : InOutCommandBuffers)
	{
		check(CommandBuffer.IsValid());
		checkf(CommandBuffer->HasPendingCommands() == false
			, TEXT("Only empty command buffers can be returned to the pool. Move the commands out first (see FMassCommandBuffer::MoveAppend)."));
		checkf(CommandBuffer.IsUnique()
			, TEXT("The command buffer being returned to the pool is still referenced elsewhere. ")
				TEXT("Recycling it would hand the buffer to another thread while aliased."));

		// reachable only where the fatal checks above compile out
		if (CommandBuffer.IsValid() == false || CommandBuffer->HasPendingCommands() || CommandBuffer.IsUnique() == false)
		{
			CommandBuffer.Reset();
			continue;
		}
		++EligibleCount;
	}

	if (EligibleCount > 0)
	{
		UE::TWriteScopeLock ScopeLock(PoolLock);

		// deliberately a transactional write, unlike the debug counters: on abort the cap has to roll back with
		// the Pool contents it authorized
		MaxPooledBuffers = FMath::Max(MaxPooledBuffers, FMath::Min(Pool.Num() + EligibleCount, MaxPooledBuffersCeiling));
		// sized to what this batch can admit; reserving the ratcheted cap would pin the array at ceiling size
		Pool.Reserve(FMath::Min(Pool.Num() + EligibleCount, MaxPooledBuffers));

		for (TSharedPtr<FMassCommandBuffer>& CommandBuffer : InOutCommandBuffers)
		{
			if (CommandBuffer.IsValid() == false)
			{
				continue;
			}
			if (Pool.Num() >= MaxPooledBuffers)
			{
				break;
			}
			// live in every build, unlike the pre-pass drop: the eligibility pass runs unlocked over the whole
			// batch, so an alias can appear in the O(batch) window between judging a buffer and inserting it
			if (CommandBuffer.IsUnique() == false)
			{
				continue;
			}
			Pool.Add(MoveTemp(CommandBuffer));
		}
	}

	// whatever the cap would not admit is destroyed outside the lock
	for (TSharedPtr<FMassCommandBuffer>& CommandBuffer : InOutCommandBuffers)
	{
		CommandBuffer.Reset();
	}
}

//-----------------------------------------------------------------------------
// FAccumulatingCommandBufferPool
//-----------------------------------------------------------------------------
#if WITH_MASSENTITY_DEBUG
namespace
{
	/**
	 * Registers an abort-time adjustment undoing an open (non-transactional) change of AppliedDelta to Counter.
	 * Skipped for a counter on the aborting transaction's own stack: abort handlers run after the memory rollback,
	 * so that storage may already have been reused, and there is nothing to compensate once the counter is gone
	 * with its owner. The skip covers the counter's own storage only, not an owner the unwind destroys.
	 */
	void CompensateOpenCounterChangeOnAbort(std::atomic<int32>* Counter, const int32 AppliedDelta)
	{
		if (AutoRTFM::IsOnCurrentTransactionStack(Counter))
		{
			return;
		}
		UE_AUTORTFM_ONABORT(Counter, AppliedDelta)
		{
			*Counter -= AppliedDelta;
		};
	}
}
#endif // WITH_MASSENTITY_DEBUG

TSharedPtr<FMassCommandBuffer> FAccumulatingCommandBufferPool::Acquire()
{
	TSharedPtr<FMassCommandBuffer> CommandBuffer = RecyclingPool.Acquire();
#if WITH_MASSENTITY_DEBUG
	// open so it survives a rollback, compensated because the acquisition it counts does not
	UE_AUTORTFM_OPEN
	{
		++DebugOutstandingAcquireCount;
	};
	CompensateOpenCounterChangeOnAbort(&DebugOutstandingAcquireCount, +1);
#endif // WITH_MASSENTITY_DEBUG
	return CommandBuffer;
}

void FAccumulatingCommandBufferPool::AddToPendingMerge(TSharedPtr<FMassCommandBuffer>&& InCommandBuffer, const int32 InProducerSortKey)
{
	check(InCommandBuffer.IsValid());
	if (InCommandBuffer.IsValid() == false)
	{
		// the acquisition still has to be discounted, or it reads as a permanent leak on a buffer nothing holds
#if WITH_MASSENTITY_DEBUG
		UE_AUTORTFM_OPEN
		{
			--DebugOutstandingAcquireCount;
		};
		CompensateOpenCounterChangeOnAbort(&DebugOutstandingAcquireCount, -1);
#endif // WITH_MASSENTITY_DEBUG
		return;
	}

	{
		UE::TWriteScopeLock ScopeLock(PendingLock);
		checkSlow(PendingMergeBuffers.ContainsByPredicate(
			[&InCommandBuffer](const FPendingMergeEntry& Entry)
			{
				return Entry.CommandBuffer == InCommandBuffer;
			}) == false);
		PendingMergeBuffers.Add({ MoveTemp(InCommandBuffer), InProducerSortKey });
	}

#if WITH_MASSENTITY_DEBUG
	// after the parking, so the counter never understates what is outstanding
	UE_AUTORTFM_OPEN
	{
		--DebugOutstandingAcquireCount;
	};
	CompensateOpenCounterChangeOnAbort(&DebugOutstandingAcquireCount, -1);
#endif // WITH_MASSENTITY_DEBUG
}

void FAccumulatingCommandBufferPool::DrainTo(FMassCommandBuffer& TargetBuffer)
{
	UE_MT_SCOPED_WRITE_ACCESS(DrainAccessDetector);

#if WITH_MASSENTITY_DEBUG
	// read in the open because an atomic touched inside an AutoRTFM transaction is a reported hazard, and read
	// once so the count reported below is the one that tripped the check
	int32 OutstandingAcquisitions = 0;
	UE_AUTORTFM_OPEN
	{
		OutstandingAcquisitions = DebugOutstandingAcquireCount.load(std::memory_order_relaxed);
	};
	// testable so a test can drive this path, and so one violation does not latch the check off process-wide
	testableEnsureMsgf(OutstandingAcquisitions == 0
		, "Draining an accumulating command buffer pool while %d buffer(s) are still acquired - their "
			"commands will apply a run late. The host is missing a wait: the drain is running before every "
			"producer's hand-over, which task nesting or an explicit Wait is supposed to order before it"
		, OutstandingAcquisitions);
#endif // WITH_MASSENTITY_DEBUG

	{
		UE::TWriteScopeLock ScopeLock(PendingLock);
		// swapping keeps both allocations alive across drains, so the steady state allocates nothing
		Swap(PendingMergeBuffers, DrainScratchBuffers);
	}

	// stable, so buffers with equal keys keep hand-over order
	Algo::StableSortBy(DrainScratchBuffers, &FPendingMergeEntry::ProducerSortKey);

	// every buffer is merged before any is recycled
	ReleaseScratchBuffers.Reserve(DrainScratchBuffers.Num());
	for (FPendingMergeEntry& Entry : DrainScratchBuffers)
	{
		TargetBuffer.MoveAppend(*Entry.CommandBuffer);
		ReleaseScratchBuffers.Add(MoveTemp(Entry.CommandBuffer));
	}
	RecyclingPool.ReleaseRange(ReleaseScratchBuffers);
	ReleaseScratchBuffers.Reset();
	DrainScratchBuffers.Reset();
}

} // namespace UE::Mass
