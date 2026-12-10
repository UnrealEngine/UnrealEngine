// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if UE_AUTORTFM

#include "Transaction.h"
#include "AutoRTFM.h"
#include "TransactionInlines.h"

#include "CallNestInlines.h"
#include "ContextInlines.h"
#include "HitSet.h"
#include "MetricsPriv.h"
#include "Sanitizer.h"
#include "Utils.h"

#include <atomic>
#include <cstdint>

namespace AutoRTFM
{

void FTransaction::Resurrect(FContext* const InContext)
{
	// Assign transaction IDs across all threads.
	static std::atomic<TransactionID> NextID = 1;

	AUTORTFM_ASSERT(!IsActive())
	AUTORTFM_ASSERT_DEBUG(IsFresh());
	Context = InContext;
	Parent = nullptr;
	bIsInAllocateFn = false;
	ID = NextID.fetch_add(1, std::memory_order_relaxed);
}

void FTransaction::Suppress()
{
	AUTORTFM_ASSERT(IsActive())
	Context = nullptr;
	CommitTasks.Reset();
	PreAbortTasks.Reset();
	AbortTasks.Reset();

	HitSet.Reset();
	NewMemoryTracker.Reset();
	WriteLog.Reset();

	DeferredPopOnCommitHandlers.Reset();
	DeferredPopOnAbortHandlers.Reset();
	DeferredPopAllOnCommitHandlers.Reset();
	DeferredPopAllOnAbortHandlers.Reset();

	ID = 0;

	bIsInAllocateFn = false;

	AUTORTFM_ASSERT_DEBUG(IsFresh());
}

FTransaction** FTransaction::GetIntrusiveAddress()
{
	return &Parent;
}

FTransaction::FTransaction(FContext* InContext)
	: CommitTasks(InContext->GetTaskPool())
	, PreAbortTasks(InContext->GetTaskPool())
	, AbortTasks(InContext->GetTaskPool())
{
	Resurrect(InContext);
}

void FTransaction::Initialize(FTransaction* InParent, FStackRange InStackRange)
{
	Parent = InParent;
	StackRange = InStackRange;
	AUTORTFM_SANITIZER_ONLY(Sanitizer::StartTransaction(ID, StackRange));
}

bool FTransaction::IsFresh() const
{
	return HitSet.IsEmpty() && NewMemoryTracker.IsEmpty() && WriteLog.IsEmpty() && CommitTasks.IsEmpty() && PreAbortTasks.IsEmpty()
		&& AbortTasks.IsEmpty() && DeferredPopOnCommitHandlers.IsEmpty() && DeferredPopOnAbortHandlers.IsEmpty()
		&& DeferredPopAllOnCommitHandlers.IsEmpty() && DeferredPopAllOnAbortHandlers.IsEmpty();
}

void FTransaction::Abort()
{
	AUTORTFM_ASSERT(IsActive());
	AUTORTFM_ASSERT(Context->GetStatus() == EContextStatus::Aborting);

	if (Parent)
	{
		SamplePeakMemory(Context->GetMetrics());
	}
	else
	{
		CompleteTopLevelTransaction(Context->GetMetrics());
	}

	// Call the destructors of all the OnCommit functors before undoing the transactional memory and
	// calling the OnAbort callbacks. This is important as the callback functions may have captured
	// variables that are depending on the allocated memory.
	CommitTasks.Reset();

	// Call each of the pre memory rollback on-abort handlers.
	PreAbortTasks.RemoveEachBackward([&](TTask<void()>& Task) { Task(); });

	// Revert all memory in the write-log.
	Undo();

	AUTORTFM_SANITIZER_ONLY(Sanitizer::AbortTransaction(ID));

	// Call each of the post memory rollback on-abort handlers.
	AbortTasks.RemoveEachBackward([&](TTask<void()>& Task) { Task(); });
}

void FTransaction::Commit()
{
	AUTORTFM_ASSERT(IsActive());
	AUTORTFM_ASSERT(Context->GetStatus() == EContextStatus::Committing);
	AUTORTFM_ASSERT(Context->GetCurrentTransaction() == this);
	AUTORTFM_SANITIZER_ONLY(Sanitizer::CommitTransaction(ID));

	if (Parent)
	{
		CommitNested();
	}
	else
	{
		CommitOuterNest();
	}
}

void FTransaction::Undo()
{
	AUTORTFM_ASSERT(IsActive());
	AUTORTFM_VERBOSE("Undoing a transaction...");

	// Prevent custom rollback functions from triggering the AutoRTFM sanitizer
	AUTORTFM_SANITIZER_DISABLE_SCOPE();

	// Walk the log newest-to-oldest so that, when an address was recorded more
	// than once, the oldest saved value is restored last.
	WriteLog.ForEachBackward(
		/* Regular */ [this](std::byte* LogicalAddress, const std::byte* Data, size_t Size)
		{
			// No write records should be within the transaction's stack range.
			AUTORTFM_ENSURE(!IsOnStack(LogicalAddress));

			// Constant copy sizes let the compiler inline common restores.
			switch (Size)
			{
				case 1: memcpy(LogicalAddress, Data, 1); break;
				case 2: memcpy(LogicalAddress, Data, 2); break;
				case 4: memcpy(LogicalAddress, Data, 4); break;
				case 8: memcpy(LogicalAddress, Data, 8); break;
				case 16: memcpy(LogicalAddress, Data, 16); break;
				default: memcpy(LogicalAddress, Data, Size); break;
			}
		},
		/* CustomRollback */ [this](std::byte* LogicalAddress, std::byte* Data, size_t Size, EWriteFlags Flags)
		{
			AUTORTFM_ENSURE(!IsOnStack(LogicalAddress));
			GExternAPI.RollbackWrite(LogicalAddress, Data, Size, static_cast<autortfm_write_flags>(Flags));
		});

	AUTORTFM_VERBOSE("Undone a transaction!");
}

void FTransaction::CommitNested()
{
	AUTORTFM_ASSERT(IsActive());
	AUTORTFM_ASSERT(Parent);

	// Disable the sanitizer for the scope of this function as we may allocate
	// memory, which may call autortfm_sanitizer_open_write().
	AUTORTFM_SANITIZER_DISABLE_SCOPE();

	// We need to pass our write log to our parent transaction, but with care!
	// We need to discard any writes if the memory location is on the parent
	// transaction's stack range.
	for (FWriteLogEntry Write : WriteLog)
	{
		if (Parent->IsOnStack(Write.LogicalAddress))
		{
			continue;
		}

		if (Write.Size <= FHitSet::MaxSize)
		{
			FHitSetEntry HitSetEntry{};
			HitSetEntry.Address = reinterpret_cast<uintptr_t>(Write.LogicalAddress);
			HitSetEntry.Size = static_cast<uint16_t>(Write.Size);
			HitSetEntry.Flags = static_cast<uintptr_t>(Write.Flags);

			if (Parent->HitSet.FindOrTryInsert(HitSetEntry))
			{
				continue;  // Don't duplicate the write-log entry.
			}
		}

		Parent->WriteLog.Push(Write);
	}

	// Note: the child's hit-set is deliberately *not* merged wholesale into the
	// parent's. The hit-set is only a deduplication cache: failing to find an
	// entry never breaks rollback, it just means the same address may be
	// recorded in the write log more than once, and undoing in reverse order
	// still restores the oldest value last.
	//
	// The loop above has already seeded the parent's hit-set with every entry
	// that actually carries a write-log record. The remaining child entries are
	// writes that were skipped because they targeted memory allocated inside the
	// child - and that memory is about to be merged into the parent's
	// NewMemoryTracker below, so the parent will keep skipping them anyway.

	// This point is likely the high-water mark for this transactional nest's memory usage.
	// It's after we've cloned our write log and hit set into the parent transaction,
	// but before we've cleared our deferred-task list.
	SamplePeakMemory(Context->GetMetrics());

	// For all the deferred calls to `PopOnCommitHandler` that we couldn't
	// process (because our transaction nest didn't `PushOnCommitHandler`)
	// we need to move these to the parent now to handle them.
	for (const void* Key : DeferredPopOnCommitHandlers)
	{
		Parent->PopDeferUntilCommitHandler(Key);
	}
	DeferredPopOnCommitHandlers.Reset();

	// For all the deferred calls to `PopOnAbortHandler` that we couldn't
	// process (because our transaction nest didn't `PushOnAbortHandler`)
	// we need to move these to the parent now to handle them.
	for (const void* Key : DeferredPopOnAbortHandlers)
	{
		Parent->PopDeferUntilAbortHandler(Key);
	}
	DeferredPopOnAbortHandlers.Reset();

	// For all the calls to `PopAllOnCommitHandlers` we need to run these
	// again on parent now to handle them there too.
	for (const void* Key : DeferredPopAllOnCommitHandlers)
	{
		Parent->PopAllDeferUntilCommitHandlers(Key);
	}
	DeferredPopAllOnCommitHandlers.Reset();

	// For all the calls to `PopAllOnAbortHandlers` we need to run these
	// again on parent now to handle them there too.
	for (const void* Key : DeferredPopAllOnAbortHandlers)
	{
		Parent->PopAllDeferUntilAbortHandlers(Key);
	}
	DeferredPopAllOnAbortHandlers.Reset();

	Parent->CommitTasks.AddAll(std::move(CommitTasks));
	Parent->PreAbortTasks.AddAll(std::move(PreAbortTasks));
	Parent->AbortTasks.AddAll(std::move(AbortTasks));

	Parent->NewMemoryTracker.MergeAndReset(NewMemoryTracker);
}

void FTransaction::CommitOuterNest()
{
	AUTORTFM_ASSERT(IsActive());
	AUTORTFM_ASSERT(!Parent);

	CompleteTopLevelTransaction(Context->GetMetrics());

	PreAbortTasks.Reset();
	AbortTasks.Reset();

	CommitTasks.RemoveEachForward([](TTask<void()>& Task) { Task(); });
}

}  // namespace AutoRTFM

#endif  // UE_AUTORTFM
