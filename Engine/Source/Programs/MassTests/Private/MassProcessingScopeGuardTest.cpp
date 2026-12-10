// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassEntityLLTFixture.h"
#include "MassEntityLLTProcessors.h"
#include "MassEntityLLTTypes.h"
#include "Mass/ArchetypeCompositionTypes.h"
#include "Mass/CommandBuffer.h"
#include "Mass/EntityManager.h"
#include "Mass/ExecutionContext.h"
#include "Mass/Executor.h"
#include "Mass/ObserverManager.h"
#include "Mass/ObserverNotificationTypes.h"
#include "Mass/ProcessingContext.h"
#include "Tasks/Task.h"

#include "TestHarness.h"
#include "TestMacros/Assertions.h"

#include <atomic>

UE_DISABLE_OPTIMIZATION_SHIP

namespace UE::Mass::LLT::ProcessingScopeGuard
{
//-----------------------------------------------------------------------------
// Verifies that while FMassEntityManager::IsProcessing() == true (i.e. processors
// are mid-tick) every synchronous entity-mutation API:
//   - logs the "Synchronous API function ... called during mass processing" diag
//     (through testableCheckf / CHECK_SYNC_API[_RETURN]),
//   - returns a no-op value (invalid handle / dummy creation context),
//   - leaves entity state unchanged.
//
// Also documents the inverse contract: GetOrMakeCreationContext and
// GetOrMakeObserversLock are intentionally NOT guarded - they must remain
// callable mid-processing so external users can coordinate with Mass.
//
// DISABLED in LLT: the refusal path runs through CHECK_SYNC_API_RETURN, a
// `testableCheckfReturn` (MassCore/Private/EntityManager.cpp:26-27). Outside the
// automation framework that macro collapses to a bare checkf with no recovery
// branch, so the guarded call falls through instead of returning the no-op value.
// FEnsureScope cannot absorb a check. This stays covered by the automation suite.
//-----------------------------------------------------------------------------
DISABLED_TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::ProcessingScope::SyncAPIsRefused", "[Mass][ProcessingScope]")
{
	// Pre-create / pre-reserve everything we want to call destructive APIs on
	// before we open the processing scope. ReserveEntity itself doesn't
	// participate in the sync-API guard, but the more disciplined creation
	// helpers do, so we do that work up front.
	TArray<FMassEntityHandle> PreCreatedInts;
	EntityManager->BatchCreateEntities(IntsArchetype, 2, PreCreatedInts);
	INFO("Pre-scope batch create produced the expected entity count");
	REQUIRE(PreCreatedInts.Num() == 2);

	const FMassEntityHandle PreCreatedSingle = EntityManager->CreateEntity(FloatsArchetype);
	INFO("Pre-scope single create yielded a valid handle");
	CHECK(PreCreatedSingle.IsValid());

	const FMassEntityHandle ReservedForBuildArchetype = EntityManager->ReserveEntity();
	const FMassEntityHandle ReservedForBuildFragments = EntityManager->ReserveEntity();
	const FMassEntityHandle ReservedForBatchCreate = EntityManager->ReserveEntity();

	{
		// Emulate "a processor is currently ticking" by holding a FScopedProcessing.
		// Identical to what FMassExecutor wraps around processor Execute() calls.
		FMassEntityManager::FScopedProcessing ProcessingScope = EntityManager->NewProcessingScope();
		INFO("Manager reports IsProcessing while a processing scope is alive");
		CHECK(EntityManager->IsProcessing());

		// Non-guarded helpers must keep working during processing.
		// The Creation Context and Observers Lock helpers are explicitly *not*
		// gated by CHECK_SYNC_API so that processor code can still suspend
		// observer notifications mid-tick. Prove that here so the contract is
		// pinned by the test.
		{
			const TSharedRef<FMassEntityManager::FEntityCreationContext> CtxDuringProcessing
				= EntityManager->GetOrMakeCreationContext();
			INFO("GetOrMakeCreationContext returns a usable context while IsProcessing");
			CHECK(CtxDuringProcessing->DebugAreEntityCollectionsUpToDate());
		}
		{
			const TSharedRef<FMassObserverManager::FObserverLock> ObserverLock
				= EntityManager->GetOrMakeObserversLock();
			INFO("Observer manager reports IsLocked() after GetOrMakeObserversLock during processing");
			CHECK(EntityManager->GetObserverManager().IsLocked());
		}

		// Guarded mutation APIs must refuse to run.
		{
			// 1. CreateEntity(archetype) -> invalid handle, no entity added.
			const FMassEntityHandle CreatedFromArchetype = EntityManager->CreateEntity(IntsArchetype);
			INFO("CreateEntity(archetype) must not produce a valid handle during processing");
			CHECK_FALSE(CreatedFromArchetype.IsValid());

			// 2. CreateEntity(fragments) -> invalid handle.
			const FMassEntityHandle CreatedFromFragments = EntityManager->CreateEntity(MakeArrayView(&InstanceInt, 1));
			INFO("CreateEntity(fragments) must not produce a valid handle during processing");
			CHECK_FALSE(CreatedFromFragments.IsValid());

			// 3. BatchCreateEntities -> empty output array, dummy creation context.
			TArray<FMassEntityHandle> AttemptedBatch;
			const TSharedRef<FMassEntityManager::FEntityCreationContext> BatchCtx
				= EntityManager->BatchCreateEntities(IntsArchetype, 4, AttemptedBatch);
			INFO("BatchCreateEntities must not append entities during processing");
			CHECK(AttemptedBatch.Num() == 0);

			// 4. BatchCreateReservedEntities -> dummy creation context, reservation unchanged.
			const TArray<FMassEntityHandle> ReservedView{ ReservedForBatchCreate };
			const TSharedRef<FMassEntityManager::FEntityCreationContext> BatchReservedCtx
				= EntityManager->BatchCreateReservedEntities(IntsArchetype, ReservedView);
			INFO("BatchCreateReservedEntities must not build the reserved entity during processing");
			CHECK_FALSE(EntityManager->IsEntityBuilt(ReservedForBatchCreate));

			// 5. BuildEntity(archetype) -> void return; reservation must remain a reservation.
			EntityManager->BuildEntity(ReservedForBuildArchetype, FloatsArchetype);
			INFO("BuildEntity(archetype) must not build the reserved entity during processing");
			CHECK_FALSE(EntityManager->IsEntityBuilt(ReservedForBuildArchetype));

			// 6. BuildEntity(fragments) -> same expectation.
			EntityManager->BuildEntity(ReservedForBuildFragments, MakeArrayView(&InstanceInt, 1));
			INFO("BuildEntity(fragments) must not build the reserved entity during processing");
			CHECK_FALSE(EntityManager->IsEntityBuilt(ReservedForBuildFragments));

			// 7. DestroyEntity -> pre-existing entity must survive the call.
			EntityManager->DestroyEntity(PreCreatedSingle);
			INFO("DestroyEntity must not destroy a pre-existing entity during processing");
			CHECK(EntityManager->IsEntityValid(PreCreatedSingle));

			// 8. BatchDestroyEntities -> same expectation across a list.
			EntityManager->BatchDestroyEntities(PreCreatedInts);
			INFO("BatchDestroyEntities must not destroy the first entity during processing");
			CHECK(EntityManager->IsEntityValid(PreCreatedInts[0]));
			INFO("BatchDestroyEntities must not destroy the second entity during processing");
			CHECK(EntityManager->IsEntityValid(PreCreatedInts[1]));
		}
	}

	// After leaving the processing scope, the same APIs must succeed.
	INFO("IsProcessing returns to false once the processing scope is released");
	CHECK_FALSE(EntityManager->IsProcessing());

	EntityManager->DestroyEntity(PreCreatedSingle);
	INFO("DestroyEntity outside the processing scope actually removes the entity");
	CHECK_FALSE(EntityManager->IsEntityValid(PreCreatedSingle));

	EntityManager->BatchDestroyEntities(PreCreatedInts);
	INFO("BatchDestroyEntities outside the processing scope removes the first entity");
	CHECK_FALSE(EntityManager->IsEntityValid(PreCreatedInts[0]));
	INFO("BatchDestroyEntities outside the processing scope removes the second entity");
	CHECK_FALSE(EntityManager->IsEntityValid(PreCreatedInts[1]));

	// Release the reservations that never got promoted to "built" so teardown
	// doesn't trip the storage's leak diagnostics.
	EntityManager->ReleaseReservedEntity(ReservedForBuildArchetype);
	EntityManager->ReleaseReservedEntity(ReservedForBuildFragments);
	EntityManager->ReleaseReservedEntity(ReservedForBatchCreate);
}

//-----------------------------------------------------------------------------
// Verifies that TriggerParallelTasks opens the processing window synchronously
// on the calling thread: IsProcessing() must read true from the moment the call
// returns until the whole async pipeline (including the trailing command flush)
// has completed. The assertion at dispatch time is deterministic, not a race.
//-----------------------------------------------------------------------------
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::ProcessingScope::WindowSpansAsyncDispatch", "[Mass][ProcessingScope]")
{
	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(IntsArchetype, 100, Entities);

	UMassLLTProcessorBase* Proc = NewTestProcessor<UMassLLTProcessor_A>(EntityManager);
	Proc->EntityQuery.AddRequirement<FTestFragment_Int>(EMassFragmentAccess::ReadWrite);
	Proc->ForEachEntityChunkExecutionFunction = [](FMassExecutionContext& Context) {};

	UMassCompositeProcessor* CompositeProcessor = NewObject<UMassCompositeProcessor>();
	CompositeProcessor->SetGroupName(TEXT("Test"));
	UMassProcessor* ProcPtr = Proc;
	CompositeProcessor->SetProcessors(MakeArrayView(&ProcPtr, 1));

	FMassProcessingContext Context(*EntityManager);
	FGraphEventRef FinishEvent = UE::Mass::Executor::TriggerParallelTasks(*CompositeProcessor, MoveTemp(Context), []() {});

	const bool bProcessingAtDispatchTime = EntityManager->IsProcessing();

	FinishEvent->Wait();

	INFO("IsProcessing reads true immediately after TriggerParallelTasks returns");
	CHECK(bProcessingAtDispatchTime);
	INFO("IsProcessing returns to false once the parallel pipeline has completed");
	CHECK_FALSE(EntityManager->IsProcessing());
}

// Spins (with a generous timeout) until the worker signals the flag, so the launched task cannot get retracted onto
// the waiting thread the way an immediate Wait() call would allow - retraction would defeat off-thread test scenarios.
// A scheduling failure surfaces as a test failure instead of a hang.
inline bool WaitForWorkerFlag(const std::atomic<bool>& bFlag, const double TimeoutSeconds = 30.)
{
	const double StartTime = FPlatformTime::Seconds();
	while (!bFlag)
	{
		if (FPlatformTime::Seconds() - StartTime > TimeoutSeconds)
		{
			return false;
		}
		FPlatformProcess::Sleep(0.001f);
	}
	return true;
}

//-----------------------------------------------------------------------------
// Verifies the game-thread pinning of processing window opens: constructing the
// first processing scope of a window from a worker thread trips the detector,
// while an off-thread scope nested inside a game-thread-held window is silent.
// The detector is a `testableEnsureMsgf` (Mass/EntityManager.h:119), so the
// firing is absorbed by a parameterless FEnsureScope; its count is not asserted
// because ensureMsgf is one-shot per callsite per process.
//-----------------------------------------------------------------------------
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::ProcessingScope::OffThreadWindowOpenDetected", "[Mass][ProcessingScope]")
{
	if (FPlatformProcess::SupportsMultithreading() == false)
	{
		// The off-thread scenarios below need worker threads: without them UE::Tasks::Launch never runs
		// the task until Wait() retracts it onto this thread, defeating the point of the test.
		return;
	}

	{
		// Signals the worker body ran (the scope itself closes at lambda end, after the write);
		// the Wait() below is what guarantees the scope has closed.
		std::atomic<bool> bScopeOpened = false;
		std::atomic<bool> bRanOnGameThread = true;
		UE::Tasks::FTask WorkerTask = UE::Tasks::Launch(UE_SOURCE_LOCATION, [this, &bScopeOpened, &bRanOnGameThread]()
			{
				// The ensure handler FEnsureScope installs is thread-local, so the absorber has to live on the
				// thread that trips the detector - a scope on the game thread would leave this ensure unhandled.
				FEnsureScope EnsureScope;

				bRanOnGameThread = IsInGameThread();
				FMassEntityManager::FScopedProcessing ProcessingScope = EntityManager->NewProcessingScope();
				bScopeOpened = true;
			});
		const bool bWorkerFinished = WaitForWorkerFlag(bScopeOpened);
		WorkerTask.Wait();
		INFO("The worker task is expected to finish within the wait budget");
		CHECK(bWorkerFinished);
		INFO("The worker body is expected to run off the game thread");
		CHECK_FALSE(bRanOnGameThread.load());
	}

	{
		FMassEntityManager::FScopedProcessing WindowScope = EntityManager->NewProcessingScope();

		std::atomic<bool> bScopeOpened = false;
		UE::Tasks::FTask WorkerTask = UE::Tasks::Launch(UE_SOURCE_LOCATION, [this, &bScopeOpened]()
			{
				FMassEntityManager::FScopedProcessing NestedScope = EntityManager->NewProcessingScope();
				bScopeOpened = true;
			});
		const bool bWorkerFinished = WaitForWorkerFlag(bScopeOpened);
		WorkerTask.Wait();
		INFO("The nested-scope worker task is expected to finish within the wait budget");
		CHECK(bWorkerFinished);
	}

	INFO("IsProcessing settles back to false after both windows close");
	CHECK_FALSE(EntityManager->IsProcessing());
}

//-----------------------------------------------------------------------------
// Verifies the RequiresDeferredCommands decision matrix: false on the game
// thread when no processing is in flight, true on the game thread while a
// processing scope is held, and true from any other thread regardless of the
// processing state.
//-----------------------------------------------------------------------------
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::ProcessingScope::RequiresDeferredCommandsMatrix", "[Mass][ProcessingScope]")
{
	INFO("Direct mutation is allowed on the game thread when no processing is in flight");
	CHECK_FALSE(EntityManager->RequiresDeferredCommands());

	{
		FMassEntityManager::FScopedProcessing ProcessingScope = EntityManager->NewProcessingScope();
		INFO("Commands must be deferred on the game thread while processing is in flight");
		CHECK(EntityManager->RequiresDeferredCommands());
	}

	if (FPlatformProcess::SupportsMultithreading() == false)
	{
		// The off-thread part of the matrix needs worker threads: without them UE::Tasks::Launch never runs
		// the task until Wait() retracts it onto this thread, and the query would report the game thread.
		return;
	}

	std::atomic<bool> bDone = false;
	std::atomic<bool> bWorkerRequiresDeferred = false;
	UE::Tasks::FTask WorkerTask = UE::Tasks::Launch(UE_SOURCE_LOCATION, [this, &bDone, &bWorkerRequiresDeferred]()
		{
			bWorkerRequiresDeferred = EntityManager->RequiresDeferredCommands();
			bDone = true;
		});
	const bool bWorkerFinished = WaitForWorkerFlag(bDone);
	WorkerTask.Wait();
	INFO("The worker task is expected to finish within the wait budget");
	CHECK(bWorkerFinished);
	INFO("Commands must always be deferred off the game thread");
	CHECK(bWorkerRequiresDeferred.load());
}

//-----------------------------------------------------------------------------
// Verifies that the command-flush window is observable via IsFlushingCommands
// and that synchronous mutation from within command execution is sanctioned
// (RequiresDeferredCommands returns false there - command lambdas run on the
// game thread during the flush).
//-----------------------------------------------------------------------------
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::ProcessingScope::FlushWindowObservable", "[Mass][ProcessingScope]")
{
	INFO("IsFlushingCommands reads false at rest");
	CHECK_FALSE(EntityManager->IsFlushingCommands());

	// Shared rather than captured by reference: if the flush below does not run the command - the very
	// thing being asserted - it stays queued in the buffer and can run during fixture teardown instead.
	struct FCommandObservations
	{
		bool bFlushing = false;
		bool bRequiresDeferred = true;
	};
	const TSharedRef<FCommandObservations> Observations = MakeShared<FCommandObservations>();
	EntityManager->Defer().PushCommand<FMassDeferredCreateCommand>(
		[Observations](FMassEntityManager& CallbackEntityManager)
		{
			Observations->bFlushing = CallbackEntityManager.IsFlushingCommands();
			Observations->bRequiresDeferred = CallbackEntityManager.RequiresDeferredCommands();
		});
	EntityManager->FlushCommands();

	INFO("IsFlushingCommands reads true while commands are being executed");
	CHECK(Observations->bFlushing);
	INFO("Synchronous mutation from within command execution is sanctioned");
	CHECK_FALSE(Observations->bRequiresDeferred);
	INFO("IsFlushingCommands returns to false after the flush completes");
	CHECK_FALSE(EntityManager->IsFlushingCommands());
}

} // namespace UE::Mass::LLT::ProcessingScopeGuard

UE_ENABLE_OPTIMIZATION_SHIP
