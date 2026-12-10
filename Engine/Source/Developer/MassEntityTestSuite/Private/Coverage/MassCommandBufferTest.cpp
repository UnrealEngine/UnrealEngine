// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AITestsCommon.h"
#include "Async/ParallelFor.h"
#include "HAL/Event.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/Thread.h"
#include "Mass/EntityManager.h"
#include "MassEntityTestTypes.h"
#include "Mass/CommandBuffer.h"
#include "Mass/CommandBufferPool.h"
#include "Mass/Commands.h"
#include "Mass/EntityView.h"
#include "Mass/ExecutionContext.h"
#include "Mass/TestableEnsures.h"
#include "Misc/ScopeExit.h"
#include "Tasks/Task.h"

#define LOCTEXT_NAMESPACE "MassTest"

UE_DISABLE_OPTIMIZATION_SHIP

namespace UE::Mass::Test::Coverage
{

struct FCommands_CancelCommands : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		CA_ASSUME(EntityManager);

		const FMassEntityHandle Entity = EntityManager->CreateEntity(FloatsArchetype);

		// Queue commands
		EntityManager->Defer().AddFragment<FTestFragment_Int>(Entity);
		EntityManager->Defer().AddTag<FTestTag_A>(Entity);

		// Cancel all pending commands
		EntityManager->Defer().CancelCommands();

		// Flush -- should be a no-op
		EntityManager->FlushCommands();

		// Entity should still be in FloatsArchetype with no Int fragment and no tag
		AITEST_EQUAL("Entity still in original archetype", EntityManager->GetArchetypeForEntity(Entity), FloatsArchetype);

		FMassEntityView View(*EntityManager, Entity);
		AITEST_NULL("FTestFragment_Int should NOT be present", View.GetFragmentDataPtr<FTestFragment_Int>());
		AITEST_FALSE("FTestTag_A should NOT be present", View.HasTag<FTestTag_A>());

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FCommands_CancelCommands, "System.Mass.Coverage.CommandBuffer.CancelCommands");

struct FCommands_MoveAppend : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		CA_ASSUME(EntityManager);

		const FMassEntityHandle Entity = EntityManager->CreateEntity(EmptyArchetype);

		// Use the entity manager's deferred command buffer to build up commands,
		// then test MoveAppend by creating a separate buffer and merging it in.
		// Note: FMassCommandBuffer() has a default constructor only, and Flush() is private
		// (only callable by FMassEntityManager). So we work through EntityManager->Defer().
		FMassCommandBuffer SeparateBuffer;
		SeparateBuffer.AddFragment<FTestFragment_Int>(Entity);

		AITEST_TRUE("Separate buffer has pending commands", SeparateBuffer.HasPendingCommands());

		// Add Float via the manager's deferred buffer
		EntityManager->Defer().AddFragment<FTestFragment_Float>(Entity);

		// MoveAppend the separate buffer into the manager's deferred buffer
		EntityManager->Defer().MoveAppend(SeparateBuffer);

		AITEST_FALSE("Separate buffer is empty after MoveAppend", SeparateBuffer.HasPendingCommands());
		AITEST_TRUE("Deferred buffer has pending commands after MoveAppend", EntityManager->Defer().HasPendingCommands());

		// Flush via the entity manager -- both commands should execute
		EntityManager->FlushCommands();

		FMassEntityView View(*EntityManager, Entity);
		AITEST_NOT_NULL("Entity has FTestFragment_Float after flush", View.GetFragmentDataPtr<FTestFragment_Float>());
		AITEST_NOT_NULL("Entity has FTestFragment_Int after flush", View.GetFragmentDataPtr<FTestFragment_Int>());

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FCommands_MoveAppend, "System.Mass.Coverage.CommandBuffer.MoveAppend");

struct FCommands_HasPendingCommands : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		CA_ASSUME(EntityManager);

		AITEST_FALSE("No pending commands initially", EntityManager->Defer().HasPendingCommands());

		const FMassEntityHandle Entity = EntityManager->CreateEntity(FloatsArchetype);
		EntityManager->Defer().AddTag<FTestTag_A>(Entity);

		AITEST_TRUE("Has pending commands after AddTag", EntityManager->Defer().HasPendingCommands());

		EntityManager->FlushCommands();

		AITEST_FALSE("No pending commands after flush", EntityManager->Defer().HasPendingCommands());

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FCommands_HasPendingCommands, "System.Mass.Coverage.CommandBuffer.HasPendingCommands");

// Regression test: PushCommand used to double-forward its pack -- once into
// UE::Mass::Debug::CallCheckBreakpoints and again into Instance.Add. For
// CheckBreakpoints templates taking args by value (e.g. FMassCommandDestroyEntities),
// the first forward moved the pack out and Instance.Add saw empty arguments,
// silently dropping the payload. Only manifests with WITH_MASSENTITY_DEBUG.
struct FCommands_PushCommand_RvalueArrayNotConsumedByBreakpointCheck : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		CA_ASSUME(EntityManager);

		constexpr int32 EntityCount = 5;
		TArray<FMassEntityHandle> EntitiesToDestroy;
		EntityManager->BatchCreateEntities(FloatsArchetype, EntityCount, EntitiesToDestroy);

		// Keep a snapshot so we can verify destruction after EntitiesToDestroy is moved from.
		const TArray<FMassEntityHandle> Snapshot = EntitiesToDestroy;

		for (const FMassEntityHandle& Entity : Snapshot)
		{
			AITEST_TRUE("Entity should be valid after creation", EntityManager->IsEntityValid(Entity));
		}

		// Routes through PushCommand<FMassCommandDestroyEntities>(TArray<FMassEntityHandle>&&)
		// whose CheckBreakpoints<T>(T Entity) accepts by value -- the regression path.
		EntityManager->Defer().DestroyEntities(MoveTemp(EntitiesToDestroy));
		EntityManager->FlushCommands();

		for (const FMassEntityHandle& Entity : Snapshot)
		{
			AITEST_FALSE("Entity should have been destroyed after FlushCommands", EntityManager->IsEntityValid(Entity));
		}

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FCommands_PushCommand_RvalueArrayNotConsumedByBreakpointCheck, "System.Mass.Coverage.CommandBuffer.PushCommand_RvalueArrayNotConsumedByBreakpointCheck");

// Companion regression test for the template-template PushCommand overload:
//   PushCommand<template<typename...> typename TCommand, typename... TArgs>(const FMassEntityHandle, TArgs&&...)
// At some point, this overload forwarded InArgs into CallCheckBreakpoints and then again into Instance.Add.
// Against a command whose CheckBreakpoints takes args by value (FMassCommandAddFragmentInstances), an rvalue
// fragment with heap payload was moved out during the check and arrived empty at Instance.Add, silently dropping its data.
// Uses FTestFragment_Array (non-trivial TArray payload) to make the drop observable.
struct FCommands_PushCommand_TemplateTemplate_RvalueFragmentNotConsumedByBreakpointCheck : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		CA_ASSUME(EntityManager);

		const FMassEntityHandle Entity = EntityManager->CreateEntity(EmptyArchetype);
		AITEST_TRUE("Entity should be valid after creation", EntityManager->IsEntityValid(Entity));

		FTestFragment_Array Fragment;
		Fragment.Value = { 11, 22, 33, 44, 55 };
		const int32 ExpectedNum = Fragment.Value.Num();
		const int32 ExpectedFirst = Fragment.Value[0];
		const int32 ExpectedLast = Fragment.Value[ExpectedNum - 1];

		// Routes through PushCommand<FMassCommandAddFragmentInstances, FTestFragment_Array>(Entity, TArgs&&...)
		// -- the template-template overload that variadic-command templates (AddFragmentInstances, BuildEntity, ...) hit.
		EntityManager->Defer().PushCommand<FMassCommandAddFragmentInstances>(Entity, MoveTemp(Fragment));
		EntityManager->FlushCommands();

		FMassEntityView View(*EntityManager, Entity);
		const FTestFragment_Array* Result = View.GetFragmentDataPtr<FTestFragment_Array>();
		AITEST_NOT_NULL("FTestFragment_Array should have been added", Result);
		AITEST_EQUAL("Array size must survive rvalue push through breakpoint check", Result->Value.Num(), ExpectedNum);
		AITEST_EQUAL("Array first element preserved", Result->Value[0], ExpectedFirst);
		AITEST_EQUAL("Array last element preserved", Result->Value[ExpectedNum - 1], ExpectedLast);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FCommands_PushCommand_TemplateTemplate_RvalueFragmentNotConsumedByBreakpointCheck, "System.Mass.Coverage.CommandBuffer.PushCommand_TemplateTemplate_RvalueFragmentNotConsumedByBreakpointCheck");

#if WITH_MASSENTITY_DEBUG
// Regression test: the full breakpoint evaluation pipeline (UE::Mass::Debug::CallCheckBreakpoints -> TCommand::CheckBreakpoints -> inner
// FBreakpoint helpers) must not copy its fragment arguments.
// Exercises every MassCommands.h command type that declares a static CheckBreakpoints method,
// parameterizing fragment-bearing ones with FTestFragment_CopyProbe so any by-value parameter
// in any layer trips the probe's copy counter. Errors are accumulated so a single regression
// does not mask other commands in the same run.
struct FCommands_CheckBreakpoints_NoCopies : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		// Sanity: ensure the probe's counters actually work, so 0 results mean something.
		// `B(A)` (lvalue) and `B(MoveTemp(A))` (rvalue) are constructions the compiler may
		// not elide, so each counter should observe exactly one bump.
		{
			FTestFragment_CopyProbe::ResetCounts();
			FTestFragment_CopyProbe A;
			FTestFragment_CopyProbe B(A);
			(void)B;
			AITEST_EQUAL("Probe sanity: copy ctor bumps CopyCount", FTestFragment_CopyProbe::GetCopyCount(), 1);
			AITEST_EQUAL("Probe sanity: copy ctor leaves MoveCount alone", FTestFragment_CopyProbe::GetMoveCount(), 0);
		}
		{
			FTestFragment_CopyProbe::ResetCounts();
			FTestFragment_CopyProbe A;
			FTestFragment_CopyProbe B(MoveTemp(A));
			(void)B;
			AITEST_EQUAL("Probe sanity: move ctor bumps MoveCount", FTestFragment_CopyProbe::GetMoveCount(), 1);
			AITEST_EQUAL("Probe sanity: move ctor leaves CopyCount alone", FTestFragment_CopyProbe::GetCopyCount(), 0);
		}

		const FMassEntityHandle EntityHandle;
		const TArray<FMassEntityHandle> EntitiesArray;
		const TConstArrayView<FMassEntityHandle> EntitiesView = EntitiesArray;

		FTestFragment_CopyProbe Probe;
		FTestFragment_CopyProbe Probe1;
		FTestFragment_CopyProbe Probe2;

		bool bPipelineClean = true;
		auto AssertNoCopiesOrMoves = [this, &bPipelineClean](const TCHAR* Label)
		{
			const int32 Copies = FTestFragment_CopyProbe::GetCopyCount();
			const int32 Moves = FTestFragment_CopyProbe::GetMoveCount();
			if (Copies != 0 || Moves != 0)
			{
				GetTestRunner().AddError(FString::Printf(TEXT("%s: expected 0 copies and 0 moves, saw %d copies and %d moves"), Label, Copies, Moves));
				bPipelineClean = false;
			}
		};

		// --- Fragment-instance-bearing commands (the layers where by-value would bite) ---

		// FMassCommandAddFragmentInstances<TOthers...>::CheckBreakpoints(handle, TOthers...)
		FTestFragment_CopyProbe::ResetCounts();
		UE::Mass::Debug::CallCheckBreakpoints<FMassCommandAddFragmentInstances<FTestFragment_CopyProbe>>(EntityHandle, Probe);
		AssertNoCopiesOrMoves(TEXT("FMassCommandAddFragmentInstances<single>"));

		FTestFragment_CopyProbe::ResetCounts();
		UE::Mass::Debug::CallCheckBreakpoints<FMassCommandAddFragmentInstances<FTestFragment_CopyProbe, FTestFragment_CopyProbe>>(EntityHandle, Probe1, Probe2);
		AssertNoCopiesOrMoves(TEXT("FMassCommandAddFragmentInstances<pack>"));

		// FMassCommandBuildEntity<TOthers...> inherits CheckBreakpoints from AddFragmentInstances.
		// (Covered for documentation; its Add() override uses CheckCreateEntityBreakpoints, which
		//  is not a static CheckBreakpoints and is out of scope for this test.)
		FTestFragment_CopyProbe::ResetCounts();
		UE::Mass::Debug::CallCheckBreakpoints<FMassCommandBuildEntity<FTestFragment_CopyProbe>>(EntityHandle, Probe);
		AssertNoCopiesOrMoves(TEXT("FMassCommandBuildEntity"));

		// Note: FMassCommandBuildEntityWithSharedFragments has no CheckBreakpoints method --
		// breakpoint firing for that command lives in its Add() override (which folds shared
		// fragment types into the check). The deprecated FMassCommand*Internal variants still
		// take fragments by value; they are scheduled for removal in 5.9 and intentionally
		// not covered here.

		// --- Commands whose CheckBreakpoints take only handles/views ---
		// These signatures don't accept fragment instances, so the fragment-copy probe can't
		// observe anything here. The calls are still made so that (a) a future addition of a
		// by-value fragment parameter to these signatures shows up on the probe, and (b) the
		// instantiations themselves compile. Note: the probe cannot detect a TArray<FMassEntityHandle>
		// copy if FMassCommandDestroyEntities::CheckBreakpoints<T>(T) ever regresses to by-value --
		// that class of regression is caught by PushCommand_RvalueArrayNotConsumedByBreakpointCheck.

		// FMassCommandDestroyEntities::CheckBreakpoints<T>(T Entity)
		FTestFragment_CopyProbe::ResetCounts();
		UE::Mass::Debug::CallCheckBreakpoints<FMassCommandDestroyEntities>(EntityHandle);
		UE::Mass::Debug::CallCheckBreakpoints<FMassCommandDestroyEntities>(EntitiesView);
		AssertNoCopiesOrMoves(TEXT("FMassCommandDestroyEntities"));

		// FMassCommandRemoveElements<TTypes...>::CheckBreakpoints(handle|view)
		FTestFragment_CopyProbe::ResetCounts();
		UE::Mass::Debug::CallCheckBreakpoints<FMassCommandRemoveElements<FTestFragment_CopyProbe>>(EntityHandle);
		UE::Mass::Debug::CallCheckBreakpoints<FMassCommandRemoveElements<FTestFragment_CopyProbe>>(EntitiesView);
		AssertNoCopiesOrMoves(TEXT("FMassCommandRemoveElements"));

		// FMassCommandAddElements<TTypes...>::CheckBreakpoints(handle|view)
		FTestFragment_CopyProbe::ResetCounts();
		UE::Mass::Debug::CallCheckBreakpoints<FMassCommandAddElements<FTestFragment_CopyProbe>>(EntityHandle);
		UE::Mass::Debug::CallCheckBreakpoints<FMassCommandAddElements<FTestFragment_CopyProbe>>(EntitiesView);
		AssertNoCopiesOrMoves(TEXT("FMassCommandAddElements"));

		// FMassCommandSwapTags<TOld, TNew>::CheckBreakpoints(handle|view)
		FTestFragment_CopyProbe::ResetCounts();
		UE::Mass::Debug::CallCheckBreakpoints<FMassCommandSwapTags<FTestTag_A, FTestTag_B>>(EntityHandle);
		UE::Mass::Debug::CallCheckBreakpoints<FMassCommandSwapTags<FTestTag_A, FTestTag_B>>(EntitiesView);
		AssertNoCopiesOrMoves(TEXT("FMassCommandSwapTags"));

		return bPipelineClean;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FCommands_CheckBreakpoints_NoCopies, "System.Mass.Coverage.CommandBuffer.CheckBreakpoints_NoCopies");
#endif // WITH_MASSENTITY_DEBUG

#if WITH_MASSENTITY_DEBUG
// Verifies buffer recycling by identity: the pooled-buffer-count assertion proves the handed-back instance is
// alive inside the pool, which is what makes the subsequent pointer comparison sound (neither dangling nor
// reusable by the allocator). That proof only exists in WITH_MASSENTITY_DEBUG builds, so - like the other
// debug-observability tests here - the whole test is gated to never report a vacuous or unsound pass elsewhere.
struct FCommandBufferPool_Recycling : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		CA_ASSUME(EntityManager);

		UE::Mass::FCommandBufferPool& Pool = EntityManager->GetCommandBufferPool();

		// the count and identity observations below assume a pristine pool (acquiring from a populated pool pops
		// rather than allocates, shifting every expectation), so assert the baseline instead of silently relying on it
		AITEST_EQUAL("Pool starts out empty in this fixture", Pool.DebugGetPooledBufferCount(), 0);

		const FMassCommandBuffer* FirstBufferAddress = nullptr;
		bool bAcquiredBufferValid = false;
		bool bAcquiredBufferEmpty = false;
		{
			// no failing assertions while the handle is alive - an early return unwinding through the handle's
			// destructor would run the pool's release checks on the very state just reported bad
			UE::Mass::FCommandBufferPool::FScopedCommandBuffer ScopedBuffer(Pool);
			bAcquiredBufferValid = ScopedBuffer.GetCommandBuffer().IsValid();
			if (bAcquiredBufferValid)
			{
				bAcquiredBufferEmpty = (ScopedBuffer.GetCommandBuffer()->HasPendingCommands() == false);
				FirstBufferAddress = ScopedBuffer.GetCommandBuffer().Get();
			}
		}
		AITEST_TRUE("Acquired buffer is valid", bAcquiredBufferValid);
		AITEST_TRUE("Acquired buffer is empty", bAcquiredBufferEmpty);
		AITEST_EQUAL("Handed-back buffer is held by the pool", Pool.DebugGetPooledBufferCount(), 1);
		{
			UE::Mass::FCommandBufferPool::FScopedCommandBuffer ScopedBuffer(Pool);
			AITEST_TRUE("Reacquired buffer is the recycled instance", ScopedBuffer.GetCommandBuffer().Get() == FirstBufferAddress);
		}

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FCommandBufferPool_Recycling, "System.Mass.Coverage.CommandBuffer.PoolRecycling");
#endif // WITH_MASSENTITY_DEBUG

// Exercises the pool the way FMassProcessorTask::DoTask uses it: acquire a buffer, push commands to it,
// move the commands over to the main command buffer, let the buffer return to the pool, flush the main buffer.
struct FCommandBufferPool_RoundTripWithCommands : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		CA_ASSUME(EntityManager);

		const FMassEntityHandle Entity = EntityManager->CreateEntity(FloatsArchetype);

		{
			UE::Mass::FCommandBufferPool::FScopedCommandBuffer ScopedBuffer(EntityManager->GetCommandBufferPool());
			ScopedBuffer.GetCommandBuffer()->AddFragment<FTestFragment_Int>(Entity);
			AITEST_TRUE("Buffer has pending commands after push", ScopedBuffer.GetCommandBuffer()->HasPendingCommands());

			EntityManager->Defer().MoveAppend(*ScopedBuffer.GetCommandBuffer());
			const bool bBufferEmptyAfterMoveAppend = (ScopedBuffer.GetCommandBuffer()->HasPendingCommands() == false);
			if (bBufferEmptyAfterMoveAppend == false)
			{
				// neutralize the leftovers so the scoped release stays clean and the assertion below gets to
				// report the failure, instead of the pool's empty-buffer check firing on the very same condition
				ScopedBuffer.GetCommandBuffer()->CancelCommands();
			}
			AITEST_TRUE("Buffer is empty after MoveAppend", bBufferEmptyAfterMoveAppend);
		}

		EntityManager->FlushCommands();

		FMassEntityView View(*EntityManager, Entity);
		AITEST_NOT_NULL("Entity has FTestFragment_Int after flush", View.GetFragmentDataPtr<FTestFragment_Int>());

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FCommandBufferPool_RoundTripWithCommands, "System.Mass.Coverage.CommandBuffer.PoolRoundTripWithCommands");

// Lets the task scheduler run many workers against the pool at once: every worker acquires a buffer, pushes a
// command from whichever thread runs it, and merges into the shared main command buffer - a cross-thread
// operation MoveAppend supports by locking the destination - before handing its buffer back. Verifies every
// command survives whatever schedule ParallelFor actually picks; the growth cap and the lock-contention fallback
// are each pinned by the WITH_MASSENTITY_DEBUG-only FCommandBufferPool_GrowthCap assertion and
// FCommandBufferPool_ContentionFallback test respectively.
struct FCommandBufferPool_ConcurrentAcquireRelease : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		CA_ASSUME(EntityManager);

		constexpr int32 NumWorkers = 200;
		TArray<FMassEntityHandle> Entities;
		EntityManager->BatchCreateEntities(FloatsArchetype, NumWorkers, Entities);
		AITEST_EQUAL("All requested entities have been created", Entities.Num(), NumWorkers);

		UE::Mass::FCommandBufferPool& Pool = EntityManager->GetCommandBufferPool();
		FMassCommandBuffer& MainBuffer = EntityManager->Defer();

		ParallelFor(NumWorkers, [&Pool, &MainBuffer, &Entities](const int32 Index)
			{
				UE::Mass::FCommandBufferPool::FScopedCommandBuffer ScopedBuffer(Pool);
				ScopedBuffer.GetCommandBuffer()->AddFragment<FTestFragment_Int>(Entities[Index]);
				MainBuffer.MoveAppend(*ScopedBuffer.GetCommandBuffer());
			});

		EntityManager->FlushCommands();

		for (const FMassEntityHandle& Entity : Entities)
		{
			FMassEntityView View(*EntityManager, Entity);
			AITEST_NOT_NULL("Every entity got its deferred fragment", View.GetFragmentDataPtr<FTestFragment_Int>());
		}

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FCommandBufferPool_ConcurrentAcquireRelease, "System.Mass.Coverage.CommandBuffer.PoolConcurrentAcquireRelease");

#if WITH_MASSENTITY_DEBUG
// Pins the pool's lock-contention fallback deterministically: the pool lock is held from a second thread while
// Acquire runs on the test thread, so contention is judged by every write lock's actual job - rejecting a
// concurrent writer - rather than by how a given platform's primitive treats a *same-thread* re-lock attempt.
// POSIX leaves same-thread re-entry into a held rwlock undefined, and at least one first-party platform's
// TryWriteLock quietly succeeds in that case, which starved the fallback path this test exists to pin (the
// original same-thread FDebugPoolLockScope version of this test deterministically reported a miss count of 0 on
// that platform). Cross-thread contention has no such ambiguity: no thread but the lock holder can win a write
// lock while it's held. No timing or scheduling assumptions involved beyond the holder signalling once it has
// the lock. Everything is observed while the lock is contended but asserted only once the holder is released
// and joined and the handle is gone: an assertion failing any earlier would unwind the handle's release into
// the lock the holder still owns and hang the run instead of reporting. The whole test exists only in
// WITH_MASSENTITY_DEBUG builds - everything it observes does too - so it never reports a vacuous pass
// elsewhere, except on single-threaded configurations, which cannot produce cross-thread contention and bail
// out early.
struct FCommandBufferPool_ContentionFallback : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		CA_ASSUME(EntityManager);

		// without threads FThread never runs the holder lambda below and the handshake would wait forever
		if (FPlatformProcess::SupportsMultithreading() == false)
		{
			return true;
		}

		UE::Mass::FCommandBufferPool& Pool = EntityManager->GetCommandBufferPool();

		// baseline-relative so the test measures the delta caused by the contended acquire below, staying
		// independent of any pool history accumulated by the fixture
		const int32 MissCountBefore = Pool.DebugGetContentionMissCount();

		FEventRef LockHeldEvent(EEventMode::ManualReset);
		FEventRef ReleaseLockEvent(EEventMode::ManualReset);

		FThread LockHolderThread(TEXT("PoolContentionFallbackLockHolder"), [&Pool, &LockHeldEvent, &ReleaseLockEvent]()
			{
				UE::Mass::FCommandBufferPool::FDebugPoolLockScope LockScope(Pool);
				LockHeldEvent->Trigger();
				ReleaseLockEvent->Wait();
			});
		LockHeldEvent->Wait();

		// observed now, asserted only below - an assertion failing while the holder owns the lock would unwind
		// the handle's release into that lock and hang instead of reporting (see the comment above the test)
		int32 MissCountAfterAcquire = 0;
		bool bContendedBufferValid = false;
		{
			UE::Mass::FCommandBufferPool::FScopedCommandBuffer ContendedBuffer(Pool);
			MissCountAfterAcquire = Pool.DebugGetContentionMissCount();
			bContendedBufferValid = ContendedBuffer.GetCommandBuffer().IsValid();

			// release the holder's lock before the handle destructs - Release blocks on the pool lock
			ReleaseLockEvent->Trigger();
			LockHolderThread.Join();
		}

		AITEST_EQUAL("Acquiring while another thread holds the pool lock takes the contention fallback"
			, MissCountAfterAcquire, MissCountBefore + 1);
		AITEST_TRUE("The contention fallback still hands out a valid buffer", bContendedBufferValid);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FCommandBufferPool_ContentionFallback, "System.Mass.Coverage.CommandBuffer.PoolContentionFallback");
#endif // WITH_MASSENTITY_DEBUG

// Pins the pool's growth cap deterministically: holding more scoped buffers than the cap allows and then
// releasing them all leaves the pool holding exactly the default cap - the excess gets destroyed on release.
// Gated whole: what it verifies is only observable under WITH_MASSENTITY_DEBUG.
#if WITH_MASSENTITY_DEBUG
struct FCommandBufferPool_GrowthCap : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		CA_ASSUME(EntityManager);

		UE::Mass::FCommandBufferPool& Pool = EntityManager->GetCommandBufferPool();

		// asserts the default cap specifically: the entity manager's pool is a plain FCommandBufferPool, so
		// nothing can raise its cap (only FAccumulatingCommandBufferPool::DrainTo does that)
		constexpr int32 NumBuffers = UE::Mass::FCommandBufferPool::DefaultMaxPooledBuffers + 8;
		TArray<TUniquePtr<UE::Mass::FCommandBufferPool::FScopedCommandBuffer>> Buffers;
		Buffers.Reserve(NumBuffers);
		for (int32 BufferIndex = 0; BufferIndex < NumBuffers; ++BufferIndex)
		{
			Buffers.Add(MakeUnique<UE::Mass::FCommandBufferPool::FScopedCommandBuffer>(Pool));
		}

		// releases all the buffers; the pool retains the default cap's worth of them and the excess gets destroyed
		Buffers.Reset();

		AITEST_EQUAL("Pool holds exactly the cap's worth of buffers"
			, Pool.DebugGetPooledBufferCount(), UE::Mass::FCommandBufferPool::DefaultMaxPooledBuffers);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FCommandBufferPool_GrowthCap, "System.Mass.Coverage.CommandBuffer.PoolGrowthCap");
#endif // WITH_MASSENTITY_DEBUG

// Exercises FAccumulatingCommandBufferPool the way FProcessingQueue uses it: workers acquire buffers, push
// commands, hand them back still-full via AddToPendingMerge, and the host drains everything into one target
// buffer at the end, which also recycles the emptied buffers.
struct FAccumulatingPool_AccumulateAndDrain : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		CA_ASSUME(EntityManager);

		UE::Mass::FAccumulatingCommandBufferPool Pool;

		constexpr int32 NumBuffers = 2;
		TArray<FMassEntityHandle> Entities;
		EntityManager->BatchCreateEntities(FloatsArchetype, NumBuffers, Entities);
		AITEST_EQUAL("All requested entities have been created", Entities.Num(), NumBuffers);

		// Flush stable-sorts by operation type only, so same-type commands replay in append order and the final
		// witness value identifies which buffer ran last. Shared rather than a stack local because the command
		// outlives this scope.
		const TSharedPtr<int32> OrderWitness = MakeShared<int32>(INDEX_NONE);
		for (int32 BufferIndex = 0; BufferIndex < NumBuffers; ++BufferIndex)
		{
			TSharedPtr<FMassCommandBuffer> CommandBuffer = Pool.Acquire();
			CommandBuffer->AddFragment<FTestFragment_Int>(Entities[BufferIndex]);
			CommandBuffer->PushCommand<FMassDeferredSetCommand>([OrderWitness, BufferIndex](FMassEntityManager&)
				{
					*OrderWitness = BufferIndex;
				});
			// regression guard: the hand-over happens while a second reference is still live, the way
			// FProcessorWorker's execution context keeps one until its worker frame unwinds - AddToPendingMerge
			// must keep tolerating that (nothing observes the alias here beyond the hand-over going through)
			TSharedPtr<FMassCommandBuffer> TransientAlias = CommandBuffer;
			Pool.AddToPendingMerge(MoveTemp(CommandBuffer));
		}

		// captured while the pool is unbalanced, asserted once it is not: an assertion unwinding here would trip
		// the pool's destructor ensures
		bool bRecycledBufferCameBackEmpty = false;
#if WITH_MASSENTITY_DEBUG
		const int32 PooledBeforeDrain = Pool.DebugGetPooledBufferCount();
#endif // WITH_MASSENTITY_DEBUG
		Pool.DrainTo(EntityManager->Defer());
#if WITH_MASSENTITY_DEBUG
		const int32 PooledAfterDrain = Pool.DebugGetPooledBufferCount();
		int32 PooledAfterReacquire = INDEX_NONE;
#endif // WITH_MASSENTITY_DEBUG
		{
			// a post-drain acquisition draws on the buffers the drain just recycled and gets them back empty
			TSharedPtr<FMassCommandBuffer> RecycledBuffer = Pool.Acquire();
#if WITH_MASSENTITY_DEBUG
			PooledAfterReacquire = Pool.DebugGetPooledBufferCount();
#endif // WITH_MASSENTITY_DEBUG
			bRecycledBufferCameBackEmpty = (RecycledBuffer->HasPendingCommands() == false);
			Pool.AddToPendingMerge(MoveTemp(RecycledBuffer));
		}
		Pool.DrainTo(EntityManager->Defer());

		// the pool is balanced from here on: every acquired buffer has been handed back and drained
#if WITH_MASSENTITY_DEBUG
		AITEST_EQUAL("Pending buffers are not recycled before the drain", PooledBeforeDrain, 0);
		AITEST_EQUAL("Drained buffers get recycled", PooledAfterDrain, NumBuffers);
		AITEST_EQUAL("Acquire pops a recycled buffer rather than allocating", PooledAfterReacquire, NumBuffers - 1);
#endif // WITH_MASSENTITY_DEBUG
		AITEST_TRUE("The recycled buffer comes back empty", bRecycledBufferCameBackEmpty);

		EntityManager->FlushCommands();

		AITEST_EQUAL("Commands were merged in hand-over order", *OrderWitness, NumBuffers - 1);
		for (const FMassEntityHandle& Entity : Entities)
		{
			FMassEntityView View(*EntityManager, Entity);
			AITEST_NOT_NULL("Deferred fragment arrived through the drain", View.GetFragmentDataPtr<FTestFragment_Int>());
		}

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FAccumulatingPool_AccumulateAndDrain, "System.Mass.Coverage.CommandBuffer.AccumulatingPoolDrain");

// The drain contract: a hand-over lands in the drain that follows it, and one issued after a drain returned
// stays parked until the next. Both landings are pinned here, with the hand-overs strictly ordered against the
// drains - which is what the contract requires of callers, and what makes the per-drain attribution asserted
// below deterministic. AccumulatingPoolHandOverRacingDrain below covers an unordered hand-over, where DrainTo
// treats the outstanding acquisition as a host bug and does not define which drain the hand-over lands in, so
// attribution is not asserted there.
struct FAccumulatingPool_HandOverBetweenDrains : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		CA_ASSUME(EntityManager);

		UE::Mass::FAccumulatingCommandBufferPool Pool;

		constexpr int32 NumBuffers = 2;
		TArray<FMassEntityHandle> Entities;
		EntityManager->BatchCreateEntities(FloatsArchetype, NumBuffers, Entities);
		AITEST_EQUAL("All requested entities have been created", Entities.Num(), NumBuffers);

		// a target buffer per drain, flushed before the next hand-over, so which drain carried which commands is
		// observable; draining both into Defer() and flushing once would pass even if the first carried nothing
		TSharedPtr<FMassCommandBuffer> FirstTarget = MakeShared<FMassCommandBuffer>();
		TSharedPtr<FMassCommandBuffer> SecondTarget = MakeShared<FMassCommandBuffer>();

		// neither acquisition straddles a drain - holding one across is the case DrainTo's entry check rejects
		TSharedPtr<FMassCommandBuffer> UpFrontBuffer = Pool.Acquire();
		// weak rather than raw: it does not count toward TSharedPtr::IsUnique, so the drain still recycles, and
		// it proves the object survived rather than only that an address matches
		const TWeakPtr<FMassCommandBuffer> UpFrontWeak = UpFrontBuffer;
		UpFrontBuffer->AddFragment<FTestFragment_Int>(Entities[0]);
		Pool.AddToPendingMerge(MoveTemp(UpFrontBuffer));

		Pool.DrainTo(*FirstTarget);
		EntityManager->FlushCommands(FirstTarget);

		// every acquisition so far has been handed back and drained, so the assertions in this block cannot
		// unwind through the pool's destructor ensures
		AITEST_TRUE("The first drain kept the up-front buffer alive rather than destroying it", UpFrontWeak.IsValid());
#if WITH_MASSENTITY_DEBUG
		AITEST_EQUAL("The first drain recycled the up-front hand-over", Pool.DebugGetPooledBufferCount(), 1);
#endif // WITH_MASSENTITY_DEBUG
		AITEST_NOT_NULL("The up-front hand-over was carried by the first drain"
			, FMassEntityView(*EntityManager, Entities[0]).GetFragmentDataPtr<FTestFragment_Int>());
		AITEST_NULL("The first drain carried nothing that had not been handed over yet"
			, FMassEntityView(*EntityManager, Entities[1]).GetFragmentDataPtr<FTestFragment_Int>());

		TSharedPtr<FMassCommandBuffer> LateBuffer = Pool.Acquire();
		// observed while the acquisition is outstanding, asserted below once it is not: asserting here would
		// unwind with the buffer still counted and the pool's destructor ensure would bury the real failure
		const bool bLateAcquisitionReusedBuffer = (LateBuffer == UpFrontWeak.Pin());
		LateBuffer->AddFragment<FTestFragment_Int>(Entities[1]);
		Pool.AddToPendingMerge(MoveTemp(LateBuffer));

		Pool.DrainTo(*SecondTarget);
		EntityManager->FlushCommands(SecondTarget);

		// identity rather than a pooled count, so it cannot pass for an unrelated reason
		AITEST_TRUE("The late acquisition reused the recycled buffer object", bLateAcquisitionReusedBuffer);
		AITEST_NOT_NULL("The parked hand-over was carried by the second drain"
			, FMassEntityView(*EntityManager, Entities[1]).GetFragmentDataPtr<FTestFragment_Int>());

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FAccumulatingPool_HandOverBetweenDrains, "System.Mass.Coverage.CommandBuffer.AccumulatingPoolHandOverBetweenDrains");

// FlushCommands(Buffer) refuses to flush while a processing scope is open (the guard is expected to trip), but
// it still takes ownership of the caller's commands: they are appended and carried by the next flush rather
// than dying with the caller's buffer.
struct FCommands_FlushDuringProcessingAppends : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		CA_ASSUME(EntityManager);
		FInProgressTestScope EnsureScope;

		const FMassEntityHandle Entity = EntityManager->CreateEntity(FloatsArchetype);

		TSharedPtr<FMassCommandBuffer> Buffer = MakeShared<FMassCommandBuffer>();
		Buffer->AddFragment<FTestFragment_Int>(Entity);

		{
			FMassEntityManager::FScopedProcessing ProcessingScope = EntityManager->NewProcessingScope();
			EntityManager->FlushCommands(Buffer);

			AITEST_FALSE("The refused flush hands the commands over to the manager", Buffer->HasPendingCommands());
			AITEST_NULL("No command has been executed while processing is still active"
				, FMassEntityView(*EntityManager, Entity).GetFragmentDataPtr<FTestFragment_Int>());
		}

		EntityManager->FlushCommands();

		AITEST_NOT_NULL("The handed-over command was carried by the next flush"
			, FMassEntityView(*EntityManager, Entity).GetFragmentDataPtr<FTestFragment_Int>());

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FCommands_FlushDuringProcessingAppends, "System.Mass.Coverage.CommandBuffer.FlushDuringProcessingAppends");

// FlushCommands(Buffer) called off the game thread refuses to flush (the guard is expected to trip) and
// declines ownership: the caller's commands are cancelled deterministically on the calling thread. A
// manager-owned buffer is exempt - its commands stay pending and are carried by the next regular flush.
struct FCommands_FlushOffGameThreadCancels : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		CA_ASSUME(EntityManager);
		FInProgressTestScope EnsureScope;

		// UE::Tasks::Launch only promises a worker thread where workers exist; without them the task would run
		// inline and the completion spin below would never be serviced
		if (FPlatformProcess::SupportsMultithreading() == false)
		{
			return true;
		}

		TArray<FMassEntityHandle> Entities;
		EntityManager->BatchCreateEntities(FloatsArchetype, 2, Entities);
		AITEST_EQUAL("All requested entities have been created", Entities.Num(), 2);

		TSharedPtr<FMassCommandBuffer> ExternalBuffer = MakeShared<FMassCommandBuffer>();
		ExternalBuffer->AddFragment<FTestFragment_Int>(Entities[0]);

		// execution contexts alias the manager's currently open buffer (see CreateExecutionContext), which is
		// how a manager-owned buffer legitimately ends up passed to FlushCommands
		FMassExecutionContext ExecutionContext = EntityManager->CreateExecutionContext(/*DeltaSeconds=*/0.f);
		const TSharedPtr<FMassCommandBuffer> ManagerBuffer = ExecutionContext.GetSharedDeferredCommandBuffer();
		AITEST_NOT_NULL("The execution context aliases a manager-owned buffer", ManagerBuffer.Get());
		ManagerBuffer->AddFragment<FTestFragment_Int>(Entities[1]);

		bool bRanOnGameThread = true;
		const UE::Tasks::FTask FlushTask = UE::Tasks::Launch(TEXT("Mass Test Off-Thread Flush"),
			[this, &ExternalBuffer, &ManagerBuffer, &bRanOnGameThread]()
			{
				bRanOnGameThread = IsInGameThread();
				EntityManager->FlushCommands(ExternalBuffer);
				EntityManager->FlushCommands(ManagerBuffer);
			});

		// busy-wait rather than Wait(): waiting could retract the task and run it inline on the game thread,
		// which would flush for real instead of exercising the off-thread refusal
		while (FlushTask.IsCompleted() == false)
		{
			FPlatformProcess::Yield();
		}
		AITEST_FALSE("The flushing task ran off the game thread", bRanOnGameThread);

		AITEST_FALSE("The off-thread flush cancelled the external buffer's commands", ExternalBuffer->HasPendingCommands());
		AITEST_TRUE("The off-thread flush left the manager-owned buffer's commands pending", ManagerBuffer->HasPendingCommands());

		EntityManager->FlushCommands();

		AITEST_NULL("The cancelled command never ran"
			, FMassEntityView(*EntityManager, Entities[0]).GetFragmentDataPtr<FTestFragment_Int>());
		AITEST_NOT_NULL("The manager-owned buffer's command was carried by the regular flush"
			, FMassEntityView(*EntityManager, Entities[1]).GetFragmentDataPtr<FTestFragment_Int>());

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FCommands_FlushOffGameThreadCancels, "System.Mass.Coverage.CommandBuffer.FlushOffGameThreadCancels");

// The uninitialized/deinitialized failure path: a manager that cannot run commands cancels the buffer's
// commands regardless of ownership - with no flush left to carry them, the manager-owned exemption the
// other failure paths grant does not apply here.
struct FCommands_FlushOnUninitializedManagerCancels : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		CA_ASSUME(EntityManager);

		// command content never executes on these managers, so an entity of the test's own manager will do
		const FMassEntityHandle Entity = EntityManager->CreateEntity(FloatsArchetype);

		{
			const TSharedRef<FMassEntityManager> UninitializedManager = MakeShareable(new FMassEntityManager());
			const TSharedPtr<FMassCommandBuffer> Buffer = MakeShared<FMassCommandBuffer>();
			Buffer->AddFragment<FTestFragment_Int>(Entity);

			UninitializedManager->FlushCommands(Buffer);
			AITEST_FALSE("The uninitialized manager cancelled the external buffer's commands", Buffer->HasPendingCommands());
			// an emptied buffer alone cannot tell cancellation from execution; the fragment's absence can
			AITEST_NULL("The cancelled command never ran"
				, FMassEntityView(*EntityManager, Entity).GetFragmentDataPtr<FTestFragment_Int>());
		}

		{
			// a processing scope can be opened on a manager that was never initialized - NewProcessingScope only
			// touches the window state built by the constructor - and the uninitialized state has to win over the
			// during-processing hand-over, whose AppendCommands would reach into the still-unpopulated
			// DeferredCommandBuffers. No FInProgressTestScope: the initialization-state branch returns before the
			// processing ensure, so a regression announces itself
			const TSharedRef<FMassEntityManager> UninitializedManager = MakeShareable(new FMassEntityManager());
			const TSharedPtr<FMassCommandBuffer> Buffer = MakeShared<FMassCommandBuffer>();
			Buffer->AddFragment<FTestFragment_Int>(Entity);

			FMassEntityManager::FScopedProcessing ProcessingScope = UninitializedManager->NewProcessingScope();
			UninitializedManager->FlushCommands(Buffer);
			AITEST_FALSE("The uninitialized manager cancelled the commands rather than handing them over"
				, Buffer->HasPendingCommands());
			AITEST_NULL("The cancelled command never ran"
				, FMassEntityView(*EntityManager, Entity).GetFragmentDataPtr<FTestFragment_Int>());
		}

		{
			const TSharedRef<FMassEntityManager> LocalManager = MakeShareable(new FMassEntityManager());
			FMassEntityManagerStorageInitParams InitializationParams;
			InitializationParams.Emplace<FMassEntityManager_InitParams_Concurrent>();
			LocalManager->Initialize(InitializationParams);

			FMassExecutionContext LocalContext = LocalManager->CreateExecutionContext(/*DeltaSeconds=*/0.f);
			const TSharedPtr<FMassCommandBuffer> ManagerBuffer = LocalContext.GetSharedDeferredCommandBuffer();
			AITEST_NOT_NULL("The execution context aliases a manager-owned buffer", ManagerBuffer.Get());

			LocalManager->Deinitialize();
			// pushed after Deinitialize's clean-up, so the buffer holds pending commands on the deinitialized path
			ManagerBuffer->AddFragment<FTestFragment_Int>(Entity);

			LocalManager->FlushCommands(ManagerBuffer);
			AITEST_FALSE("The deinitialized manager cancelled its own buffer's commands", ManagerBuffer->HasPendingCommands());
			AITEST_NULL("The cancelled command never ran"
				, FMassEntityView(*EntityManager, Entity).GetFragmentDataPtr<FTestFragment_Int>());
		}

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FCommands_FlushOnUninitializedManagerCancels, "System.Mass.Coverage.CommandBuffer.FlushOnUninitializedManagerCancels");

// Races a hand-over against a drain, which callers are required not to do (see DrainTo). The drain's
// outstanding-acquisition check may or may not fire - AddToPendingMerge decrements its counter after releasing
// PendingLock, while DrainTo reads that counter before taking it - so FInProgressTestScope lets it run either way. What
// must hold whatever the interleaving: the buffer is neither lost nor double-recycled and its commands are not
// dropped. Which drain carries them is not asserted - the contract does not define it.
struct FAccumulatingPool_HandOverRacingDrain : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		CA_ASSUME(EntityManager);
		FInProgressTestScope EnsureScope;

		UE::Mass::FAccumulatingCommandBufferPool Pool;

		TArray<FMassEntityHandle> Entities;
		EntityManager->BatchCreateEntities(FloatsArchetype, 1, Entities);
		AITEST_EQUAL("The requested entity has been created", Entities.Num(), 1);

		TSharedPtr<FMassCommandBuffer> RacingBuffer = Pool.Acquire();
		RacingBuffer->AddFragment<FTestFragment_Int>(Entities[0]);

		// the command is pushed on this thread; the task only performs the hand-over
		UE::Tasks::FTask HandOverTask = UE::Tasks::Launch(TEXT("Mass Test Racing Hand-Over"),
			[&Pool, &RacingBuffer]()
			{
				Pool.AddToPendingMerge(MoveTemp(RacingBuffer));
			});

		Pool.DrainTo(EntityManager->Defer());
		HandOverTask.Wait();
		// picks the buffer up if it missed the drain above, and is a no-op otherwise
		Pool.DrainTo(EntityManager->Defer());

		// balanced whichever way the race went
#if WITH_MASSENTITY_DEBUG
		AITEST_EQUAL("The raced buffer was recycled exactly once", Pool.DebugGetPooledBufferCount(), 1);
#endif // WITH_MASSENTITY_DEBUG

		EntityManager->FlushCommands();
		AITEST_NOT_NULL("The raced hand-over's commands were not lost"
			, FMassEntityView(*EntityManager, Entities[0]).GetFragmentDataPtr<FTestFragment_Int>());

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FAccumulatingPool_HandOverRacingDrain, "System.Mass.Coverage.CommandBuffer.AccumulatingPoolHandOverRacingDrain");

// Runs many workers' acquire and hand-back calls against each other on whatever schedule ParallelFor picks
// (the drain itself runs after the workers have joined, which is what the drain contract requires - see
// AccumulatingPoolHandOverBetweenDrains); a single drain must then deliver every command. Worker count exceeds
// the default recycling cap, so the drain also exercises the cap self-tuning to the run's high-water mark.
struct FAccumulatingPool_ConcurrentAccumulate : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		CA_ASSUME(EntityManager);

		UE::Mass::FAccumulatingCommandBufferPool Pool;

		constexpr int32 NumWorkers = UE::Mass::FCommandBufferPool::DefaultMaxPooledBuffers + 8;
		TArray<FMassEntityHandle> Entities;
		EntityManager->BatchCreateEntities(FloatsArchetype, NumWorkers, Entities);
		AITEST_EQUAL("All requested entities have been created", Entities.Num(), NumWorkers);

		ParallelFor(NumWorkers, [&Pool, &Entities](const int32 Index)
			{
				TSharedPtr<FMassCommandBuffer> CommandBuffer = Pool.Acquire();
				CommandBuffer->AddFragment<FTestFragment_Int>(Entities[Index]);
				Pool.AddToPendingMerge(MoveTemp(CommandBuffer));
			});

		Pool.DrainTo(EntityManager->Defer());

#if WITH_MASSENTITY_DEBUG
		AITEST_EQUAL("The drain raises the recycling cap to the run's demand and retains every drained buffer"
			, Pool.DebugGetPooledBufferCount(), NumWorkers);
#endif // WITH_MASSENTITY_DEBUG

		EntityManager->FlushCommands();

		for (const FMassEntityHandle& Entity : Entities)
		{
			FMassEntityView View(*EntityManager, Entity);
			AITEST_NOT_NULL("Every worker's deferred fragment arrived through the drain", View.GetFragmentDataPtr<FTestFragment_Int>());
		}

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FAccumulatingPool_ConcurrentAccumulate, "System.Mass.Coverage.CommandBuffer.AccumulatingPoolConcurrentAccumulate");

// The self-tuning recycling cap must stop at MaxPooledBuffersCeiling: a drain bigger than the ceiling
// retains exactly the ceiling's worth of buffers and destroys the excess, so one pathological run cannot
// pin unbounded retention.
// Gated whole: what it verifies is only observable under WITH_MASSENTITY_DEBUG.
#if WITH_MASSENTITY_DEBUG
struct FAccumulatingPool_CapCeiling : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		CA_ASSUME(EntityManager);

		UE::Mass::FAccumulatingCommandBufferPool Pool;

		constexpr int32 NumBuffers = UE::Mass::FCommandBufferPool::MaxPooledBuffersCeiling + 8;
		for (int32 BufferIndex = 0; BufferIndex < NumBuffers; ++BufferIndex)
		{
			// no commands pushed - the ceiling concerns buffer-object retention only
			Pool.AddToPendingMerge(Pool.Acquire());
		}

		Pool.DrainTo(EntityManager->Defer());

		AITEST_EQUAL("The drain raises the cap no further than the ceiling and destroys the excess"
			, Pool.DebugGetPooledBufferCount(), UE::Mass::FCommandBufferPool::MaxPooledBuffersCeiling);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FAccumulatingPool_CapCeiling, "System.Mass.Coverage.CommandBuffer.AccumulatingPoolCapCeiling");
#endif // WITH_MASSENTITY_DEBUG

namespace Private
{
	// Counted by PushCommand without ever gaining work, and records its own destruction.
	struct FTestCommand_IdleProbe : public FMassDeferredSetCommand
	{
		static inline int32 DestroyedCount = 0;

		virtual ~FTestCommand_IdleProbe() override
		{
			++DestroyedCount;
		}

		void Add()
		{
		}
	};
} // namespace Private

// An owned instance without work stays behind in the source and dies with it, while the instance with work travels and runs.
struct FCommands_MoveAppendMovesOnlyPendingInstances : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		CA_ASSUME(EntityManager);

		bool bPendingCommandRan = false;
		FMassCommandBuffer Source;
		Source.PushCommand<Private::FTestCommand_IdleProbe>();
		Source.PushCommand<FMassDeferredSetCommand>([&bPendingCommandRan](FMassEntityManager&)
			{
				bPendingCommandRan = true;
			});

		Private::FTestCommand_IdleProbe::DestroyedCount = 0;
		EntityManager->Defer().MoveAppend(Source);
		const int32 DestroyedByMoveAppend = Private::FTestCommand_IdleProbe::DestroyedCount;

		// flushed before the first assertion, so that a failure does not leave pending commands in the manager's buffer
		EntityManager->FlushCommands();

		AITEST_EQUAL("The idle instance was not moved and died with the source's slots", DestroyedByMoveAppend, 1);
		AITEST_TRUE("The instance with work was moved and ran", bPendingCommandRan);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FCommands_MoveAppendMovesOnlyPendingInstances, "System.Mass.Coverage.CommandBuffer.MoveAppendMovesOnlyPendingInstances");

// A buffer can count pushes whose commands hold no work.
// After MoveAppend drops those, the target's flush has nothing to sort.
// With observer locking on, Flush must not inspect the first sorted entry of that empty order.
struct FCommands_FlushCountedButEmptyWithObserverLock : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		CA_ASSUME(EntityManager);

		IConsoleVariable* LockObserversCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("mass.commands.LockObserversDuringFlushing"));
		AITEST_NOT_NULL("The observer-lock CVar is registered", LockObserversCVar);
		const bool bPreviousLockObservers = LockObserversCVar->GetBool();
		LockObserversCVar->Set(true, ECVF_SetByCode);
		ON_SCOPE_EXIT
		{
			LockObserversCVar->Set(bPreviousLockObservers, ECVF_SetByCode);
		};
		AITEST_TRUE("The observer-lock CVar took the code-set value", LockObserversCVar->GetBool());

		// Defer() returns the swapped-in buffer once the flush has run, so the flushed one is bound up front
		FMassCommandBuffer& FlushedBuffer = EntityManager->Defer();
		AITEST_EQUAL("The target holds no slots, so its sort order is empty", FlushedBuffer.GetAllocatedSize(), SIZE_T(0));

		FMassCommandBuffer Source;
		Source.PushCommand<Private::FTestCommand_IdleProbe>();
		FlushedBuffer.MoveAppend(Source);
		AITEST_TRUE("The target carries the source's count", FlushedBuffer.HasPendingCommands());

		EntityManager->FlushCommands();

		AITEST_FALSE("The flush consumed the count without any instance to run", FlushedBuffer.HasPendingCommands());

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FCommands_FlushCountedButEmptyWithObserverLock, "System.Mass.Coverage.CommandBuffer.FlushCountedButEmptyWithObserverLock");

struct FCommands_GetAllocatedSizeCountsAppendedInstances : FEntityTestBase
{
	virtual bool InstantTest() override
	{
		FMassCommandBuffer Buffer;
		AITEST_EQUAL("A fresh buffer allocates nothing", Buffer.GetAllocatedSize(), SIZE_T(0));

		// an empty deferred command allocates nothing itself, so what remains is the appended-instances array
		Buffer.PushUniqueCommand(MakeUnique<FMassDeferredSetCommand>());
		const SIZE_T AllocatedSize = Buffer.GetAllocatedSize();
		Buffer.CancelCommands();

		AITEST_TRUE("The appended-instances array is accounted for", AllocatedSize >= sizeof(TUniquePtr<FMassBatchedCommand>));

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FCommands_GetAllocatedSizeCountsAppendedInstances
	, "System.Mass.Coverage.CommandBuffer.GetAllocatedSizeCountsAppendedInstances");

} // UE::Mass::Test::Coverage

UE_ENABLE_OPTIMIZATION_SHIP

#undef LOCTEXT_NAMESPACE
