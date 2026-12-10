// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#if UE_AUTORTFM

#include "Context.h"
#include "ContextInlines.h"

#include "Allocator.h"
#include "AutoRTFM.h"
#include "CallNest.h"
#include "CallNestInlines.h"
#include "MetricsPriv.h"
#include "StackRange.h"
#include "ToString.h"
#include "Transaction.h"
#include "TransactionInlines.h"
#include "Utils.h"

#if AUTORTFM_PLATFORM_WINDOWS
#include "WindowsHeader.h"
#endif

namespace AutoRTFM
{

// Pools and identity for one thread's transaction nest.
struct FContext::FThreadState
{
	FPools Pools;

	// Assigned a nonzero ID when the nest is created.
	uint32_t NestId = 0;

	// The owning thread's metrics. Cached here so that updating metrics does not need to access
	// thread-local storage. Must be initialized on the owning thread, which is where the nest is created.
	FAutoRTFMMetrics* const Metrics = &GAutoRTFMMetrics;
	static_assert(std::is_trivially_destructible_v<FAutoRTFMMetrics>);

	// The owning thread's stack range, queried once when the nest is created.
	const FStackRange StackRange = QueryThreadStackRange();
};

namespace
{

std::atomic<bool> GContextInitialized = false;

// Zero is reserved for threads without a nest.
std::atomic<uint32_t> GNextNestId = 1;

// Counts transactions run uninstrumented after nest teardown. Reported at Shutdown()
// because dbghelp stack walking can abort during thread-local destruction.
std::atomic<uint32_t> GNumTransactionsAfterThreadNestDestroyed = 0;

enum class EThreadNestLifecycle : uint8_t
{
	// The thread has never had a nest.
	None,
	// The thread has a nest.
	Live,
	// The thread has destroyed its nest because it is exiting.
	Destroyed,
};

thread_local EThreadNestLifecycle GThreadNestLifecycle = EThreadNestLifecycle::None;

// Destroys the thread's nest when the thread exits.
struct FThreadNestExitGuard
{
	~FThreadNestExitGuard()
	{
		FContext::DestroyThreadStateOnThreadExit();
	}
};

}  // namespace

constinit thread_local FContext* FContext::Active = nullptr;
constinit thread_local FContext::FThreadState* FContext::ThreadState = nullptr;

void FContext::Initialize()
{
	const bool bWasInitialized = GContextInitialized.exchange(true);
	AUTORTFM_ENSURE(!bWasInitialized);

	AUTORTFM_ASSERT(GThreadNestLifecycle == EThreadNestLifecycle::None);
	CreateThreadState();
}

void FContext::Shutdown()
{
	if (!GContextInitialized)
	{
		AUTORTFM_FATAL("FContext::Shutdown() called twice");
	}

#if AUTORTFM_SANITIZER
	if (size_t NumSanitizerIssues = Sanitizer::NumberOfIssuesFound())
	{
		AUTORTFM_WARN("AutoRTFMSan: %zu sanitizer issues detected", NumSanitizerIssues);
	}
#endif

	DestroyThreadState();

	const uint32_t NumUninstrumented = GNumTransactionsAfterThreadNestDestroyed.load(std::memory_order_relaxed);
	AUTORTFM_ENSURE_MSG(NumUninstrumented == 0,
		"%u transaction(s) started after their thread's nest was destroyed and ran uninstrumented: a thread-local "
		"destructor ordered after the nest's exit guard is transacting",
		NumUninstrumented);

	GContextInitialized = false;
}

bool FContext::IsInitialized()
{
	return GContextInitialized;
}

FContext* FContext::CreateThreadState()
{
	AUTORTFM_FATAL_IF(!GContextInitialized, "AutoRTFM used before autortfm_initialize()");
	AUTORTFM_ASSERT(ThreadState == nullptr);

	switch (GThreadNestLifecycle)
	{
		case EThreadNestLifecycle::None:
			break;
		case EThreadNestLifecycle::Live:
			AUTORTFM_FATAL("The thread's transaction nest was destroyed without notice");
		case EThreadNestLifecycle::Destroyed:
			GNumTransactionsAfterThreadNestDestroyed.fetch_add(1, std::memory_order_relaxed);
			return nullptr;
	}

	// Destroys the nest at thread exit. Thread-local destructors that run after
	// this guard transact without instrumentation.
	thread_local FThreadNestExitGuard ExitGuard;
	(void)ExitGuard;

	void* Memory = FAllocator::Allocate(sizeof(FThreadState), alignof(FThreadState));
	ThreadState = new (Memory) FThreadState();
	uint32_t NestId = GNextNestId.fetch_add(1, std::memory_order_relaxed);
	if (NestId == 0)
	{
		NestId = GNextNestId.fetch_add(1, std::memory_order_relaxed);
	}
	ThreadState->NestId = NestId;
	GThreadNestLifecycle = EThreadNestLifecycle::Live;

	return &PushContext();
}

uint32_t FContext::GetNumTransactionsAfterThreadNestDestroyed()
{
	return GNumTransactionsAfterThreadNestDestroyed.load(std::memory_order_relaxed);
}

void FContext::ResetNumTransactionsAfterThreadNestDestroyed()
{
	GNumTransactionsAfterThreadNestDestroyed.store(0, std::memory_order_relaxed);
}

uint32_t FContext::GetCurrentThreadNestId()
{
	return ThreadState ? ThreadState->NestId : 0;
}

void FContext::DestroyThreadState()
{
	FThreadState* const State = ThreadState;
	if (!State)
	{
		return;
	}

	FContext* const Context = Active;
	AUTORTFM_ASSERT(Context && Context->Parent == nullptr);
	AUTORTFM_FATAL_IF(
		Context->Status != EContextStatus::Idle, "A thread's transaction nest was destroyed while a transaction was in flight");
	AUTORTFM_ASSERT(Context->CurrentNest == nullptr);
	PopContext();
	AUTORTFM_ASSERT(Active == nullptr);

	AUTORTFM_ASSERT(State->Pools.Task.GetNumInUse() == 0);
	ThreadState = nullptr;
	State->~FThreadState();
	FAllocator::Free(State, sizeof(*State));

	GThreadNestLifecycle = EThreadNestLifecycle::Destroyed;
}

void FContext::DestroyThreadStateOnThreadExit()
{
	// Does nothing if Shutdown() already destroyed this thread's nest.
	DestroyThreadState();
}

FContext& FContext::PushContext()
{
	AUTORTFM_ASSERT(ThreadState);
	return *ThreadState->Pools.Context.Take();
}

void FContext::PopContext()
{
	FContext* Context = Active;
	AUTORTFM_ASSERT(Context);
	Context->Pools.Context.Return(Context);
}

FContext::FContext()
	: Parent{Active}
	, Pools{ThreadState->Pools}
	, Metrics{*ThreadState->Metrics}
	, ThreadStackRange{ThreadState->StackRange}
	, CompletionTasks{Pools.Task}
	, RetryTasks{Pools.Task}
{
	Reset();

	Active = this;
}

FContext::~FContext()
{
	Active = Parent;
}

void* FContext::PushStackStart(void* TransactionStackStart)
{
	// Normalize stack boundaries under ASan.
	TransactionStackStart = ToRealStackAddress(TransactionStackStart);

	AUTORTFM_ASSERT(Status == EContextStatus::OnTrack);
	AUTORTFM_ASSERT(Stack.Contains(TransactionStackStart));
	AUTORTFM_ASSERT(CurrentStackStart == nullptr || TransactionStackStart <= CurrentStackStart);

	// Deferred transactions were started with the previous stack start.
	MaterializeDeferredTransactions();

	void* PreviousStackStart = CurrentStackStart;
	CurrentStackStart = TransactionStackStart;
	return PreviousStackStart;
}

void FContext::PopStackStart(void* PreviousStackStart)
{
	AUTORTFM_ASSERT(PreviousStackStart == nullptr || CurrentStackStart <= PreviousStackStart);

	CurrentStackStart = PreviousStackStart;
}

void FContext::StartTransaction()
{
	AUTORTFM_ASSERT(Status == EContextStatus::OnTrack);
	AUTORTFM_ENSURE_MSG(CurrentMaterializedTransaction, "FContext::StartTransaction() cannot be used for the outermost transaction");

	NumDeferredTransactions += 1;

	IncrementNumTransactionsStartedMetric(Metrics);
}

void FContext::MaterializeDeferredTransactions()
{
	if (uint64_t NumToAllocate = NumDeferredTransactions; NumToAllocate > 0)
	{
		// This form of transaction is always ultimately within a scoped Transact
		AUTORTFM_ASSERT(Status == EContextStatus::OnTrack);
		AUTORTFM_ENSURE_MSG(CurrentMaterializedTransaction,
			"FContext::MaterializeDeferredTransactions() can only be called within a scoped transaction");
		NumDeferredTransactions = 0;

		FStackRange StackRange = CurrentMaterializedTransaction->GetStackRange();
		if (CurrentStackStart != nullptr)
		{
			// Use the value from the innermost Transact or WithScopedTransactionStack, whichever is closer.
			StackRange.High = std::min(StackRange.High, CurrentStackStart);
		}

		for (uint64_t I = 0; I < NumToAllocate; ++I)
		{
			PushTransaction(StackRange);
		}
	}
}

void FContext::CommitTransaction()
{
	AUTORTFM_ASSERT(Status == EContextStatus::OnTrack);

	IncrementNumTransactionsCommittedMetric(Metrics);

	if (NumDeferredTransactions)
	{
		NumDeferredTransactions--;
		return;
	}

	AUTORTFM_ASSERT(CurrentMaterializedTransaction);

	Status = EContextStatus::Committing;
	{
		SetCallNestTransactionNonCascadingStatus(ETransactionStatus::Committed);
		CurrentMaterializedTransaction->Commit();
		PopTransaction();
	}
	Status = EContextStatus::OnTrack;
}

void FContext::AbortTransaction(ETransactionStatus Reason)
{
	AUTORTFM_ASSERT(Status == EContextStatus::OnTrack);
	AUTORTFM_ASSERT(HasAborted(Reason));
	AUTORTFM_ASSERT(CurrentMaterializedTransaction);

	switch (Reason)
	{
		case ETransactionStatus::AbortedByLanguage:
			IncrementNumTransactionalViolationsMetric(Metrics);
			break;
		case ETransactionStatus::AbortedByRequest:
			IncrementNumRequestedAbortsMetric(Metrics);
			break;
		case ETransactionStatus::AbortedByCascadingAbort:
			IncrementNumRequestedCascadingAbortsMetric(Metrics);
			break;
		case ETransactionStatus::AbortedByCascadingRetry:
			IncrementNumRequestedCascadingRetriesMetric(Metrics);
			break;
		[[unlikely]] default:
			AUTORTFM_FATAL("invalid Reason in AbortTransaction: %d", static_cast<int>(Reason));
	}

	Status = EContextStatus::Aborting;

	if (IsCascading(Reason))
	{
		// Set the status of all the call nests with the cascading failure.
		SetCallNestTransactionCascadingStatus(Reason);

		// Cancel out any deferred transactions.
		IncrementNumTransactionsAbortedMetric(Metrics, NumDeferredTransactions);
		NumDeferredTransactions = 0;

		// Immediately abort and pop the entire transaction stack.
		while (CurrentMaterializedTransaction)
		{
			IncrementNumTransactionsAbortedMetric(Metrics);
			CurrentMaterializedTransaction->Abort();
			PopTransaction();
		}

		Status = EContextStatus::Unwinding;
	}
	else
	{
		if (NumDeferredTransactions > 0)
		{
			// The topmost transaction was never materialized, so an abort is trivial.
			NumDeferredTransactions--;
			IncrementNumTransactionsAbortedMetric(Metrics);
		}
		else
		{
			// Set the status of all the call nests associated with the transaction
			// with the (non-cascading) failure.
			SetCallNestTransactionNonCascadingStatus(Reason);

			// Abort and pop the top most transaction.
			IncrementNumTransactionsAbortedMetric(Metrics);
			CurrentMaterializedTransaction->Abort();
			PopTransaction();
		}

		Status = EContextStatus::OnTrack;
	}
}

void FContext::SetCallNestTransactionCascadingStatus(ETransactionStatus TransactionStatus)
{
	AUTORTFM_ASSERT_DEBUG(IsCascading(TransactionStatus));
	for (FCallNest* Nest = CurrentNest; Nest; Nest = Nest->Parent)
	{
		Nest->Status = TransactionStatus;
	}
}

void FContext::SetCallNestTransactionNonCascadingStatus(ETransactionStatus TransactionStatus)
{
	AUTORTFM_ASSERT_DEBUG(!IsCascading(TransactionStatus));
	AUTORTFM_ASSERT(CurrentMaterializedTransaction);

	for (FCallNest* Nest = CurrentNest; Nest; Nest = Nest->Parent)
	{
		if (Nest->Transaction == CurrentMaterializedTransaction->Identifier())
		{
			Nest->Status = TransactionStatus;
		}
	}
}

void FContext::AbortTransactionAndThrow(ETransactionStatus Reason)
{
	AbortTransaction(Reason);
	Throw();
}

ETransactionStatus FContext::CallClosedNest(void (*ClosedFunction)(void* Arg), void* Arg)
{
	// GetCurrentTransaction() materializes any deferred transactions, so the nest has a real transaction ID.
	FTransaction* const Transaction = GetCurrentTransaction();
	AUTORTFM_ASSERT(Transaction != nullptr);

	FCallNest Nest{CurrentNest, Transaction->Identifier()};
	PushCallNest(Nest);

	// Pops the nest on every exit, including unwinding. Defensive: an exception escaping ClosedFunction cannot
	// currently be caught inside the same transaction (exceptions crossing Open/Close are not catchable there).
	struct FAutoPop final
	{
		~FAutoPop()
		{
			Context.PopCallNest(Nest);
		}
		FContext& Context;
		FCallNest& Nest;
	} AutoPop{*this, Nest};

	return Nest.Try([&] { ClosedFunction(Arg); });
}

void FContext::PushCallNest(FCallNest& Nest)
{
	AUTORTFM_ASSERT_DEBUG(NumDeferredTransactions == 0);
	AUTORTFM_ASSERT_DEBUG(Nest.Parent == CurrentNest);
	CurrentNest = &Nest;
}

void FContext::PopCallNest(FCallNest& Expected)
{
	AUTORTFM_ASSERT_DEBUG(CurrentNest == &Expected);
	CurrentNest = Expected.Parent;
}

FTransaction* FContext::PushTransaction(FStackRange StackRange)
{
	AUTORTFM_ASSERT(Status == EContextStatus::OnTrack);
	AUTORTFM_ASSERT(NumDeferredTransactions == 0);

	FTransaction* NewTransaction = Pools.Transaction.Take(this);
	NewTransaction->Initialize(
		/* Parent */ CurrentMaterializedTransaction,
		/* StackRange */ StackRange);

	CurrentMaterializedTransaction = NewTransaction;

	return NewTransaction;
}

void FContext::PopTransaction()
{
	AUTORTFM_ASSERT(NumDeferredTransactions == 0);
	AUTORTFM_ASSERT(CurrentMaterializedTransaction != nullptr);
	FTransaction* OldTransaction = CurrentMaterializedTransaction;
	CurrentMaterializedTransaction = CurrentMaterializedTransaction->GetParent();
	Pools.Transaction.Return(OldTransaction);
}

FStackRange FContext::QueryThreadStackRange()
{
	// On some platforms, looking up the stack range is quite expensive, so it is queried once per thread
	// when the nest is created. Linux glibc is particularly bad--see
	// https://github.com/golang/go/issues/68587 for a deep dive.
	FStackRange Stack;

#if AUTORTFM_PLATFORM_WINDOWS
	GetCurrentThreadStackLimits(reinterpret_cast<PULONG_PTR>(&Stack.Low), reinterpret_cast<PULONG_PTR>(&Stack.High));
#elif defined(__APPLE__)
	Stack.High = pthread_get_stackaddr_np(pthread_self());
	size_t StackSize = pthread_get_stacksize_np(pthread_self());
	Stack.Low = static_cast<char*>(Stack.High) - StackSize;
#else
	pthread_attr_t Attr{};

	{
		const int Error = pthread_getattr_np(pthread_self(), &Attr);
		AUTORTFM_ASSERT(0 == Error);
	}

	Stack.Low = 0;
	size_t StackSize = 0;
	pthread_attr_getstack(&Attr, &Stack.Low, &StackSize);
	Stack.High = static_cast<char*>(Stack.Low) + StackSize;

	{
		const int Error = pthread_attr_destroy(&Attr);
		AUTORTFM_ASSERT(0 == Error);
	}
#endif

	AUTORTFM_ASSERT(Stack.High > Stack.Low);
	return Stack;
}

// If exceptions are enabled, then ensure that the transaction is automatically committed if
// an exception is thrown inside the transaction and the exception handler is outside the
// transaction.
struct FContext::FAutoCommitOnException final
{
	// Constructor
	FAutoCommitOnException(FContext& Context, FCallNest& Nest) : Context{Context}, Nest{Nest} {}

	// Destructor.
	// If NoExceptionsRaised() has not been called before the destructor, then
	// it is assumed that an exception has been raised.
	~FAutoCommitOnException()
	{
		if (bEnabled)
		{
			// An exception escaping a nested call nest (e.g. out of CallClosedNest, which has no RAII pop)
			// leaves CurrentNest pointing at a nest in a frame that is being unwound. Restore this
			// Transact's own nest, which is still live, before committing.
			Context.CurrentNest = &Nest;
			Context.CommitTransaction();
			Context.PopCallNest(Nest);
			Context.EndScopedTransaction();
		}
	}

	// Called after the transactional block completes execution without throwing
	// an exception. Disables the auto-commit logic in the destructor.
	void NoExceptionsRaised()
	{
		bEnabled = false;
	}

private:
	FContext& Context;
	FCallNest& Nest;
	bool bEnabled = true;
};

ETransactionResult FContext::Transact(void (*UninstrumentedFunction)(void*), void (*InstrumentedFunction)(void*), void* Arg)
{
	// Only the owning thread's active context can transact.
	AUTORTFM_ASSERT_DEBUG(Active == this);

	switch (Status)
	{
		case EContextStatus::Idle:
		case EContextStatus::OnTrack:
			break;

		case EContextStatus::Committing:
		case EContextStatus::Aborting:
		case EContextStatus::Retrying:
		case EContextStatus::Completing:
		case EContextStatus::NonTransactionalScope:
			// This context is currently either in a non-transactional callback,
			// or within a static initializer. In this situation a new transaction
			// *is not* a typical nested transaction - the inner transaction acts
			// like a new outermost transaction, and callbacks added to the inner
			// transaction do not bubble up to the outer transaction.
			// We use a transient fresh context, preventing any risk of transactional
			// state leakage across the boundary.
			return WithNewContext(
				[&](FContext& Context) { return Context.Transact(UninstrumentedFunction, InstrumentedFunction, Arg); });

		[[unlikely]] case EContextStatus::Unwinding:
			AUTORTFM_FATAL("Cannot start a transaction while unwinding from an aborted transaction");
	}

	if (!InstrumentedFunction)
	{
		AUTORTFM_WARN("Could not find function in AutoRTFM::FContext::Transact");
		return ETransactionResult::AbortedByLanguage;
	}

	// TODO: We could do better if we ever need to. There is no fundamental
	// reason we can't have a "range" of deferred transactions in the middle
	// of the transaction stack.
	MaterializeDeferredTransactions();
	AUTORTFM_ASSERT(NumDeferredTransactions == 0);

	IncrementNumTransactionsStartedMetric(Metrics);

	if (CurrentMaterializedTransaction)
	{
		// Nested transaction
		AUTORTFM_ASSERT(Status == EContextStatus::OnTrack);
	}
	else
	{
		// Outer-most transaction
		AUTORTFM_ASSERT(Status == EContextStatus::Idle);
		AUTORTFM_ASSERT_DEBUG(Stack == FStackRange{});
		Stack = ThreadStackRange;
	}

	char TransactStackStart = 0;
	AUTORTFM_ASSERT(Stack.Contains(&TransactStackStart));
	FStackRange const StackRange{Stack.Low, &TransactStackStart};

	FTransaction* const ParentTransaction = CurrentMaterializedTransaction;

	ETransactionResult Result{};

	bool const bShouldRetryTransaction = CurrentMaterializedTransaction
										   ? AutoRTFM::ForTheRuntime::ShouldRetryNestedTransactionsToo()
										   : AutoRTFM::ForTheRuntime::ShouldRetryNonNestedTransactions();
	bool bTriedToRunOnce = false;

	for (;;)
	{
		Status = EContextStatus::OnTrack;
		AUTORTFM_ASSERT(CurrentMaterializedTransaction == ParentTransaction);

		FTransaction* const Transaction = PushTransaction(StackRange);

		// The nest lives in this frame. It must be declared before FAutoCommitOnException so that it outlives it.
		FCallNest Nest{CurrentNest, Transaction->Identifier()};
		PushCallNest(Nest);
		ETransactionStatus TransactionStatus;
		{
			FAutoCommitOnException AutoCommitter{*this, Nest};
			TransactionStatus = Nest.Try([&]() { InstrumentedFunction(Arg); });
			AutoCommitter.NoExceptionsRaised();
		}
		PopCallNest(Nest);

		if (AUTORTFM_UNLIKELY(bShouldRetryTransaction) && !bTriedToRunOnce && TransactionStatus == ETransactionStatus::Executing)
		{
			AUTORTFM_ASSERT(CurrentMaterializedTransaction == Transaction);
			bTriedToRunOnce = true;
			AbortTransaction(ETransactionStatus::AbortedByRequest);
			if (!ParentTransaction)
			{
				CallCompletionTasks();
			}
			continue;  // Retry transaction
		}

		switch (TransactionStatus)
		{
			case ETransactionStatus::Executing:
				AUTORTFM_ASSERT(CurrentMaterializedTransaction == Transaction);
				CommitTransaction();
				Result = ETransactionResult::Committed;
				break;

			case ETransactionStatus::Committed:  // Transaction was committed in the open.
				Result = ETransactionResult::Committed;
				break;

			case ETransactionStatus::AbortedByRequest:
				Result = ETransactionResult::AbortedByRequest;
				break;

			case ETransactionStatus::AbortedByLanguage:
				Result = ETransactionResult::AbortedByLanguage;
				break;

			case ETransactionStatus::AbortedByCascadingAbort:
				AUTORTFM_ASSERT(CurrentMaterializedTransaction == nullptr);
				if (CurrentNest)
				{
					Throw();
				}
				Result = ETransactionResult::AbortedByCascadingAbort;
				break;

			case ETransactionStatus::AbortedByCascadingRetry:
				AUTORTFM_ASSERT(CurrentMaterializedTransaction == nullptr);
				if (CurrentNest)
				{
					Throw();
				}

				if (!ForTheRuntime::IsAutoRTFMRuntimeEnabled())
				{
					// AutoRTFM runtime was disabled during an abort callback.
					// Execute the function without AutoRTFM as a fallback.
					UninstrumentedFunction(Arg);
					Result = ETransactionResult::Committed;
					break;
				}

				// Retry the transaction
				Status = EContextStatus::Retrying;
				CompletionTasks.Reset();
				RetryTasks.RemoveEachForward([](TTask<void()>& Task) { Task(); });

				// A retry is treated as a new top-level transaction.
				IncrementNumTransactionsStartedMetric(Metrics);
				continue;

			default:
				AUTORTFM_FATAL("Invalid transaction status: %s", ToString(TransactionStatus));
		}

		break;
	}

	EndScopedTransaction();

	return Result;
}

void FContext::EndScopedTransaction()
{
	AUTORTFM_ASSERT(Status == EContextStatus::OnTrack || Status == EContextStatus::Unwinding);
	if (CurrentMaterializedTransaction == nullptr)
	{
		// No more transactions in flight.
		AUTORTFM_ASSERT(CurrentNest == nullptr);
		RetryTasks.Reset();
		CallCompletionTasks();
		Reset();
	}
}

void FContext::CallCompletionTasks()
{
	AUTORTFM_ASSERT(CurrentMaterializedTransaction == nullptr);
	AUTORTFM_ASSERT(Status == EContextStatus::OnTrack || Status == EContextStatus::Unwinding);

	{
		AUTORTFM_SCOPED_ASSIGNMENT(Status, EContextStatus::Completing);
		CompletionTasks.RemoveEachForward([](TTask<void()>& Task) { Task(); });
	}
}

void FContext::Reset()
{
	Stack = {};
	CurrentMaterializedTransaction = nullptr;
	CurrentNest = nullptr;
	Status = EContextStatus::Idle;
	StackLocalInitializerDepth = 0;

	// Both are drained before any call to Reset().
	AUTORTFM_ASSERT_DEBUG(RetryTasks.IsEmpty() && CompletionTasks.IsEmpty());
}

void FContext::MaybeThrow()
{
	if (CurrentNest->Status != ETransactionStatus::Executing)
	{
		Throw();
	}
}

void FContext::Throw()
{
	CurrentNest->AbortJump.Throw();
}

}  // namespace AutoRTFM

#endif  // UE_AUTORTFM
