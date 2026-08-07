// Copyright Epic Games, Inc. All Rights Reserved.

#include "Mass/CommandBufferPool.h"
#include "AutoRTFM.h"
#include "Mass/CommandBuffer.h"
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
		// the pooled buffer could have been created on any thread; bind it to the calling thread since that is
		// the only thread allowed to push commands to it
		CommandBuffer->ForceUpdateCurrentThreadID();
		return CommandBuffer;
	}

#if WITH_MASSENTITY_DEBUG
	UE_AUTORTFM_OPEN
	{
		++DebugContentionMissCount;
	};
#endif // WITH_MASSENTITY_DEBUG
	// the pool's lock isn't immediately available (whoever holds it); create a new buffer rather than block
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

	// never recycle an invalid, non-empty, or still-referenced buffer - the checks above make such violations loud
	// where DO_CHECK is enabled; dropping the reference here keeps the pool sound where it compiles out
	// (a non-empty buffer expires with its unflushed commands, like pre-pooling per-task buffers, while an aliased
	// one lives on with its remaining owners)
	if (InCommandBuffer.IsValid() == false || InCommandBuffer->HasPendingCommands() || InCommandBuffer.IsUnique() == false)
	{
		InCommandBuffer.Reset();
		return;
	}

	{
		UE::TWriteScopeLock ScopeLock(PoolLock);
		if (Pool.Num() < MaxPooledBuffers)
		{
			// no double-insertion check needed: the uniqueness guard above proves the pool holds no reference
			// to this buffer
			Pool.Add(MoveTemp(InCommandBuffer));
			return;
		}
	}
	// beyond the cap - consume and destroy the buffer here (outside the lock) rather than leaving its fate to the caller
	InCommandBuffer.Reset();
}

} // namespace UE::Mass
