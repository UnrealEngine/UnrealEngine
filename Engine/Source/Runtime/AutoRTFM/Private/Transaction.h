// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if (defined(__AUTORTFM) && __AUTORTFM)

#include "AutoRTFM.h"
#include "HitSet.h"
#include "IntervalTree.h"
#include "IntrusivePool.h"
#include "Stack.h"
#include "StackRange.h"
#include "Stats.h"
#include "TaskArray.h"
#include "Utils.h"
#include "WriteLog.h"

#if AUTORTFM_SANITIZER
#include "CallstackTree.h"
#endif  // AUTORTFM_SANITIZER

#include <optional>

namespace AutoRTFM
{
class FContext;

class AUTORTFM_DISABLE_NO_SANITIZE FTransaction final
{
	friend class TIntrusivePool<FTransaction, 16>;

	void Resurrect(FContext* const InContext);
	void Suppress();
	FTransaction** GetIntrusiveAddress();

	// Constructor.
	FTransaction(FContext* const Context);

	// Destructor.
	~FTransaction();

public:
	void Initialize(FTransaction* InParent, bool bInIsStackScoped, FStackRange InStackRange);

	// Clears the tracked transaction state and resets back to the default Uninitialized state.
	void Reset();

	bool IsNested() const
	{
		return !!Parent;
	}
	FTransaction* GetParent() const
	{
		return Parent;
	}

	// This should just use type displays or ranges. Maybe ranges could even work out great.
	bool IsNestedWithin(const FTransaction* Other) const
	{
		for (const FTransaction* Current = this;; Current = Current->Parent)
		{
			if (!Current)
			{
				return false;
			}
			else if (Current == Other)
			{
				return true;
			}
		}
	}

	inline bool IsScopedTransaction() const
	{
		return bIsStackScoped;
	}

	void DeferUntilCommit(TTask<void()>&&);
	void DeferUntilPreAbort(TTask<void()>&&);
	void DeferUntilAbort(TTask<void()>&&);
	void DeferUntilComplete(TTask<void()>&&);
	void DeferUntilRetry(TTask<void()>&&);
	void PushDeferUntilCommitHandler(const void* Key, TTask<void()>&&);
	void PopDeferUntilCommitHandler(const void* Key);
	void PopAllDeferUntilCommitHandlers(const void* Key);
	void PushDeferUntilAbortHandler(const void* Key, TTask<void()>&&);
	void PopDeferUntilAbortHandler(const void* Key);
	void PopAllDeferUntilAbortHandlers(const void* Key);

	[[noreturn]] void AbortAndThrow();
	void AbortWithoutThrowing();
	bool AttemptToCommit();

	// Record that a write is about to occur at the given LogicalAddress of Size bytes.
	void RecordWrite(void* LogicalAddress, size_t Size, EWriteFlags Flags = EWriteFlags::Default);
	template <unsigned SIZE>
	void RecordWrite(void* LogicalAddress);
	template <unsigned SIZE>
	void RecordWriteInsertedSlow(void* LogicalAddress);
	template <unsigned SIZE>
	void RecordWriteNotInsertedSlow(void* LogicalAddress);

	void DidAllocate(void* LogicalAddress, size_t Size);
	void DidFree(void* LogicalAddress);

	// Returns true if the transaction is in its initial state.
	bool IsFresh() const;

	// The stack range represents all stack memory inside the transaction scope
	inline FStackRange GetStackRange() const
	{
		return StackRange;
	}

	// Returns true if the LogicalAddress is within the stack of the transaction.
	inline bool IsOnStack(const void* LogicalAddress) const;

#if AUTORTFM_SANITIZER
	inline void SanitizerOpenWrite(void* Ptr, size_t Size);

	inline void DisableSanitizer()
	{
		SanitizerDisableCount++;
	}

	inline void EnableSanitizer()
	{
		AUTORTFM_ASSERT(SanitizerDisableCount > 0);
		SanitizerDisableCount--;
	}

	inline Sanitizer::EMode SanitizerMode() const
	{
		if (SanitizerDisableCount)
		{
			return Sanitizer::EMode::Disabled;
		}
		if (Parent)
		{
			return Parent->SanitizerMode();
		}
		return Sanitizer::GetMode();
	}
#endif

private:
	using FTaskArray = TTaskArray<TTask<void()>>;

	void Undo();

	void CommitNested();
	bool AttemptToCommitOuterNest();

	void CollectStats() const;

	bool ShouldRecordWrite(void* LogicalAddress) const;

#if AUTORTFM_SANITIZER
	void SanitizerReportConflictingOpenWrite(void* Ptr, size_t Size, FCallstackTree::FHandle ClosedWriteCallstack);
#endif

	FContext* Context;

	// This field is used for two purposes:
	// - When the transaction is active, the Parent field is used to support transaction nesting.
	//   This field points to our immediate outer nest; it's null when this is the top level.
	// - When the transaction is "freed"--sitting in the FTransactionPool free list--this field is
	//   used to point to the next free item, forming a linked list of reusable FTransactions.
	//   (See GetIntrusiveAddress.)
	FTransaction* Parent;

	// Commit tasks run on commit in forward order.
	FTaskArray CommitTasks;

	// Abort tasks run on abort (pre memory rollback) in reverse order.
	FTaskArray PreAbortTasks;

	// Abort tasks run on abort (post memory rollback) in reverse order.
	FTaskArray AbortTasks;

	// Completion tasks run at the end of the transaction, in forward order.
	std::optional<FTaskArray> CompletionTasks;

	// Retry tasks run before retry of the transaction, in forward order.
	std::optional<FTaskArray> RetryTasks;

	// If a call to `PopOnCommitHandler` could not find a commit to pop, it is deferred
	// and tried again on the parent transaction.
	TStack<const void*, 8> DeferredPopOnCommitHandlers;

	// If a call to `PopOnAbortHandler` could not find an abort to pop, it is deferred
	// and tried again on the parent transaction.
	TStack<const void*, 8> DeferredPopOnAbortHandlers;

	// If a call to `PopAllOnCommitHandlers` was used and our transaction successfully
	// commits, we need to propagate this to the parent too.
	TStack<const void*, 1> DeferredPopAllOnCommitHandlers;

	// If a call to `PopAllOnAbortHandlers` was used and our transaction successfully
	// commits, we need to propagate this to the parent too.
	TStack<const void*, 1> DeferredPopAllOnAbortHandlers;

	FHitSet HitSet;
	FIntervalTree NewMemoryTracker;
#if AUTORTFM_SANITIZER
	using TClosedWriteTree = TIntervalTree<FCallstackTree::FHandle>;
	uint32_t SanitizerDisableCount = 0;
	TClosedWriteTree ClosedWrites;
#endif
	FWriteLog WriteLog;
	TStatStorage<uint64_t> StatDepth = 1;
	FStackRange StackRange;
	bool bIsStackScoped;
	bool bIsInAllocateFn;
};

}  // namespace AutoRTFM

#endif  // (defined(__AUTORTFM) && __AUTORTFM)
