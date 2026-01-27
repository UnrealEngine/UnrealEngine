// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#if (defined(__AUTORTFM) && __AUTORTFM)

#include "AutoRTFM/Defines.h"
#include "AutoRTFM/Task.h"
#include "CallNest.h"
#include "IntrusivePool.h"
#include "Pool.h"
#include "StackRange.h"
#include "TaskArray.h"
#include "ThreadID.h"
#include "Transaction.h"
#include "Utils.h"

#if AUTORTFM_SANITIZER
#include "CallstackTree.h"
#endif

namespace AutoRTFM
{

class AUTORTFM_DISABLE_NO_SANITIZE FContext final
{
	using FTaskPool = typename TTaskArray<TTask<void()>>::FEntryPool;
	using FTransactionPool = TIntrusivePool<FTransaction, 16>;
	using FCallNestPool = TPool<FCallNest, 16>;

public:
	static FContext* Create();
	static FContext* Get();
	static void Destroy();

	// This is public API
	ETransactionResult Transact(void (*UninstrumentedFunction)(void*), void (*InstrumentedFunction)(void*), void* Arg);

	ETransactionStatus CallClosedNest(void (*ClosedFunction)(void* Arg), void* Arg);

	void StartTransaction();
	void AbortTransaction(ETransactionStatus Reason);
	void AbortTransactionAndThrow(ETransactionStatus Reason);

	void CommitTransaction();

	void MaybeThrow();

	// Record that a write is about to occur at the given LogicalAddress of Size bytes.
	void RecordWrite(void* LogicalAddress, size_t Size);
	template <unsigned SIZE>
	void RecordWrite(void* LogicalAddress);
	template <unsigned SIZE>
	void RecordWriteSlow(void* LogicalAddress);

	void DidAllocate(void* LogicalAddress, size_t Size);
	void DidFree(void* LogicalAddress);

	inline void DeferUntilComplete(TTask<void()>&& Callback);
	inline void DeferUntilRetry(TTask<void()>&& Callback);

	// The rest of this is internalish.
	inline uint64_t GetNumDeferredTransactions() const
	{
		return NumDeferredTransactions;
	}
	inline bool MustMaterializeDeferredTransactions() const
	{
		return (AUTORTFM_UNLIKELY(0 < GetNumDeferredTransactions()));
	}
	inline FTransaction* GetCurrentTransaction()
	{
		if (MustMaterializeDeferredTransactions())
		{
			MaterializeDeferredTransactions();
		}
		return CurrentTransaction;
	}
	inline FTransaction* GetMaterializedTransaction()
	{
		return CurrentTransaction;
	}
	inline bool IsContextThread() const
	{
		return CurrentThreadId == FThreadID::GetCurrent();
	}
	inline EContextStatus GetStatus() const
	{
		return IsContextThread() ? Status : EContextStatus::Idle;
	}
	inline bool IsTransactional() const
	{
		return GetStatus() == EContextStatus::OnTrack;
	}

	inline void EnteringStaticLocalInitializer()
	{
		if (AUTORTFM_LIKELY(GetStatus() == EContextStatus::Idle))
		{
			return;
		}

		if (Status == EContextStatus::OnTrack)
		{
			AUTORTFM_ASSERT(0 == StackLocalInitializerDepth);
			Status = EContextStatus::InStaticLocalInitializer;
			StackLocalInitializerDepth++;
		}
		else if (Status == EContextStatus::InStaticLocalInitializer)
		{
			StackLocalInitializerDepth++;
		}
	}

	inline void LeavingStaticLocalInitializer()
	{
		if (AUTORTFM_LIKELY(GetStatus() == EContextStatus::Idle))
		{
			return;
		}

		AUTORTFM_ASSERT(Status != EContextStatus::OnTrack);

		if (Status == EContextStatus::InStaticLocalInitializer)
		{
			StackLocalInitializerDepth--;

			if (0 == StackLocalInitializerDepth)
			{
				Status = EContextStatus::OnTrack;
			}
		}
	}

	inline FTaskPool& GetTaskPool()
	{
		return TaskPool;
	}
	inline FTransactionPool& GetTransactionPool()
	{
		return TransactionPool;
	}

	// Returns the stack address limits for the caller thread.
	static FStackRange GetThreadStackRange();

#if AUTORTFM_SANITIZER
	FCallstackTree::FHandle GetCallstackHandle(size_t FramesToSkip = 0);
	void LogCallstack(FCallstackTree::FHandle, autortfm_log_severity);
	void IncrementNumSanitizerIssues()
	{
		NumSanitizerIssues++;
	}
#endif

private:
	struct FAutoCommitOnException;

	UE_AUTORTFM_API static FContext* Instance;

	FContext()
	{
		Reset();
	}
	FContext(const FContext&) = delete;
	~FContext();

	void MaterializeDeferredTransactions();

	void PushCallNest();
	void PopCallNest();

	FTransaction* PushTransaction(FStackRange);
	void PopTransaction();

	[[noreturn]] void Throw();

	void EndScopedTransaction();
	void CallCompletionTasks();

	// Set the status of all the call nests with the given transaction status.
	void SetCallNestTransactionCascadingStatus(ETransactionStatus Status);

	// Set the status of all the call nests associated with the transaction with
	// the given transaction status.
	void SetCallNestTransactionNonCascadingStatus(ETransactionStatus Status);

	void Reset();

	// We defer allocating FTransactions at the top of the transaction stack.
	// This allows us to make starting a transaction in the open a load, some math, and a store.
	uint64_t NumDeferredTransactions{0};
	FTransaction* CurrentTransaction{nullptr};
	FCallNest* CurrentNest{nullptr};

	FStackRange Stack;
	EContextStatus Status{EContextStatus::Idle};
	FThreadID CurrentThreadId;
	uint32_t StackLocalInitializerDepth = 0;
	FTaskPool TaskPool;
	FTransactionPool TransactionPool;
	FCallNestPool CallNestPool;

	TTaskArray<TTask<void()>> CompletionTasks{TaskPool};
	TTaskArray<TTask<void()>> RetryTasks{TaskPool};

#if AUTORTFM_SANITIZER
	FCallstackTree CallstackTree;
	size_t NumSanitizerIssues = 0;
#endif
};

}  // namespace AutoRTFM

#endif  // (defined(__AUTORTFM) && __AUTORTFM)
