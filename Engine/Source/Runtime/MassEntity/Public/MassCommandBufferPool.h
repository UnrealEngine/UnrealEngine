// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Mass/EntityMacros.h"
#include "Misc/TransactionallySafeRWLock.h"
#include "Templates/SharedPointer.h"
#if WITH_MASSENTITY_DEBUG
#include <atomic>
#endif // WITH_MASSENTITY_DEBUG

#define UE_API MASSENTITY_API

struct FMassCommandBuffer;

namespace UE::Mass
{
	/**
	 * A thread-safe recycling pool of FMassCommandBuffer instances, used to avoid allocating a fresh buffer object
	 * for every processor task. Note that only the buffer object itself gets recycled - the commands accumulated in
	 * a buffer are moved out and consumed by the flushing code every cycle, so per-command allocations are unaffected
	 * by the pooling.
	 * Buffers are acquired via FScopedCommandBuffer, which hands the buffer back to the pool when it goes out of
	 * scope. Acquired buffers are empty and accept commands pushed from the acquiring thread. By the time a buffer
	 * is handed back it is required to be empty again (the owning code moves the accumulated commands out first, see
	 * FMassCommandBuffer::MoveAppend) and unreferenced by anything other than the handle. Violating either
	 * requirement is a programming error that asserts where DO_CHECK is enabled; where it compiles out, the
	 * pool protects itself by refusing to recycle such buffers and dropping its reference instead: the buffer, along
	 * with any unflushed commands, gets destroyed once its last reference is gone - immediately for an unaliased
	 * buffer (matching the fate of per-task buffers before pooling), or whenever the remaining owners let go
	 * otherwise. Either way the buffer never enters the pool.
	 * Note that FProcessingQueue hosts its own combined recycle-and-accumulate buffer pool (see
	 * FProcessingQueue::GetOrCreateCommandBuffer); the two could be unified once command accumulation is separated
	 * from buffer recycling on the queue's side.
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

		// copying is not supported - it would alias every pooled buffer across two pools, breaking the invariant
		// that pooled buffers are unreferenced by anything but their pool
		FCommandBufferPool(const FCommandBufferPool&) = delete;
		FCommandBufferPool& operator=(const FCommandBufferPool&) = delete;
		FCommandBufferPool(FCommandBufferPool&&) = delete;
		FCommandBufferPool& operator=(FCommandBufferPool&&) = delete;

		/**
		 * RAII handle to a pooled command buffer: acquires a buffer from the pool on construction and hands it back
		 * on destruction. The buffer is bound to the constructing thread, meaning commands can only be pushed to it
		 * from that thread. Note that copies of the shared pointer exposed via GetCommandBuffer must not outlive the
		 * handle - the buffer is required to be unreferenced by the time the handle hands it back to the pool.
		 */
		struct FScopedCommandBuffer final
		{
			UE_API explicit FScopedCommandBuffer(FCommandBufferPool& InPool);
			UE_API ~FScopedCommandBuffer();

			FScopedCommandBuffer(const FScopedCommandBuffer&) = delete;
			FScopedCommandBuffer& operator=(const FScopedCommandBuffer&) = delete;
			FScopedCommandBuffer(FScopedCommandBuffer&&) = delete;
			FScopedCommandBuffer& operator=(FScopedCommandBuffer&&) = delete;

			/**
			 * Grants access to the held buffer. Copies of the returned shared pointer must not be retained past this
			 * handle's lifetime (see the class comment).
			 */
			const TSharedPtr<FMassCommandBuffer>& GetCommandBuffer() const
			{
				return CommandBuffer;
			}

		private:
			FCommandBufferPool& Pool;
			TSharedPtr<FMassCommandBuffer> CommandBuffer;
		};

		/** Bounds pool growth after contention spikes; buffers handed back beyond the cap are simply destroyed. */
		static constexpr int32 MaxPooledBuffers = 64;

#if WITH_MASSENTITY_DEBUG
		/**
		 * Test support: write-locks the pool for its lifetime, deterministically forcing Acquire calls - from any
		 * thread, including the scope's own, since the try-lock is non-reentrant - into the lock-contention
		 * fallback. Note that while an instance is alive, releasing a buffer blocks on any thread - and deadlocks
		 * outright on the scope's own thread - so hand buffers back only after the lock scope is gone.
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

		/**
		 * Number of Acquire calls that fell back to allocating a new buffer due to pool lock contention.
		 * Test support - lets tests assert that concurrent acquisition genuinely exercised the fallback path.
		 */
		int32 DebugGetContentionMissCount() const
		{
			return DebugContentionMissCount.load(std::memory_order_relaxed);
		}

		/**
		 * Number of buffers currently held by the pool. Test support - not synchronized, only meaningful while
		 * nothing is accessing the pool concurrently.
		 */
		int32 DebugGetPooledBufferCount() const
		{
			return Pool.Num();
		}
#endif // WITH_MASSENTITY_DEBUG

	private:
		friend FScopedCommandBuffer;

		/**
		 * Pops a buffer from the pool, or creates a new one if the pool is empty or its lock cannot be acquired
		 * immediately (regardless of which thread holds it). The returned buffer is bound to the calling thread,
		 * meaning commands can only be pushed to it from that thread.
		 */
		UE_API TSharedPtr<FMassCommandBuffer> Acquire();

		/**
		 * Hands InCommandBuffer over to the pool for future reuse. The buffer is required to be empty and unaliased -
		 * violations assert where DO_CHECK is enabled, and the offending buffer is never recycled: the pool
		 * drops its reference, destroying the buffer (unflushed commands included) when no other references remain.
		 */
		UE_API void Release(TSharedPtr<FMassCommandBuffer>&& InCommandBuffer);

		FTransactionallySafeRWLock PoolLock;
		TArray<TSharedPtr<FMassCommandBuffer>> Pool;

#if WITH_MASSENTITY_DEBUG
		std::atomic<int32> DebugContentionMissCount{0};
		/** Number of FScopedCommandBuffer instances currently holding a buffer of this pool - lets the destructor
		 *  detect handles outliving the pool's owner. */
		std::atomic<int32> DebugLiveHandleCount{0};
#endif // WITH_MASSENTITY_DEBUG
	};
} // namespace UE::Mass

#undef UE_API
