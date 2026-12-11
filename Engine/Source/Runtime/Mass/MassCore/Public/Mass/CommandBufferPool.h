// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Mass/EntityMacros.h"
#include "Math/NumericLimits.h"
#include "Misc/MTTransactionallySafeAccessDetector.h"
#include "Misc/TransactionallySafeRWLock.h"
#include "Templates/SharedPointer.h"
#if WITH_MASSENTITY_DEBUG
#include <atomic>
#endif // WITH_MASSENTITY_DEBUG

#define UE_API MASSCORE_API

struct FMassCommandBuffer;

namespace UE::Mass
{
	/**
	 * A thread-safe recycling pool of FMassCommandBuffer instances, sparing a fresh buffer object per processor
	 * task. Only the buffer object is recycled - the commands in it are moved out and consumed by the flushing
	 * code every cycle.
	 * Buffers are acquired via FScopedCommandBuffer, or - for hosts that cannot merge the commands out before
	 * releasing - by FAccumulatingCommandBufferPool below, which drives the private entry points directly. An
	 * acquired buffer is empty and bound to the acquiring thread, and by the time it comes back it must be empty
	 * again (move the commands out first, see FMassCommandBuffer::MoveAppend) and referenced by nothing else.
	 * Either violation asserts where DO_CHECK is enabled; where that compiles out the buffer is dropped rather
	 * than recycled, and is destroyed along with any unflushed commands once its last reference goes.
	 */
	struct FCommandBufferPool
	{
		FCommandBufferPool() = default;

#if WITH_MASSENTITY_DEBUG
		~FCommandBufferPool()
		{
			ensureMsgf(DebugLiveHandleCount.load(std::memory_order_relaxed) == 0
				, TEXT("Destroying a command buffer pool while %d scoped buffer(s) are still alive - they would release into a destroyed pool")
				, DebugLiveHandleCount.load(std::memory_order_relaxed));
		}
#endif // WITH_MASSENTITY_DEBUG

		// a pooled buffer must be referenced by nothing but its pool, which copying or moving would break
		FCommandBufferPool(const FCommandBufferPool&) = delete;
		FCommandBufferPool& operator=(const FCommandBufferPool&) = delete;
		FCommandBufferPool(FCommandBufferPool&&) = delete;
		FCommandBufferPool& operator=(FCommandBufferPool&&) = delete;

		/**
		 * RAII handle to a pooled command buffer. The buffer is bound to the constructing thread, so only that
		 * thread may push commands to it. Copies of the shared pointer exposed via GetCommandBuffer must not
		 * outlive the handle - the buffer has to be unreferenced when the handle hands it back.
		 */
		struct FScopedCommandBuffer final
		{
			UE_API explicit FScopedCommandBuffer(FCommandBufferPool& InPool);
			UE_API ~FScopedCommandBuffer();

			FScopedCommandBuffer(const FScopedCommandBuffer&) = delete;
			FScopedCommandBuffer& operator=(const FScopedCommandBuffer&) = delete;
			FScopedCommandBuffer(FScopedCommandBuffer&&) = delete;
			FScopedCommandBuffer& operator=(FScopedCommandBuffer&&) = delete;

			/** Copies of the returned pointer must not outlive this handle (see the class comment). */
			const TSharedPtr<FMassCommandBuffer>& GetCommandBuffer() const
			{
				return CommandBuffer;
			}

		private:
			FCommandBufferPool& Pool;
			TSharedPtr<FMassCommandBuffer> CommandBuffer;
		};

		/** Initial value of the recycling cap. */
		static constexpr int32 DefaultMaxPooledBuffers = 64;

		/** Hard ceiling for the recycling cap. A run demanding more than this destroys the excess on release. */
		static constexpr int32 MaxPooledBuffersCeiling = DefaultMaxPooledBuffers * 16;

#if WITH_MASSENTITY_DEBUG
		/**
		 * Test support: write-locks the pool for its lifetime, forcing every Acquire - from any thread,
		 * including this scope's own, the try-lock being non-reentrant - into the lock-contention fallback.
		 * While an instance is alive releasing a buffer blocks on any thread and deadlocks on the scope's own,
		 * so hand buffers back only once the scope is gone.
		 */
		struct FDebugPoolLockScope final
		{
			explicit FDebugPoolLockScope(FCommandBufferPool& InPool)
				: Pool(InPool)
			{
				Pool.PoolLock.WriteLock();
			}
			~FDebugPoolLockScope()
			{
				Pool.PoolLock.WriteUnlock();
			}

			FDebugPoolLockScope(const FDebugPoolLockScope&) = delete;
			FDebugPoolLockScope& operator=(const FDebugPoolLockScope&) = delete;

		private:
			FCommandBufferPool& Pool;
		};

		/** Number of Acquire calls that fell back to allocating because the pool lock was contended. */
		int32 DebugGetContentionMissCount() const
		{
			return DebugContentionMissCount.load(std::memory_order_relaxed);
		}

		/**
		 * Number of buffers currently held. Unsynchronized: only meaningful while nothing is touching the pool
		 * concurrently.
		 */
		int32 DebugGetPooledBufferCount() const
		{
			return Pool.Num();
		}
#endif // WITH_MASSENTITY_DEBUG

	private:
		friend struct FAccumulatingCommandBufferPool;

		/**
		 * Pops a buffer, or creates one if the pool is empty or its lock is not immediately available. The
		 * returned buffer is bound to the calling thread, so only that thread may push commands to it.
		 */
		UE_API TSharedPtr<FMassCommandBuffer> Acquire();

		/**
		 * Hands InCommandBuffer back for reuse. It must be empty and unaliased - violations assert where
		 * DO_CHECK is enabled, and the buffer is dropped rather than recycled either way.
		 */
		UE_API void Release(TSharedPtr<FMassCommandBuffer>&& InCommandBuffer);

		/**
		 * Batched Release, taking PoolLock once for the range, and the only path that raises the recycling cap.
		 * Every element is consumed, recycled or destroyed.
		 *
		 * The cap grows to the pool's occupancy plus the batch's eligible count - pre-pass survivors, which the
		 * locked uniqueness re-check can still turn away without lowering it again - clamped to
		 * MaxPooledBuffersCeiling and never shrinking. Sizing it on the batch alone would under-count, since
		 * Acquire allocates on a lock-contention miss rather than blocking, so a run can leave buffers pooled
		 * and still hand back a full set. The standing trade is that a pool already larger than demand keeps
		 * ratcheting rather than settling on the demand figure; there is no decay or trim step yet.
		 */
		UE_API void ReleaseRange(TArrayView<TSharedPtr<FMassCommandBuffer>> InOutCommandBuffers);

	private:
		FTransactionallySafeRWLock PoolLock;
		TArray<TSharedPtr<FMassCommandBuffer>> Pool;
		/** Buffers handed back while the pool holds this many are destroyed. Only ReleaseRange raises it. */
		int32 MaxPooledBuffers = DefaultMaxPooledBuffers;

#if WITH_MASSENTITY_DEBUG
		std::atomic<int32> DebugContentionMissCount{0};
		/** FScopedCommandBuffer instances currently holding a buffer of this pool. */
		std::atomic<int32> DebugLiveHandleCount{0};
#endif // WITH_MASSENTITY_DEBUG
	};

	/**
	 * A pool variant for hosts that cannot hand buffers back empty: workers acquire buffers, fill them, and
	 * hand them back still-full via AddToPendingMerge; DrainTo then merges the accumulated commands into one
	 * target buffer and returns the emptied buffers to the recycling pool. Prefer plain FCommandBufferPool with
	 * FScopedCommandBuffer wherever the owner can merge the commands out before releasing.
	 * Handed-over buffers stay parked until the next DrainTo, so acquisition within a run draws on buffers
	 * recycled by previous runs or allocates; still-pending buffers are not reused mid-run. To keep that from
	 * making high-concurrency runs allocate every time, the recycling cap ratchets upward and never shrinks, up
	 * to MaxPooledBuffersCeiling - the pool retains up to that many buffer objects for its lifetime.
	 */
	struct FAccumulatingCommandBufferPool
	{
#if WITH_MASSENTITY_DEBUG
		~FAccumulatingCommandBufferPool()
		{
			ensureMsgf(DebugOutstandingAcquireCount.load(std::memory_order_relaxed) == 0
				, TEXT("Destroying an accumulating command buffer pool while %d acquired buffer(s) were never handed back")
				, DebugOutstandingAcquireCount.load(std::memory_order_relaxed));
			ensureMsgf(PendingMergeBuffers.IsEmpty() && DrainScratchBuffers.IsEmpty()
				, TEXT("Destroying an accumulating command buffer pool while %d handed-over buffer(s) were never drained - ")
					TEXT("any commands they still hold will be discarded")
				, PendingMergeBuffers.Num() + DrainScratchBuffers.Num());
		}

		/** Unsynchronized, like the accessor it forwards to: read it only once the run's producers are done. */
		int32 DebugGetPooledBufferCount() const
		{
			return RecyclingPool.DebugGetPooledBufferCount();
		}
#endif // WITH_MASSENTITY_DEBUG

		/**
		 * Pops a recycled buffer or allocates one (see FCommandBufferPool::Acquire). Every acquired buffer is
		 * expected back via AddToPendingMerge.
		 */
		UE_API TSharedPtr<FMassCommandBuffer> Acquire();

		/**
		 * Hands a buffer, typically still holding commands, over for a later DrainTo. Thread-safe. The buffer may
		 * still be transiently referenced elsewhere at this point, but must be unaliased by the time DrainTo
		 * recycles it; one that is not asserts where DO_CHECK is enabled and is dropped rather than recycled
		 * where that compiles out. Its commands have already been merged either way.
		 * @param InProducerSortKey This buffer's position in DrainTo's merge order (see DrainTo).
		 *	Producers without a meaningful key keep the default, merging after every keyed buffer, in hand-over order.
		 */
		UE_API void AddToPendingMerge(TSharedPtr<FMassCommandBuffer>&& InCommandBuffer, int32 InProducerSortKey = MAX_int32);

		/**
		 * Moves the commands of every pending buffer into TargetBuffer, sorted by ascending producer key (stable,
		 * so equal-key buffers keep hand-over order), then returns the emptied buffers to the recycling pool.
		 * Determinism holds only between keys: buffers sharing one key merge in completion order, not sort order -
		 * as with a processor and each of its parallel chunks under one key.
		 * It also holds only within one process: each buffer's commands merge in command type index order, which
		 * FMassBatchedCommand assigns on first use, and Flush's per-group sort is stable, so different command types in one
		 * group can replay in another order in another process.
		 * TargetBuffer's own pre-existing commands are unaffected by this sort.
		 *
		 * Callers must ensure every AddToPendingMerge producer has finished first: a buffer handed over after
		 * the drain has taken the pending list stays parked, so its commands apply with a later run's flush
		 * against entity state this run has already changed, and are lost with the pool if no drain follows.
		 * FProcessingQueue satisfies this by task ordering rather than by any wait on the buffers.
		 * Where WITH_MASSENTITY_DEBUG is enabled the drain reports a buffer acquired and never handed over. That
		 * is a necessary condition only: the count drops on hand-over, so it cannot see a buffer handed over
		 * while a worker still aliases it.
		 * Drains must not overlap - they share the scratch storage. Detected where ENABLE_MT_DETECTOR is on.
		 */
		UE_API void DrainTo(FMassCommandBuffer& TargetBuffer);

	private:
		FCommandBufferPool RecyclingPool;

		/** A buffer awaiting DrainTo, paired with the producer key it merges under. */
		struct FPendingMergeEntry
		{
			TSharedPtr<FMassCommandBuffer> CommandBuffer;
			int32 ProducerSortKey = MAX_int32;
		};

		FTransactionallySafeRWLock PendingLock;
		TArray<FPendingMergeEntry> PendingMergeBuffers;
		/** Drain-time working set, persistent so neither it nor the pending list reallocates at steady state. */
		TArray<FPendingMergeEntry> DrainScratchBuffers;
		/** Drain-time recycling batch, persistent for the same reason; always emptied before DrainTo returns. */
		TArray<TSharedPtr<FMassCommandBuffer>> ReleaseScratchBuffers;
		UE_MT_DECLARE_TS_RW_ACCESS_DETECTOR(DrainAccessDetector);

#if WITH_MASSENTITY_DEBUG
		/** Buffers handed out by Acquire and not yet handed back via AddToPendingMerge. */
		std::atomic<int32> DebugOutstandingAcquireCount{0};
#endif // WITH_MASSENTITY_DEBUG
	};
} // namespace UE::Mass

#undef UE_API
