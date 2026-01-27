// Copyright Epic Games, Inc. All Rights Reserved.

#if (defined(__AUTORTFM) && __AUTORTFM)

#include "Transaction.h"
#include "TransactionInlines.h"

#include "CallNestInlines.h"
#include "ContextInlines.h"
#include "ContextStatus.h"
#include "HitSet.h"
#include "Utils.h"

#if PLATFORM_WINDOWS
#include "WindowsHeader.h"
#endif

#include <cstdarg>
#include <cstddef>
#include <cstdint>

namespace AutoRTFM
{

void FTransaction::Resurrect(FContext* const InContext)
{
	AUTORTFM_ASSERT(Context == InContext)
	AUTORTFM_ASSERT(IsFresh());
	Parent = nullptr;
	StatDepth = 1;
	bIsStackScoped = false;
	bIsInAllocateFn = false;
}

void FTransaction::Suppress()
{
	Reset();
}

FTransaction** FTransaction::GetIntrusiveAddress()
{
	return &Parent;
}

FTransaction::FTransaction(FContext* InContext)
	: Context(InContext)
	, CommitTasks(Context->GetTaskPool())
	, PreAbortTasks(Context->GetTaskPool())
	, AbortTasks(Context->GetTaskPool())
{
	Resurrect(Context);
}

FTransaction::~FTransaction()
{
	Suppress();
}

void FTransaction::Initialize(FTransaction* InParent, bool bInIsStackScoped, FStackRange InStackRange)
{
	Parent = InParent;
	bIsStackScoped = bInIsStackScoped;
	StackRange = InStackRange;

	if (Parent)
	{
		// For stats, record the nested depth of the transaction.
		StatDepth = Parent->StatDepth + 1;
	}
	else
	{
		// Root-level transactions require completion and retry task lists.
		CompletionTasks.emplace(Context->GetTaskPool());
		RetryTasks.emplace(Context->GetTaskPool());
	}

	Stats.Collect<EStatsKind::AverageTransactionDepth>(StatDepth);
	Stats.Collect<EStatsKind::MaximumTransactionDepth>(StatDepth);
}

void FTransaction::Reset()
{
	CommitTasks.Reset();
	PreAbortTasks.Reset();
	AbortTasks.Reset();
	if (CompletionTasks != std::nullopt)
	{
		CompletionTasks->Reset();
		CompletionTasks = std::nullopt;
	}
	if (RetryTasks != std::nullopt)
	{
		RetryTasks->Reset();
		RetryTasks = std::nullopt;
	}
	HitSet.Reset();
	NewMemoryTracker.Reset();
	WriteLog.Reset();

	DeferredPopOnCommitHandlers.Reset();
	DeferredPopOnAbortHandlers.Reset();
	DeferredPopAllOnCommitHandlers.Reset();
	DeferredPopAllOnAbortHandlers.Reset();

	AUTORTFM_SANITIZER_ONLY(ClosedWrites.Reset());

	AUTORTFM_ASSERT(IsFresh());
}

bool FTransaction::IsFresh() const
{
	return HitSet.IsEmpty() && NewMemoryTracker.IsEmpty() && WriteLog.IsEmpty() && CommitTasks.IsEmpty() && PreAbortTasks.IsEmpty()
		&& AbortTasks.IsEmpty() && (CompletionTasks == std::nullopt || CompletionTasks->IsEmpty())
		&& (RetryTasks == std::nullopt || RetryTasks->IsEmpty()) && DeferredPopOnCommitHandlers.IsEmpty()
		&& DeferredPopOnAbortHandlers.IsEmpty() && DeferredPopAllOnCommitHandlers.IsEmpty()
		&& DeferredPopAllOnAbortHandlers.IsEmpty()
#if AUTORTFM_SANITIZER
		&& ClosedWrites.IsEmpty()
#endif
		;
}

void FTransaction::AbortWithoutThrowing()
{
	AUTORTFM_VERBOSE("Aborting '%hs'!", GetContextStatusName(Context->GetStatus()));

	AUTORTFM_ASSERT(Context->IsAborting());

	Stats.Collect<EStatsKind::Abort>();
	CollectStats();

	// Call the destructors of all the OnCommit functors before undoing the transactional memory and
	// calling the OnAbort callbacks. This is important as the callback functions may have captured
	// variables that are depending on the allocated memory.
	CommitTasks.Reset();

	// Call each of the pre memory rollback on-abort handlers.
	PreAbortTasks.RemoveEachBackward([&](TTask<void()>& Task) { Task(); });

	// Revert all memory in the write-log.
	Undo();

	// Call each of the post memory rollback on-abort handlers.
	AbortTasks.RemoveEachBackward([&](TTask<void()>& Task) { Task(); });

	if (IsNested())
	{
		AUTORTFM_ASSERT(Parent);
	}
	else
	{
		if (Context->IsRetrying())
		{
			CompletionTasks->Reset();
			RetryTasks->RemoveEachForward([&](TTask<void()>& Task) { Task(); });
		}
		else
		{
			RetryTasks->Reset();
			CompletionTasks->RemoveEachForward([&](TTask<void()>& Task) { Task(); });
		}

		AUTORTFM_ASSERT(Context->IsAborting());
	}
}

void FTransaction::AbortAndThrow()
{
	AbortWithoutThrowing();
	Context->Throw();
}

bool FTransaction::AttemptToCommit()
{
	AUTORTFM_ASSERT(Context->GetStatus() == EContextStatus::Committing);
	AUTORTFM_ASSERT(Context->GetCurrentTransaction() == this);

	Stats.Collect<EStatsKind::Commit>();
	CollectStats();

	bool bResult;
	if (IsNested())
	{
		CommitNested();
		bResult = true;
	}
	else
	{
		bResult = AttemptToCommitOuterNest();
	}

	return bResult;
}

void FTransaction::Undo()
{
	AUTORTFM_VERBOSE("Undoing a transaction...");

	// Prevent custom rollback functions from triggering the AutoRTFM sanitizer
	AUTORTFM_SANITIZER_DISABLE_SCOPE();
	AUTORTFM_SANITIZER_ONLY(ClosedWrites.Reset());

	for (auto Iter = WriteLog.rbegin(); Iter != WriteLog.rend(); ++Iter)
	{
		FWriteLogEntry Entry = *Iter;
		// No write records should be within the transaction's stack range.
		AUTORTFM_ENSURE(!IsOnStack(Entry.LogicalAddress));

		if ((Entry.Flags & EWriteFlags::CustomRollback) == EWriteFlags::CustomRollback)
		{
			GExternAPI.RollbackWrite(Entry.LogicalAddress, Entry.Data, Entry.Size, static_cast<autortfm_write_flags>(Entry.Flags));
		}
		else
		{
			memcpy(Entry.LogicalAddress, Entry.Data, Entry.Size);
		}
	}

	AUTORTFM_VERBOSE("Undone a transaction!");
}

void FTransaction::CommitNested()
{
	AUTORTFM_ASSERT(Parent);
	AUTORTFM_ASSERT(CompletionTasks == std::nullopt);
	AUTORTFM_ASSERT(RetryTasks == std::nullopt);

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

	// Similarly we need to merge the hit-sets to the parent, skipping those
	// that are on the parent transaction's stack.
	for (FHitSetEntry Entry : HitSet)
	{
		if (!Parent->IsOnStack(reinterpret_cast<void*>(Entry.Address)))
		{
			Parent->HitSet.FindOrTryInsert(Entry);
		}
	}

#if AUTORTFM_SANITIZER
	for (TClosedWriteTree::FIntervalAndData Entry : ClosedWrites)
	{
		const void* Address = reinterpret_cast<void*>(Entry.Interval.Start);
		if (!Parent->IsOnStack(Address))
		{
			Parent->ClosedWrites.Insert(Address, Entry.Interval.Size(), Entry.Data);
		}
	}
#endif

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

	Parent->NewMemoryTracker.Merge(NewMemoryTracker);
}

bool FTransaction::AttemptToCommitOuterNest()
{
	AUTORTFM_ASSERT(!Parent);

	AUTORTFM_VERBOSE("About to run commit tasks!");
	Context->DumpState();
	AUTORTFM_VERBOSE("Running commit tasks...");

	PreAbortTasks.Reset();
	AbortTasks.Reset();

	AUTORTFM_SANITIZER_ONLY(ClosedWrites.Reset());

	CommitTasks.RemoveEachForward([](TTask<void()>& Task) { Task(); });

	RetryTasks->Reset();
	CompletionTasks->RemoveEachForward([](TTask<void()>& Task) { Task(); });

	return true;
}

#if AUTORTFM_SANITIZER
void FTransaction::SanitizerReportConflictingOpenWrite(void* Ptr, size_t Size, FCallstackTree::FHandle ClosedWriteCallstack)
{
	Sanitizer::EMode SanitizerMode = this->SanitizerMode();

	const autortfm_log_severity Severity = (SanitizerMode == Sanitizer::EMode::Error) ? autortfm_log_error : autortfm_log_warn;

	FCallstackTree::FHandle const OpenWriteCallstack = Context->GetCallstackHandle(/* FramesToSkip */ 2);

	if (Severity == autortfm_log_warn)
	{
		struct FCallstackPair
		{
			FCallstackTree::FHandle Open;
			FCallstackTree::FHandle Closed;

			struct FHasher
			{
				size_t operator()(FCallstackPair Pair) const
				{
					return (static_cast<size_t>(Pair.Open) << 32) | static_cast<size_t>(Pair.Closed);
				}
			};
			bool operator==(const FCallstackPair&) const = default;
		};
		static std::unordered_set<FCallstackPair, FCallstackPair::FHasher> Reported;
		if (!Reported.emplace(OpenWriteCallstack, ClosedWriteCallstack).second)
		{
			return;  // Already reported
		}
	}

	Context->IncrementNumSanitizerIssues();

	AUTORTFM_LOG_AT_SEVERITY(Severity, "");
	AUTORTFM_LOG_AT_SEVERITY(
		Severity, "********************************************************************************************");
	AUTORTFM_LOG_AT_SEVERITY(Severity, "AutoRTFMSan: 0x%zu bytes at %p was modified in the closed and now the open.", Size, Ptr);
	AUTORTFM_LOG_AT_SEVERITY(Severity, "This may lead to memory corruption if the transaction is aborted.");
	AUTORTFM_LOG_AT_SEVERITY(Severity, "");

	if (ClosedWriteCallstack != FCallstackTree::InvalidHandle)
	{
		AUTORTFM_LOG_AT_SEVERITY(Severity, "AutoRTFMSan: The last closed write to this address was at:");
		Context->LogCallstack(ClosedWriteCallstack, Severity);
		AUTORTFM_LOG_AT_SEVERITY(Severity, "");
	}
	else if (!AutoRTFM::Sanitizer::RecordClosedWriteCallstacks())
	{
		AUTORTFM_LOG_AT_SEVERITY(Severity, "AutoRTFMSan: Closed write callstack recording is not enabled.");
		AUTORTFM_LOG_AT_SEVERITY(Severity, "AutoRTFMSan: Enable to see callstack of the last closed write.");
	}

	AUTORTFM_LOG_AT_SEVERITY(Severity, "AutoRTFMSan: The open write was at:");
	Context->LogCallstack(OpenWriteCallstack, Severity);
	AUTORTFM_LOG_AT_SEVERITY(
		Severity, "********************************************************************************************");
	AUTORTFM_LOG_AT_SEVERITY(Severity, "");

	if (SanitizerMode == Sanitizer::EMode::Error)
	{
		AUTORTFM_FATAL("<AutoRTFMSan fatal error>");
	}
}
#endif  // AUTORTFM_SANITIZER

}  // namespace AutoRTFM

#endif  // defined(__AUTORTFM) && __AUTORTFM
