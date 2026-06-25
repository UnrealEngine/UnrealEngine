// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassEntityLLTFixture.h"
#include "MassEntityLLTTypes.h"
#include "MassCommandBuffer.h"
#include "MassCommands.h"
#include "MassEntityView.h"

#include "TestHarness.h"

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

} // namespace UE::Mass::LLT

UE_ENABLE_OPTIMIZATION_SHIP
