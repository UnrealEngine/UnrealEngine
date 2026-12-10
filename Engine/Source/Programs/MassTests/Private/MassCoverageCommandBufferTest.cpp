// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Async/ParallelFor.h"
#include "HAL/Event.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "HAL/Thread.h"
#include "MassEntityLLTFixture.h"
#include "MassEntityLLTTypes.h"
#include "Mass/CommandBuffer.h"
#include "Mass/CommandBufferPool.h"
#include "Mass/Commands.h"
#include "Mass/EntityView.h"
#include "Mass/ExecutionContext.h"
#include "Mass/TestableEnsures.h"
#include "Misc/ScopeExit.h"
#include "Tasks/Task.h"

#include "TestHarness.h"
#include "TestMacros/Assertions.h"

// Out-of-line definition of the copy-probe fragment's static counters. This is the
// only translation unit that exercises FTestFragment_CopyProbe.
std::atomic<int32> FTestFragment_CopyProbe::CopyCount{0};
std::atomic<int32> FTestFragment_CopyProbe::MoveCount{0};

UE_DISABLE_OPTIMIZATION_SHIP

namespace UE::Mass::LLT
{

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Coverage::CommandBuffer::CancelCommands", "[Mass][Coverage][CommandBuffer]")
{
	REQUIRE(EntityManager);

	const FMassEntityHandle Entity = EntityManager->CreateEntity(FloatsArchetype);

	// Queue commands
	EntityManager->Defer().AddFragment<FTestFragment_Int>(Entity);
	EntityManager->Defer().AddTag<FTestTag_A>(Entity);

	// Cancel all pending commands
	EntityManager->Defer().CancelCommands();

	// Flush - should be a no-op
	EntityManager->FlushCommands();

	// Entity should still be in FloatsArchetype with no Int fragment and no tag
	INFO("Entity still in original archetype");
	CHECK(EntityManager->GetArchetypeForEntity(Entity) == FloatsArchetype);

	FMassEntityView View(*EntityManager, Entity);
	INFO("FTestFragment_Int should NOT be present");
	CHECK(View.GetFragmentDataPtr<FTestFragment_Int>() == nullptr);
	INFO("FTestTag_A should NOT be present");
	CHECK_FALSE(View.HasTag<FTestTag_A>());
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Coverage::CommandBuffer::MoveAppend", "[Mass][Coverage][CommandBuffer]")
{
	REQUIRE(EntityManager);

	const FMassEntityHandle Entity = EntityManager->CreateEntity(EmptyArchetype);

	FMassCommandBuffer SeparateBuffer;
	SeparateBuffer.AddFragment<FTestFragment_Int>(Entity);

	INFO("Separate buffer has pending commands");
	CHECK(SeparateBuffer.HasPendingCommands());

	// Add Float via the manager's deferred buffer
	EntityManager->Defer().AddFragment<FTestFragment_Float>(Entity);

	// MoveAppend the separate buffer into the manager's deferred buffer
	EntityManager->Defer().MoveAppend(SeparateBuffer);

	INFO("Separate buffer is empty after MoveAppend");
	CHECK_FALSE(SeparateBuffer.HasPendingCommands());
	INFO("Deferred buffer has pending commands after MoveAppend");
	CHECK(EntityManager->Defer().HasPendingCommands());

	// Flush via the entity manager - both commands should execute
	EntityManager->FlushCommands();

	FMassEntityView View(*EntityManager, Entity);
	INFO("Entity has FTestFragment_Float after flush");
	REQUIRE(View.GetFragmentDataPtr<FTestFragment_Float>() != nullptr);
	INFO("Entity has FTestFragment_Int after flush");
	REQUIRE(View.GetFragmentDataPtr<FTestFragment_Int>() != nullptr);
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Coverage::CommandBuffer::HasPendingCommands", "[Mass][Coverage][CommandBuffer]")
{
	REQUIRE(EntityManager);

	INFO("No pending commands initially");
	CHECK_FALSE(EntityManager->Defer().HasPendingCommands());

	const FMassEntityHandle Entity = EntityManager->CreateEntity(FloatsArchetype);
	EntityManager->Defer().AddTag<FTestTag_A>(Entity);

	INFO("Has pending commands after AddTag");
	CHECK(EntityManager->Defer().HasPendingCommands());

	EntityManager->FlushCommands();

	INFO("No pending commands after flush");
	CHECK_FALSE(EntityManager->Defer().HasPendingCommands());
}

// Regression test: PushCommand used to double-forward its pack -- once into
// UE::Mass::Debug::CallCheckBreakpoints and again into Instance.Add. For
// CheckBreakpoints templates taking args by value (e.g. FMassCommandDestroyEntities),
// the first forward moved the pack out and Instance.Add saw empty arguments,
// silently dropping the payload. Only manifests with WITH_MASSENTITY_DEBUG.
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Coverage::CommandBuffer::PushCommand_RvalueArrayNotConsumedByBreakpointCheck", "[Mass][Coverage][CommandBuffer]")
{
	REQUIRE(EntityManager);

	constexpr int32 EntityCount = 5;
	TArray<FMassEntityHandle> EntitiesToDestroy;
	EntityManager->BatchCreateEntities(FloatsArchetype, EntityCount, EntitiesToDestroy);

	// Keep a snapshot so we can verify destruction after EntitiesToDestroy is moved from.
	const TArray<FMassEntityHandle> Snapshot = EntitiesToDestroy;

	for (const FMassEntityHandle& Entity : Snapshot)
	{
		INFO("Entity should be valid after creation");
		CHECK(EntityManager->IsEntityValid(Entity));
	}

	// Routes through PushCommand<FMassCommandDestroyEntities>(TArray<FMassEntityHandle>&&)
	// whose CheckBreakpoints<T>(T Entity) accepts by value -- the regression path.
	EntityManager->Defer().DestroyEntities(MoveTemp(EntitiesToDestroy));
	EntityManager->FlushCommands();

	for (const FMassEntityHandle& Entity : Snapshot)
	{
		INFO("Entity should have been destroyed after FlushCommands");
		CHECK_FALSE(EntityManager->IsEntityValid(Entity));
	}
}

// Companion regression test for the template-template PushCommand overload:
//   PushCommand<template<typename...> typename TCommand, typename... TArgs>(const FMassEntityHandle, TArgs&&...)
// At some point, this overload forwarded InArgs into CallCheckBreakpoints and then again into Instance.Add.
// Against a command whose CheckBreakpoints takes args by value (FMassCommandAddFragmentInstances), an rvalue
// fragment with heap payload was moved out during the check and arrived empty at Instance.Add, silently dropping its data.
// Uses FTestFragment_Array (non-trivial TArray payload) to make the drop observable.
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Coverage::CommandBuffer::PushCommand_TemplateTemplate_RvalueFragmentNotConsumedByBreakpointCheck", "[Mass][Coverage][CommandBuffer]")
{
	REQUIRE(EntityManager);

	const FMassEntityHandle Entity = EntityManager->CreateEntity(EmptyArchetype);
	INFO("Entity should be valid after creation");
	CHECK(EntityManager->IsEntityValid(Entity));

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
	INFO("FTestFragment_Array should have been added");
	REQUIRE(Result != nullptr);
	INFO("Array size must survive rvalue push through breakpoint check");
	CHECK(Result->Value.Num() == ExpectedNum);
	INFO("Array first element preserved");
	CHECK(Result->Value[0] == ExpectedFirst);
	INFO("Array last element preserved");
	CHECK(Result->Value[ExpectedNum - 1] == ExpectedLast);
}

#if WITH_MASSENTITY_DEBUG
// Regression test: the full breakpoint evaluation pipeline (UE::Mass::Debug::CallCheckBreakpoints -> TCommand::CheckBreakpoints -> inner
// FBreakpoint helpers) must not copy its fragment arguments.
// Exercises every MassCommands.h command type that declares a static CheckBreakpoints method,
// parameterizing fragment-bearing ones with FTestFragment_CopyProbe so any by-value parameter
// in any layer trips the probe's copy counter. Each command's result is checked independently so a
// single regression does not mask other commands in the same run.
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Coverage::CommandBuffer::CheckBreakpoints_NoCopies", "[Mass][Coverage][CommandBuffer][Debug]")
{
	// Sanity: ensure the probe's counters actually work, so 0 results mean something.
	// `B(A)` (lvalue) and `B(MoveTemp(A))` (rvalue) are constructions the compiler may
	// not elide, so each counter should observe exactly one bump.
	{
		FTestFragment_CopyProbe::ResetCounts();
		FTestFragment_CopyProbe A;
		FTestFragment_CopyProbe B(A);
		(void)B;
		INFO("Probe sanity: copy ctor bumps CopyCount");
		CHECK(FTestFragment_CopyProbe::GetCopyCount() == 1);
		INFO("Probe sanity: copy ctor leaves MoveCount alone");
		CHECK(FTestFragment_CopyProbe::GetMoveCount() == 0);
	}
	{
		FTestFragment_CopyProbe::ResetCounts();
		FTestFragment_CopyProbe A;
		FTestFragment_CopyProbe B(MoveTemp(A));
		(void)B;
		INFO("Probe sanity: move ctor bumps MoveCount");
		CHECK(FTestFragment_CopyProbe::GetMoveCount() == 1);
		INFO("Probe sanity: move ctor leaves CopyCount alone");
		CHECK(FTestFragment_CopyProbe::GetCopyCount() == 0);
	}

	const FMassEntityHandle EntityHandle;
	const TArray<FMassEntityHandle> EntitiesArray;
	const TConstArrayView<FMassEntityHandle> EntitiesView = EntitiesArray;

	FTestFragment_CopyProbe Probe;
	FTestFragment_CopyProbe Probe1;
	FTestFragment_CopyProbe Probe2;

	auto AssertNoCopiesOrMoves = [](const TCHAR* Label)
	{
		const int32 Copies = FTestFragment_CopyProbe::GetCopyCount();
		const int32 Moves = FTestFragment_CopyProbe::GetMoveCount();
		INFO(*FString::Printf(TEXT("%s: expected 0 copies and 0 moves, saw %d copies and %d moves"), Label, Copies, Moves));
		CHECK(Copies == 0);
		CHECK(Moves == 0);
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
}
#endif // WITH_MASSENTITY_DEBUG

#if WITH_MASSENTITY_DEBUG
// Verifies buffer recycling by identity: the pooled-buffer-count assertion proves the handed-back instance is
// alive inside the pool, which is what makes the subsequent pointer comparison sound (neither dangling nor
// reusable by the allocator). That proof only exists in WITH_MASSENTITY_DEBUG builds, so - like the other
// debug-observability tests here - the whole test is gated to never report a vacuous or unsound pass elsewhere.
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Coverage::CommandBuffer::PoolRecycling", "[Mass][Coverage][CommandBuffer]")
{
	REQUIRE(EntityManager);

	UE::Mass::FCommandBufferPool& Pool = EntityManager->GetCommandBufferPool();

	// the count and identity observations below assume a pristine pool (acquiring from a populated pool pops
	// rather than allocates, shifting every expectation), so assert the baseline instead of silently relying on
	// it; REQUIRE since every subsequent expectation builds on this one
	INFO("Pool starts out empty in this fixture");
	REQUIRE(Pool.DebugGetPooledBufferCount() == 0);

	const FMassCommandBuffer* FirstBufferAddress = nullptr;
	bool bAcquiredBufferValid = false;
	bool bAcquiredBufferEmpty = false;
	{
		// no throwing assertions while the handle is alive - a REQUIRE unwinding through the handle's destructor
		// would run the pool's release checks on the very state just reported bad, hiding the test failure
		UE::Mass::FCommandBufferPool::FScopedCommandBuffer ScopedBuffer(Pool);
		bAcquiredBufferValid = ScopedBuffer.GetCommandBuffer().IsValid();
		if (bAcquiredBufferValid)
		{
			bAcquiredBufferEmpty = (ScopedBuffer.GetCommandBuffer()->HasPendingCommands() == false);
			FirstBufferAddress = ScopedBuffer.GetCommandBuffer().Get();
		}
	}
	INFO("Acquired buffer is valid");
	REQUIRE(bAcquiredBufferValid);
	INFO("Acquired buffer is empty");
	CHECK(bAcquiredBufferEmpty);
	// REQUIRE rather than CHECK: this is the liveness proof for FirstBufferAddress - continuing past a failure
	// would compare against a freed pointer
	INFO("Handed-back buffer is held by the pool");
	REQUIRE(Pool.DebugGetPooledBufferCount() == 1);
	{
		UE::Mass::FCommandBufferPool::FScopedCommandBuffer ScopedBuffer(Pool);
		INFO("Reacquired buffer is the recycled instance");
		CHECK(ScopedBuffer.GetCommandBuffer().Get() == FirstBufferAddress);
	}
}
#endif // WITH_MASSENTITY_DEBUG

// Exercises the pool the way FMassProcessorTask::DoTask uses it: acquire a buffer, push commands to it,
// move the commands over to the main command buffer, let the buffer return to the pool, flush the main buffer.
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Coverage::CommandBuffer::PoolRoundTripWithCommands", "[Mass][Coverage][CommandBuffer]")
{
	REQUIRE(EntityManager);

	const FMassEntityHandle Entity = EntityManager->CreateEntity(FloatsArchetype);

	{
		UE::Mass::FCommandBufferPool::FScopedCommandBuffer ScopedBuffer(EntityManager->GetCommandBufferPool());
		ScopedBuffer.GetCommandBuffer()->AddFragment<FTestFragment_Int>(Entity);
		INFO("Buffer has pending commands after push");
		CHECK(ScopedBuffer.GetCommandBuffer()->HasPendingCommands());

		EntityManager->Defer().MoveAppend(*ScopedBuffer.GetCommandBuffer());
		const bool bBufferEmptyAfterMoveAppend = (ScopedBuffer.GetCommandBuffer()->HasPendingCommands() == false);
		if (bBufferEmptyAfterMoveAppend == false)
		{
			// neutralize the leftovers so the scoped release stays clean and the assertion below gets to
			// report the failure, instead of the pool's empty-buffer check firing on the very same condition
			ScopedBuffer.GetCommandBuffer()->CancelCommands();
		}
		INFO("Buffer is empty after MoveAppend");
		CHECK(bBufferEmptyAfterMoveAppend);
	}

	EntityManager->FlushCommands();

	FMassEntityView View(*EntityManager, Entity);
	INFO("Entity has FTestFragment_Int after flush");
	CHECK(View.GetFragmentDataPtr<FTestFragment_Int>() != nullptr);
}

// Lets the task scheduler run many workers against the pool at once: every worker acquires a buffer, pushes a
// command from whichever thread runs it, and merges into the shared main command buffer - a cross-thread
// operation MoveAppend supports by locking the destination - before handing its buffer back. Verifies every
// command survives whatever schedule ParallelFor actually picks; the growth cap and the lock-contention fallback
// are each pinned by the WITH_MASSENTITY_DEBUG-only PoolGrowthCap assertion and PoolContentionFallback test
// respectively.
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Coverage::CommandBuffer::PoolConcurrentAcquireRelease", "[Mass][Coverage][CommandBuffer]")
{
	REQUIRE(EntityManager);

	constexpr int32 NumWorkers = 200;
	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(FloatsArchetype, NumWorkers, Entities);
	// REQUIRE rather than CHECK: the ParallelFor below indexes Entities[0..NumWorkers) unconditionally, so
	// proceeding on a failed count would turn a clean failure into out-of-bounds access on worker threads
	INFO("All requested entities have been created");
	REQUIRE(Entities.Num() == NumWorkers);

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
		INFO("Every entity got its deferred fragment");
		CHECK(View.GetFragmentDataPtr<FTestFragment_Int>() != nullptr);
	}
}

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
// and joined and the handle is gone, so a failing assertion never unwinds a release into the lock the holder
// still owns. The whole test exists only in WITH_MASSENTITY_DEBUG builds - everything it observes does too - so
// it never reports a vacuous pass elsewhere, except on single-threaded configurations, which cannot produce
// cross-thread contention and bail out early.
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Coverage::CommandBuffer::PoolContentionFallback", "[Mass][Coverage][CommandBuffer]")
{
	REQUIRE(EntityManager);

	if (FPlatformProcess::SupportsMultithreading() == false)
	{
		// without threads FThread never runs the holder lambda below and the handshake would wait forever
		return;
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

	// observed now, asserted only below - even though CHECK does not unwind, keeping the assertions past the
	// teardown means a REQUIRE (or a future edit) can never unwind a release into the still-held lock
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

	INFO("Acquiring while another thread holds the pool lock takes the contention fallback");
	CHECK(MissCountAfterAcquire == MissCountBefore + 1);
	INFO("The contention fallback still hands out a valid buffer");
	CHECK(bContendedBufferValid);
}
#endif // WITH_MASSENTITY_DEBUG

// Pins the pool's growth cap deterministically: holding more scoped buffers than the cap allows and then
// releasing them all leaves the pool holding exactly the default cap - the excess gets destroyed on release.
// Gated whole: what it verifies is only observable under WITH_MASSENTITY_DEBUG.
#if WITH_MASSENTITY_DEBUG
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Coverage::CommandBuffer::PoolGrowthCap", "[Mass][Coverage][CommandBuffer]")
{
	REQUIRE(EntityManager);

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

	INFO("Pool holds exactly the cap's worth of buffers");
	CHECK(Pool.DebugGetPooledBufferCount() == UE::Mass::FCommandBufferPool::DefaultMaxPooledBuffers);
}
#endif // WITH_MASSENTITY_DEBUG

// Exercises FAccumulatingCommandBufferPool the way FProcessingQueue uses it: workers acquire buffers, push
// commands, hand them back still-full via AddToPendingMerge, and the host drains everything into one target
// buffer at the end, which also recycles the emptied buffers.
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Coverage::CommandBuffer::AccumulatingPoolDrain", "[Mass][Coverage][CommandBuffer]")
{
	REQUIRE(EntityManager);

	UE::Mass::FAccumulatingCommandBufferPool Pool;

	constexpr int32 NumBuffers = 2;
	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(FloatsArchetype, NumBuffers, Entities);
	// REQUIRE rather than CHECK: the loop below indexes Entities[0..NumBuffers) unconditionally, so
	// proceeding on a failed count would turn a clean failure into out-of-bounds access
	INFO("All requested entities have been created");
	REQUIRE(Entities.Num() == NumBuffers);

	// every buffer overwrites OrderWitness via the same deferred-command type; FMassCommandBuffer::Flush
	// stable-sorts commands by operation type only, so same-type commands replay in append order and the
	// final value identifies which buffer's commands ran last
	// shared rather than a stack local: the drain moves this command into the entity manager's deferred buffer,
	// so the command's lifetime is the manager's rather than this scope's, and a by-reference capture would
	// dangle if it ever ran after the test returned
	const TSharedPtr<int32> OrderWitness = MakeShared<int32>(INDEX_NONE);
	for (int32 BufferIndex = 0; BufferIndex < NumBuffers; ++BufferIndex)
	{
		TSharedPtr<FMassCommandBuffer> CommandBuffer = Pool.Acquire();
		CommandBuffer->AddFragment<FTestFragment_Int>(Entities[BufferIndex]);
		CommandBuffer->PushCommand<FMassDeferredSetCommand>([OrderWitness, BufferIndex](FMassEntityManager&)
			{
				*OrderWitness = BufferIndex;
			});
		// AddToPendingMerge must tolerate a hand-over made while a second reference is still live, the way
		// FProcessorWorker's execution context holds one
		TSharedPtr<FMassCommandBuffer> TransientAlias = CommandBuffer;
		Pool.AddToPendingMerge(MoveTemp(CommandBuffer));
	}

	// observations are captured while the pool holds pending or acquired buffers and asserted only once the
	// pool is balanced again, mirroring the automation twin (where a failing assertion's early return would
	// unwind through the pool's destructor ensures; Catch2's CHECK continues, mirrored for structural parity)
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
	INFO("Pending buffers are not recycled before the drain");
	CHECK(PooledBeforeDrain == 0);
	INFO("Drained buffers get recycled");
	CHECK(PooledAfterDrain == NumBuffers);
	INFO("Acquire pops a recycled buffer rather than allocating");
	CHECK(PooledAfterReacquire == NumBuffers - 1);
#endif // WITH_MASSENTITY_DEBUG
	INFO("The recycled buffer comes back empty");
	CHECK(bRecycledBufferCameBackEmpty);

	EntityManager->FlushCommands();

	INFO("Commands were merged in hand-over order");
	CHECK(*OrderWitness == NumBuffers - 1);
	for (const FMassEntityHandle& Entity : Entities)
	{
		FMassEntityView View(*EntityManager, Entity);
		INFO("Deferred fragment arrived through the drain");
		CHECK(View.GetFragmentDataPtr<FTestFragment_Int>() != nullptr);
	}
}

// The drain contract: a hand-over lands in the drain that follows it, and one issued after a drain returned
// stays parked until the next. Both landings are pinned here, with the hand-overs strictly ordered against the
// drains - which is what the contract requires of callers, and what makes the per-drain attribution asserted
// below deterministic. AccumulatingPoolHandOverRacingDrain below covers an unordered hand-over, where DrainTo
// treats the outstanding acquisition as a host bug and does not define which drain the hand-over lands in, so
// attribution is not asserted there.
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Coverage::CommandBuffer::AccumulatingPoolHandOverBetweenDrains", "[Mass][Coverage][CommandBuffer]")
{
	REQUIRE(EntityManager);

	UE::Mass::FAccumulatingCommandBufferPool Pool;

	constexpr int32 NumBuffers = 2;
	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(FloatsArchetype, NumBuffers, Entities);
	// REQUIRE rather than CHECK: Entities[0..1] are accessed unconditionally below, so proceeding on a
	// failed count would turn a clean failure into out-of-bounds access
	INFO("All requested entities have been created");
	REQUIRE(Entities.Num() == NumBuffers);

	// a target buffer per drain, flushed before the next hand-over, so which drain carried which commands is
	// observable; draining both into Defer() and flushing once would pass even if the first carried nothing
	TSharedPtr<FMassCommandBuffer> FirstTarget = MakeShared<FMassCommandBuffer>();
	TSharedPtr<FMassCommandBuffer> SecondTarget = MakeShared<FMassCommandBuffer>();

	// neither acquisition straddles a drain - holding one across is the case DrainTo's entry check rejects
	TSharedPtr<FMassCommandBuffer> UpFrontBuffer = Pool.Acquire();
	// weak rather than a raw pointer: a weak reference does not count toward TSharedPtr::IsUnique, so it leaves
	// the drain's recycling check alone, and it establishes that the buffer object itself survived rather than
	// only that an address compares equal
	const TWeakPtr<FMassCommandBuffer> UpFrontWeak = UpFrontBuffer;
	UpFrontBuffer->AddFragment<FTestFragment_Int>(Entities[0]);
	Pool.AddToPendingMerge(MoveTemp(UpFrontBuffer));

	Pool.DrainTo(*FirstTarget);
	EntityManager->FlushCommands(FirstTarget);

	INFO("The first drain kept the up-front buffer alive rather than destroying it");
	CHECK(UpFrontWeak.IsValid());
#if WITH_MASSENTITY_DEBUG
	INFO("The first drain recycled the up-front hand-over");
	CHECK(Pool.DebugGetPooledBufferCount() == 1);
#endif // WITH_MASSENTITY_DEBUG
	INFO("The up-front hand-over was carried by the first drain");
	CHECK(FMassEntityView(*EntityManager, Entities[0]).GetFragmentDataPtr<FTestFragment_Int>() != nullptr);
	INFO("The first drain carried nothing that had not been handed over yet");
	CHECK(FMassEntityView(*EntityManager, Entities[1]).GetFragmentDataPtr<FTestFragment_Int>() == nullptr);

	TSharedPtr<FMassCommandBuffer> LateBuffer = Pool.Acquire();
	// observed while the acquisition is outstanding, asserted below once it is not, mirroring the automation
	// twin, where asserting here would unwind with the buffer still counted and the pool's destructor ensure
	// would bury the real failure (CHECK does not unwind - mirrored for structural parity, as above)
	const bool bLateAcquisitionReusedBuffer = (LateBuffer == UpFrontWeak.Pin());
	LateBuffer->AddFragment<FTestFragment_Int>(Entities[1]);
	Pool.AddToPendingMerge(MoveTemp(LateBuffer));

	Pool.DrainTo(*SecondTarget);
	EntityManager->FlushCommands(SecondTarget);

	// identity rather than a pooled count, so it cannot pass for an unrelated reason
	INFO("The late acquisition reused the recycled buffer object");
	CHECK(bLateAcquisitionReusedBuffer);
	INFO("The parked hand-over was carried by the second drain");
	CHECK(FMassEntityView(*EntityManager, Entities[1]).GetFragmentDataPtr<FTestFragment_Int>() != nullptr);
}

// Races a hand-over against a drain, which callers are required not to do (see DrainTo). The drain's
// outstanding-acquisition check may or may not fire - AddToPendingMerge decrements its counter after releasing
// PendingLock, while DrainTo reads that counter before taking it - so FInProgressTestScope lets it run either way. What
// must hold whatever the interleaving: the buffer is neither lost nor double-recycled and its commands are not
// dropped. Which drain carries them is not asserted - the contract does not define it.
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Coverage::CommandBuffer::AccumulatingPoolHandOverRacingDrain", "[Mass][Coverage][CommandBuffer]")
{
	REQUIRE(EntityManager);
	UE::Mass::Test::FInProgressTestScope EnsureScope;

	UE::Mass::FAccumulatingCommandBufferPool Pool;

	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(FloatsArchetype, 1, Entities);
	// REQUIRE rather than CHECK: Entities[0] is dereferenced below
	INFO("The requested entity has been created");
	REQUIRE(Entities.Num() == 1);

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
	INFO("The raced buffer was recycled exactly once");
	CHECK(Pool.DebugGetPooledBufferCount() == 1);
#endif // WITH_MASSENTITY_DEBUG

	EntityManager->FlushCommands();
	INFO("The raced hand-over's commands were not lost");
	CHECK(FMassEntityView(*EntityManager, Entities[0]).GetFragmentDataPtr<FTestFragment_Int>() != nullptr);
}

// Runs many workers' acquire and hand-back calls against each other on whatever schedule ParallelFor picks
// (the drain itself runs after the workers have joined, which is what the drain contract requires - see
// AccumulatingPoolHandOverBetweenDrains); a single drain must then deliver every command. Worker count exceeds
// the default recycling cap, so the drain also exercises the cap self-tuning to the run's high-water mark.
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Coverage::CommandBuffer::AccumulatingPoolConcurrentAccumulate", "[Mass][Coverage][CommandBuffer]")
{
	REQUIRE(EntityManager);

	UE::Mass::FAccumulatingCommandBufferPool Pool;

	constexpr int32 NumWorkers = UE::Mass::FCommandBufferPool::DefaultMaxPooledBuffers + 8;
	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(FloatsArchetype, NumWorkers, Entities);
	// REQUIRE rather than CHECK: the ParallelFor below indexes Entities[0..NumWorkers) unconditionally, so
	// proceeding on a failed count would turn a clean failure into out-of-bounds access on worker threads
	INFO("All requested entities have been created");
	REQUIRE(Entities.Num() == NumWorkers);

	ParallelFor(NumWorkers, [&Pool, &Entities](const int32 Index)
		{
			TSharedPtr<FMassCommandBuffer> CommandBuffer = Pool.Acquire();
			CommandBuffer->AddFragment<FTestFragment_Int>(Entities[Index]);
			Pool.AddToPendingMerge(MoveTemp(CommandBuffer));
		});

	Pool.DrainTo(EntityManager->Defer());

#if WITH_MASSENTITY_DEBUG
	INFO("The drain raises the recycling cap to the run's demand and retains every drained buffer");
	CHECK(Pool.DebugGetPooledBufferCount() == NumWorkers);
#endif // WITH_MASSENTITY_DEBUG

	EntityManager->FlushCommands();

	for (const FMassEntityHandle& Entity : Entities)
	{
		FMassEntityView View(*EntityManager, Entity);
		INFO("Every worker's deferred fragment arrived through the drain");
		CHECK(View.GetFragmentDataPtr<FTestFragment_Int>() != nullptr);
	}
}

// The self-tuning recycling cap must stop at MaxPooledBuffersCeiling: a drain bigger than the ceiling
// retains exactly the ceiling's worth of buffers and destroys the excess, so one pathological run cannot
// pin unbounded retention.
// Gated whole: what it verifies is only observable under WITH_MASSENTITY_DEBUG.
#if WITH_MASSENTITY_DEBUG
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Coverage::CommandBuffer::AccumulatingPoolCapCeiling", "[Mass][Coverage][CommandBuffer]")
{
	REQUIRE(EntityManager);

	UE::Mass::FAccumulatingCommandBufferPool Pool;

	constexpr int32 NumBuffers = UE::Mass::FCommandBufferPool::MaxPooledBuffersCeiling + 8;
	for (int32 BufferIndex = 0; BufferIndex < NumBuffers; ++BufferIndex)
	{
		// no commands pushed - the ceiling concerns buffer-object retention only
		Pool.AddToPendingMerge(Pool.Acquire());
	}

	Pool.DrainTo(EntityManager->Defer());

	INFO("The drain raises the cap no further than the ceiling and destroys the excess");
	CHECK(Pool.DebugGetPooledBufferCount() == UE::Mass::FCommandBufferPool::MaxPooledBuffersCeiling);
}
#endif // WITH_MASSENTITY_DEBUG

// FlushCommands(Buffer) refuses to flush while a processing scope is open (the guard is expected to trip), but
// it still takes ownership of the caller's commands: they are appended and carried by the next flush rather
// than dying with the caller's buffer.
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Coverage::CommandBuffer::FlushDuringProcessingAppends", "[Mass][Coverage][CommandBuffer]")
{
	REQUIRE(EntityManager);

	const FMassEntityHandle Entity = EntityManager->CreateEntity(FloatsArchetype);

	TSharedPtr<FMassCommandBuffer> Buffer = MakeShared<FMassCommandBuffer>();
	Buffer->AddFragment<FTestFragment_Int>(Entity);

	{
		FMassEntityManager::FScopedProcessing ProcessingScope = EntityManager->NewProcessingScope();
		// the refusal is a testableEnsureMsgf whose recovery rides its return value, so the hand-over below
		// happens with or without the automation suite's counter; the scope only absorbs the ensure, and its
		// count is not asserted because ensureMsgf is one-shot per callsite and Catch2 randomises test order
		FEnsureScope EnsureScope;
		EntityManager->FlushCommands(Buffer);
	}

	INFO("The refused flush hands the commands over to the manager");
	CHECK_FALSE(Buffer->HasPendingCommands());
	INFO("No command has been executed while processing was still active");
	CHECK(FMassEntityView(*EntityManager, Entity).GetFragmentDataPtr<FTestFragment_Int>() == nullptr);

	EntityManager->FlushCommands();

	INFO("The handed-over command was carried by the next flush");
	CHECK(FMassEntityView(*EntityManager, Entity).GetFragmentDataPtr<FTestFragment_Int>() != nullptr);
}

// FlushCommands(Buffer) called off the game thread refuses to flush (the guard is expected to trip) and
// declines ownership: the caller's commands are cancelled deterministically on the calling thread. A
// manager-owned buffer is exempt - its commands stay pending and are carried by the next regular flush.
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Coverage::CommandBuffer::FlushOffGameThreadCancels", "[Mass][Coverage][CommandBuffer]")
{
	REQUIRE(EntityManager);

	// UE::Tasks::Launch only promises a worker thread where workers exist; without them the task would run
	// inline and the completion spin below would never be serviced
	if (FPlatformProcess::SupportsMultithreading() == false)
	{
		SUCCEED("Skipped: no worker threads, so the flush could not be driven off the game thread.");
		return;
	}

	TArray<FMassEntityHandle> Entities;
	EntityManager->BatchCreateEntities(FloatsArchetype, 2, Entities);
	INFO("All requested entities have been created");
	REQUIRE(Entities.Num() == 2);

	TSharedPtr<FMassCommandBuffer> ExternalBuffer = MakeShared<FMassCommandBuffer>();
	ExternalBuffer->AddFragment<FTestFragment_Int>(Entities[0]);

	// execution contexts alias the manager's currently open buffer (see CreateExecutionContext), which is
	// how a manager-owned buffer legitimately ends up passed to FlushCommands
	FMassExecutionContext ExecutionContext = EntityManager->CreateExecutionContext(/*DeltaSeconds=*/0.f);
	const TSharedPtr<FMassCommandBuffer> ManagerBuffer = ExecutionContext.GetSharedDeferredCommandBuffer();
	INFO("The execution context aliases a manager-owned buffer");
	REQUIRE(ManagerBuffer.Get() != nullptr);
	ManagerBuffer->AddFragment<FTestFragment_Int>(Entities[1]);

	bool bRanOnGameThread = true;
	{
		// the cancellation logs a production Warning unconditionally, on this test's PASS path. Unlike
		// FEnsureScope's handler the verbosity override is category-global rather than thread_local, so one
		// constructed here covers the worker's log.
		FExpectMassWarnings ExpectedCancellationWarning;

		const UE::Tasks::FTask FlushTask = UE::Tasks::Launch(TEXT("Mass Test Off-Thread Flush"),
			[this, &ExternalBuffer, &ManagerBuffer, &bRanOnGameThread]()
			{
				// constructed inside the task on purpose: FEnsureScope installs a thread_local handler, so one built
				// on the game thread would not absorb the IsInGameThread ensure this task is here to trip
				FEnsureScope EnsureScope;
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
	}
	INFO("The flushing task ran off the game thread");
	CHECK_FALSE(bRanOnGameThread);

	INFO("The off-thread flush cancelled the external buffer's commands");
	CHECK_FALSE(ExternalBuffer->HasPendingCommands());
	INFO("The off-thread flush left the manager-owned buffer's commands pending");
	CHECK(ManagerBuffer->HasPendingCommands());

	EntityManager->FlushCommands();

	INFO("The cancelled command never ran");
	CHECK(FMassEntityView(*EntityManager, Entities[0]).GetFragmentDataPtr<FTestFragment_Int>() == nullptr);
	INFO("The manager-owned buffer's command was carried by the regular flush");
	CHECK(FMassEntityView(*EntityManager, Entities[1]).GetFragmentDataPtr<FTestFragment_Int>() != nullptr);
}

// The uninitialized/deinitialized failure path: a manager that cannot run commands cancels the buffer's
// commands regardless of ownership - with no flush left to carry them, the manager-owned exemption the
// other failure paths grant does not apply here.
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Coverage::CommandBuffer::FlushOnUninitializedManagerCancels", "[Mass][Coverage][CommandBuffer]")
{
	REQUIRE(EntityManager);

	// command content never executes on these managers, so an entity of the test's own manager will do
	const FMassEntityHandle Entity = EntityManager->CreateEntity(FloatsArchetype);

	{
		const TSharedRef<FMassEntityManager> UninitializedManager = MakeShareable(new FMassEntityManager());
		const TSharedPtr<FMassCommandBuffer> Buffer = MakeShared<FMassCommandBuffer>();
		Buffer->AddFragment<FTestFragment_Int>(Entity);

		{
			// the uninitialized branch logs a production Warning on this test's PASS path
			FExpectMassWarnings ExpectedUninitializedWarning;
			UninitializedManager->FlushCommands(Buffer);
		}
		INFO("The uninitialized manager cancelled the external buffer's commands");
		CHECK_FALSE(Buffer->HasPendingCommands());
		// an emptied buffer alone cannot tell cancellation from execution; the fragment's absence can
		INFO("The cancelled command never ran");
		CHECK(FMassEntityView(*EntityManager, Entity).GetFragmentDataPtr<FTestFragment_Int>() == nullptr);
	}

	{
		// a processing scope can be opened on a manager that was never initialized - NewProcessingScope only
		// touches the window state built by the constructor - and the uninitialized state has to win over the
		// during-processing hand-over, whose AppendCommands would reach into the still-unpopulated
		// DeferredCommandBuffers. No FEnsureScope: the initialization-state branch returns before the
		// processing ensure, so a regression announces itself
		const TSharedRef<FMassEntityManager> UninitializedManager = MakeShareable(new FMassEntityManager());
		const TSharedPtr<FMassCommandBuffer> Buffer = MakeShared<FMassCommandBuffer>();
		Buffer->AddFragment<FTestFragment_Int>(Entity);

		FMassEntityManager::FScopedProcessing ProcessingScope = UninitializedManager->NewProcessingScope();
		{
			FExpectMassWarnings ExpectedUninitializedWarning;
			UninitializedManager->FlushCommands(Buffer);
		}
		INFO("The uninitialized manager cancelled the commands rather than handing them over");
		CHECK_FALSE(Buffer->HasPendingCommands());
		INFO("The cancelled command never ran");
		CHECK(FMassEntityView(*EntityManager, Entity).GetFragmentDataPtr<FTestFragment_Int>() == nullptr);
	}

	{
		const TSharedRef<FMassEntityManager> LocalManager = MakeShareable(new FMassEntityManager());
		FMassEntityManagerStorageInitParams InitializationParams;
		InitializationParams.Emplace<FMassEntityManager_InitParams_Concurrent>();
		LocalManager->Initialize(InitializationParams);

		FMassExecutionContext LocalContext = LocalManager->CreateExecutionContext(/*DeltaSeconds=*/0.f);
		const TSharedPtr<FMassCommandBuffer> ManagerBuffer = LocalContext.GetSharedDeferredCommandBuffer();
		INFO("The execution context aliases a manager-owned buffer");
		REQUIRE(ManagerBuffer.Get() != nullptr);

		LocalManager->Deinitialize();
		// pushed after Deinitialize's clean-up, so the buffer holds pending commands on the deinitialized path
		ManagerBuffer->AddFragment<FTestFragment_Int>(Entity);

		LocalManager->FlushCommands(ManagerBuffer);
		INFO("The deinitialized manager cancelled its own buffer's commands");
		CHECK_FALSE(ManagerBuffer->HasPendingCommands());
		INFO("The cancelled command never ran");
		CHECK(FMassEntityView(*EntityManager, Entity).GetFragmentDataPtr<FTestFragment_Int>() == nullptr);
	}
}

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
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Coverage::CommandBuffer::MoveAppendMovesOnlyPendingInstances", "[Mass][Coverage][CommandBuffer]")
{
	REQUIRE(EntityManager);

	bool bPendingCommandRan = false;
	FMassCommandBuffer Source;
	Source.PushCommand<Private::FTestCommand_IdleProbe>();
	Source.PushCommand<FMassDeferredSetCommand>([&bPendingCommandRan](FMassEntityManager&)
		{
			bPendingCommandRan = true;
		});

	Private::FTestCommand_IdleProbe::DestroyedCount = 0;
	EntityManager->Defer().MoveAppend(Source);

	INFO("The idle instance was not moved and died with the source's slots");
	CHECK(Private::FTestCommand_IdleProbe::DestroyedCount == 1);

	EntityManager->FlushCommands();

	INFO("The instance with work was moved and ran");
	CHECK(bPendingCommandRan);
}

// A buffer can count pushes whose commands hold no work.
// After MoveAppend drops those, the target's flush has nothing to sort.
// With observer locking on, Flush must not inspect the first sorted entry of that empty order.
TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Coverage::CommandBuffer::FlushCountedButEmptyWithObserverLock", "[Mass][Coverage][CommandBuffer]")
{
	REQUIRE(EntityManager);

	IConsoleVariable* LockObserversCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("mass.commands.LockObserversDuringFlushing"));
	// REQUIRE: the lines below dereference the CVar
	REQUIRE(LockObserversCVar);
	const bool bPreviousLockObservers = LockObserversCVar->GetBool();
	LockObserversCVar->Set(true, ECVF_SetByCode);
	ON_SCOPE_EXIT
	{
		LockObserversCVar->Set(bPreviousLockObservers, ECVF_SetByCode);
	};
	CHECK(LockObserversCVar->GetBool());

	// Defer() returns the swapped-in buffer once the flush has run, so the flushed one is bound up front
	FMassCommandBuffer& FlushedBuffer = EntityManager->Defer();
	INFO("The target holds no slots, so its sort order is empty");
	CHECK(FlushedBuffer.GetAllocatedSize() == 0);

	FMassCommandBuffer Source;
	Source.PushCommand<Private::FTestCommand_IdleProbe>();
	FlushedBuffer.MoveAppend(Source);
	CHECK(FlushedBuffer.HasPendingCommands());

	EntityManager->FlushCommands();

	INFO("The flush consumed the count without any instance to run");
	CHECK_FALSE(FlushedBuffer.HasPendingCommands());
}

TEST_CASE_METHOD(FMassLLTEntityFixture, "Mass::Coverage::CommandBuffer::GetAllocatedSizeCountsAppendedInstances", "[Mass][Coverage][CommandBuffer]")
{
	FMassCommandBuffer Buffer;
	CHECK(Buffer.GetAllocatedSize() == 0);

	// an empty deferred command allocates nothing itself, so what remains is the appended-instances array
	Buffer.PushUniqueCommand(MakeUnique<FMassDeferredSetCommand>());

	INFO("The appended-instances array is accounted for");
	CHECK(Buffer.GetAllocatedSize() >= sizeof(TUniquePtr<FMassBatchedCommand>));

	Buffer.CancelCommands();
}

} // namespace UE::Mass::LLT

UE_ENABLE_OPTIMIZATION_SHIP
