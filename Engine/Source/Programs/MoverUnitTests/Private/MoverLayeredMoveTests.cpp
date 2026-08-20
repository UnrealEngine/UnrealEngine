// Copyright Epic Games, Inc. All Rights Reserved.

#include "MoverTestBackendLiaison.h"
#include "MoverTestLayeredMoves.h"
#include "MoverTestObject.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

TEST_CASE("Mover::Workflow::LayeredMoveParamsAndLegacyForwarding", "[Mover][Workflow][LayeredMove]")
{
	UMoverTestObject* TestObj = NewObject<UMoverTestObject>();
	REQUIRE(TestObj != nullptr);

	UMoverTestBackendLiaison* Liaison = NewObject<UMoverTestBackendLiaison>();
	REQUIRE(Liaison != nullptr);
	Liaison->Initialize(TestObj);

	TSharedPtr<FTestContextAwareLayeredMove> ContextMove = MakeShared<FTestContextAwareLayeredMove>();
	TSharedPtr<FTestLegacyLayeredMove> LegacyMove = MakeShared<FTestLegacyLayeredMove>();
	TSharedPtr<FTestLayeredMoveCallLog> ContextLog = ContextMove->CallLog;
	TSharedPtr<FTestLayeredMoveCallLog> LegacyLog = LegacyMove->CallLog;

	TestObj->QueueLayeredMove(FQueueLayeredMoveParams(ContextMove));
	TestObj->QueueLayeredMove(FQueueLayeredMoveParams(LegacyMove));
	Liaison->Tick(0.1f);

	CHECK(ContextLog->ActivationCallCount == 1);
	CHECK(ContextLog->LastActivationTimeMs == 0);
	CHECK(ContextLog->GenerateMoveCallCount == 1);
	CHECK(ContextLog->GenerateServerFrames == TArray<int32>({ 0 }));
	CHECK(LegacyLog->ActivationCallCount == 1);
	CHECK(LegacyLog->GenerateMoveCallCount == 1);

	// Deliberately CHECK-and-guard rather than REQUIRE: a REQUIRE here would abort the test case before
	// the teardown below, leaving the liaison initialized and bound for the rest of the test binary run.
	const FMoverDefaultSyncState* OutputSync = TestObj->LastSyncState.SyncStateCollection.FindDataByType<FMoverDefaultSyncState>();
	CHECK(OutputSync != nullptr);
	if (OutputSync)
	{
		CHECK(OutputSync->GetVelocity_WorldSpace().Equals(FVector(15.0f, 0.0f, 0.0f), KINDA_SMALL_NUMBER));
	}

	Liaison->Uninitialize();
	Liaison->MarkAsGarbage();
	TestObj->MarkAsGarbage();
}

TEST_CASE("Mover::Workflow::LayeredMoveDurationAndDeactivation", "[Mover][Workflow][LayeredMove]")
{
	UMoverTestObject* TestObj = NewObject<UMoverTestObject>();
	REQUIRE(TestObj != nullptr);

	UMoverTestBackendLiaison* Liaison = NewObject<UMoverTestBackendLiaison>();
	REQUIRE(Liaison != nullptr);
	Liaison->Initialize(TestObj);

	TSharedPtr<FTestContextAwareLayeredMove> Move = MakeShared<FTestContextAwareLayeredMove>();
	Move->DurationMs = 100.0f;
	TSharedPtr<FTestLayeredMoveCallLog> CallLog = Move->CallLog;
	TestObj->QueueLayeredMove(FQueueLayeredMoveParams(Move));

	Liaison->Tick(0.1f);
	CHECK(CallLog->ActivationCallCount == 1);
	CHECK(CallLog->DeactivationCallCount == 0);

	Liaison->Tick(0.1f);
	CHECK(CallLog->GenerateMoveCallCount == 1);
	CHECK(CallLog->DeactivationCallCount == 1);
	CHECK(CallLog->LastDeactivationTimeMs == Catch::Approx(100.0).margin(KINDA_SMALL_NUMBER));

	Liaison->Uninitialize();
	Liaison->MarkAsGarbage();
	TestObj->MarkAsGarbage();
}
