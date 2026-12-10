// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Misc/AutomationTest.h"

#if WITH_VERSE_VM
#include "HAL/Event.h"
#include "HAL/Thread.h"
#include "TestUtils/TickQueue.h"
#include "VerseContentScope.h"
#include "VerseRuntimeTests.h"
#include "VerseVM/VVMCoroutine.h"
#include "VerseVM/VVMNativeFunction.h"
#include "VerseVM/VVMWeakCellMap.h"

#include <atomic>

namespace Verse
{
extern COREUOBJECT_API FOpErr StopInterpreterSentry;
}

// Named rather than anonymous so the using-directive cannot leak into other files in a unity build.
namespace VerseVMCoroutineTests
{
using namespace Verse;

// Use VFunction::InvokeTask's native continuation.
// The queue, then the native stack, must retain the task without a parent or task group.
AUTORTFM_DISABLE TVerseCall<void> MakeSuspendedCall(FRunningContext Context, VWeakCellMap* Witness = nullptr)
{
	VTask& Task = VTask::New(Context, &Verse::StopInterpreterSentry, VHeapFrame::GlobalEmptyFrame.Get(), nullptr, nullptr);
	VTask::FCallerSpec Caller = VTask::MakeFrameForSpawn(Context);
	Task.ResumePC = Caller.PC;
	Task.ResumeFrame.Set(Context, Caller.Frame);
	Task.ResumeSlot.Set(Context, Caller.ReturnSlot);
	Task.Suspend(Context);
	check(!Task.TaskGroup && !Task.Parent);
	if (Witness)
	{
		Witness->Add(Context, &Task, &GlobalFalse());
	}

	VValue EffectToken = VValue::EffectDoneMarker();
	return Context.PushNativeFrame(nullptr, &Task, nullptr, EffectToken, nullptr, nullptr, nullptr, [&] {
		return TVerseCall<void>(Context);
	});
}

} // namespace VerseVMCoroutineTests

BEGIN_DEFINE_SPEC(FVerseVMCoroutineTestFixture, "VerseVMCoroutine",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
END_DEFINE_SPEC(FVerseVMCoroutineTestFixture)

void FVerseVMCoroutineTestFixture::Define()
{
	using namespace Verse;
	using namespace VerseVMCoroutineTests;

	// Use FrankenGC for all collections: earlier fixtures may have loaded UObject references.
	BeforeEach([] {
		VerseRuntimeTestsCpp::EnterFrankenGCContext();
		VerseRuntimeTestsCpp::ExitVMContext();
	});
	AfterEach([] {
		VerseRuntimeTestsCpp::EnterVMContext();
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);
		VerseRuntimeTestsCpp::ResetGlobalProgramAndExitFrankenGCContext();
	});
	for (const bool bRetry : {false, true})
	{
		It(bRetry ? "Dequeued call survives collection and nested transaction retries" : "Dequeued call survives collection on the worker stack and resumes", [this, bRetry] {
			if (bRetry && !AutoRTFM::ForTheRuntime::IsAutoRTFMRuntimeEnabled())
			{
				return;
			}
			VerseRuntimeTestsCpp::FScopedRetryMode Retry(bRetry ? AutoRTFM::ForTheRuntime::RetryNestedToo : AutoRTFM::ForTheRuntime::NoRetry);
			FTickQueue Queue;
			// Observe when the task dies.
			TGlobalHeapPtr<VWeakCellMap> Witness;
			bool bResumed = false;
			// The test owns the last reference to the scope, so it is destroyed on the game thread rather than by the Verse
			// collector destroying the task's native hook.
			TSharedPtr<verse::FContentScope> Scope = verse::MakeContentScope(nullptr);
			FRunningContext::Create([&](FRunningContext Context) {
				Witness.Set(Context, &VWeakCellMap::New(Context));
				verse::FContentScopeGuard ScopeGuard(Scope.ToSharedRef());
				TVerseCall<void> Call = MakeSuspendedCall(Context, Witness.Get());
				Call.Defer(verse::FExecutionContext::GetActiveContext(), [&] { bResumed = true; });
				Queue.Enqueue(MoveTemp(Call));
			});

			VerseRuntimeTestsCpp::EnterVMContext();
			std::atomic<bool> bAtGap = false;
			std::atomic<bool> bCollected = false;
			bool bReturned = false;
			int32 NumReturnAttempts = 0;
			FThread Worker(TEXT("VerseCallStackRoot"), [&] {
				FRunningContext::Create([&](FRunningContext Context) {
					TVerseCall<void> Call;
					verify(Queue.Dequeue(Call));
					// The queue's reference is gone.
					Context.RelinquishAccess([&](FIOContext) {
						bAtGap = true;
						VerseRuntimeTestsCpp::SpinUntil([&] { return bCollected.load(); }, TEXT("the game thread to collect garbage"));
					});
					check(!Witness->IsEmpty());
					const verse::FExecutionContext ExecContext = verse::FExecutionContext::GetActiveContext();
					const TOptional<bool> Result = FDecidesContext::Transact([&](FDecidesContext) -> TOptional<bool> {
						AutoRTFM::Open([&] { ++NumReturnAttempts; });
						return !Call.Return(ExecContext).IsError();
					});
					bReturned = Result.IsSet() && *Result;
				});
			});
			VerseRuntimeTestsCpp::SpinUntil([&] { return bAtGap.load(); }, TEXT("the worker to park its native stack"));
			// No transaction is running.
			// The worker's parked native stack is the only task root.
			CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);
			VerseRuntimeTestsCpp::ExitVMContext();
			bCollected = true;
			Worker.Join();
			VerseRuntimeTestsCpp::EnterVMContext();
			TestTrue(TEXT("Return completed after a full GC"), bReturned);
			TestTrue(TEXT("The resume transaction retried exactly when requested"), bRetry ? NumReturnAttempts > 1 : NumReturnAttempts == 1);
			TestTrue(TEXT("The suspended task's native defer ran"), bResumed);
			CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);
			TestTrue(TEXT("The task is collectible after the worker stack exits"), Witness->IsEmpty());
			// Terminating the scope's task group needs a VM context.
			Scope.Reset();
			VerseRuntimeTestsCpp::ExitVMContext();
		});
	}

	// Regression guard for concurrent registry Add (TVerseCall construction) and Find (Return) across a collection.
	// It does not detect lazy creation of the registry: VerseVM::Startup creates it.
	// Waiting threads block rather than spin: CI runs several test processes at once, and spinning workers starve them.
	It("Concurrent: TVerseCalls from several workers register and are found after a collection", [this] {
		constexpr int32 NumWorkers = 4;
		constexpr int32 NumCallsPerWorker = 128;
		constexpr double WaitTimeoutSeconds = 30.0;
		std::atomic<int32> Parked = 0;
		FEventRef AllParked(EEventMode::ManualReset);
		FEventRef Collected(EEventMode::ManualReset);
		std::atomic<int32> NumReturned = 0;
		// Each worker writes only its own slot; resumption runs in a transaction, which cannot do atomic writes.
		TArray<int32> NumResumed;
		NumResumed.SetNumZeroed(NumWorkers);
		// The test owns the last reference to each worker's scope, so it is destroyed on the game thread.
		TArray<TSharedRef<verse::FContentScope>> Scopes;
		for (int32 Index = 0; Index < NumWorkers; ++Index)
		{
			Scopes.Add(verse::MakeContentScope(nullptr));
		}
		VerseRuntimeTestsCpp::EnterVMContext();
		TArray<TUniquePtr<FThread>> Workers;
		for (int32 Index = 0; Index < NumWorkers; ++Index)
		{
			Workers.Add(MakeUnique<FThread>(TEXT("VerseCallRegistry"), [&, Index] {
				FRunningContext::Create([&](FRunningContext Context) {
					verse::FContentScopeGuard ScopeGuard(Scopes[Index]);
					const verse::FExecutionContext ExecContext = verse::FExecutionContext::GetActiveContext();
					auto ReturnCall = [&](TVerseCall<void>& Call) {
						Call.Defer(ExecContext, [&] { ++NumResumed[Index]; });
						const TOptional<bool> Result = FDecidesContext::Transact([&](FDecidesContext) -> TOptional<bool> {
							return !Call.Return(ExecContext).IsError();
						});
						NumReturned += Result.IsSet() && *Result;
					};
					for (int32 CallIndex = 0; CallIndex < NumCallsPerWorker; ++CallIndex)
					{
						TVerseCall<void> Call = MakeSuspendedCall(Context);
						ReturnCall(Call);
					}
					// This call is registered across the collection.
					TVerseCall<void> Held = MakeSuspendedCall(Context);
					if (++Parked == NumWorkers)
					{
						AllParked->Trigger();
					}
					Context.RelinquishAccess([&](FIOContext) {
						checkf(Collected->Wait(FTimespan::FromSeconds(WaitTimeoutSeconds)), TEXT("Timed out waiting for the game thread to collect garbage"));
					});
					ReturnCall(Held);
				});
			}));
		}
		checkf(AllParked->Wait(FTimespan::FromSeconds(WaitTimeoutSeconds)), TEXT("Timed out waiting for the workers to park their native stacks"));
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);
		VerseRuntimeTestsCpp::ExitVMContext();
		Collected->Trigger();
		for (const auto& Worker : Workers)
		{
			Worker->Join();
		}
		// Terminating the scopes' task groups needs a VM context.
		VerseRuntimeTestsCpp::EnterVMContext();
		Scopes.Empty();
		VerseRuntimeTestsCpp::ExitVMContext();
		TestEqual(TEXT("Every call returned"), NumReturned.load(), NumWorkers * (NumCallsPerWorker + 1));
		int32 TotalResumed = 0;
		for (const int32 Count : NumResumed)
		{
			TotalResumed += Count;
		}
		TestEqual(TEXT("Every call resumed its task"), TotalResumed, NumWorkers * (NumCallsPerWorker + 1));
	});

	It("Unvisited dequeued call is collected outside the native stack", [this] {
		FTickQueue Queue;
		TGlobalHeapPtr<VWeakCellMap> Witness;
		// Native heap storage is neither visited nor conservatively scanned.
		auto UnvisitedCall = MakeUnique<TVerseCall<void>>();
		// The test owns the last reference to the scope, so it is destroyed on the game thread rather than by the Verse
		// collector destroying the task's native hook.
		TSharedPtr<verse::FContentScope> Scope = verse::MakeContentScope(nullptr);
		FRunningContext::Create([&](FRunningContext Context) {
			Witness.Set(Context, &VWeakCellMap::New(Context));
			verse::FContentScopeGuard ScopeGuard(Scope.ToSharedRef());
			TVerseCall<void> Call = MakeSuspendedCall(Context, Witness.Get());
			Queue.Enqueue(MoveTemp(Call));
			verify(Queue.Dequeue(*UnvisitedCall));
			{
				TStrongVerseCall<void> Temporary(*UnvisitedCall);
			}
		});
		VerseRuntimeTestsCpp::CollectGarbageOutsideVM();
		FRunningContext::Create([&](FRunningContext Context) {
			TestTrue(TEXT("A suspended task without a scanned stack or explicit root dies"), Witness->IsEmpty());
			// Do not resume the dead task.
			// Destroying a weak call does not dereference it.
			UnvisitedCall.Reset();
			// Terminating the scope's task group needs a VM context.
			Scope.Reset();
		});
	});
}
#endif // WITH_VERSE_VM
