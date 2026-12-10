// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AITestsCommon.h"
#include "Algo/Heapify.h"
#include "Algo/HeapPop.h"
#include "MassActorSpawnerSubsystem.h"
#include "StructUtils/InstancedStruct.h"

UE_DISABLE_OPTIMIZATION_SHIP

namespace UE::Mass::Actors::Tests
{

using FSpawnRequestCandidate = UMassActorSpawnerSubsystem::FSpawnRequestCandidate;
using ESpawnCandidateTier = UMassActorSpawnerSubsystem::ESpawnCandidateTier;

struct FSelectionTestBase : FAITestBase
{
	TArray<FMassActorSpawnRequestHandle> Handles;
	TArray<FInstancedStruct> SpawnRequests;
	TArray<FSpawnRequestCandidate> Candidates;

	/** Appends a request with the given state to the test storage and returns its handle. */
	FMassActorSpawnRequestHandle AddRequest(const ESpawnRequestStatus Status, const float Priority, const uint32 RequestSerialNumber)
	{
		const int32 Index = SpawnRequests.Num();
		FMassActorSpawnRequest Request;
		Request.SpawnStatus = Status;
		Request.Priority = Priority;
		Request.SerialNumber = RequestSerialNumber;
		SpawnRequests.Add(FInstancedStruct::Make(Request));
		// The handle's own serial number is a separate counter from the request's serial number; using distinct
		// values keeps the two from being conflated
		return Handles.Add_GetRef(FMassActorSpawnRequestHandle(Index, /*InSerialNumber=*/1000 + Index));
	}

	/** Runs the selection, heap-orders the result the same way the production consumer does, and pops it into a fully ordered sequence. */
	TArray<FSpawnRequestCandidate> RunSelectionAndPopAll()
	{
		UMassActorSpawnerSubsystem::BuildSpawnCandidateList(Handles, SpawnRequests, Candidates);
		Algo::Heapify(Candidates);

		TArray<FSpawnRequestCandidate> PoppedInOrder;
		PoppedInOrder.Reserve(Candidates.Num());
		while (Candidates.Num() > 0)
		{
			Algo::HeapPop(Candidates);
			FSpawnRequestCandidate Candidate = Candidates.Pop(EAllowShrinking::No);
			PoppedInOrder.Add(Candidate);
		}
		return PoppedInOrder;
	}
};

struct FSelection_PendingPriorityOrder : FSelectionTestBase
{
	virtual bool InstantTest() override
	{
		AddRequest(ESpawnRequestStatus::Pending, /*Priority=*/5.f, /*RequestSerialNumber=*/1);
		AddRequest(ESpawnRequestStatus::Pending, /*Priority=*/1.f, /*RequestSerialNumber=*/2);
		AddRequest(ESpawnRequestStatus::Pending, /*Priority=*/-3.f, /*RequestSerialNumber=*/3);

		const TArray<FSpawnRequestCandidate> Popped = RunSelectionAndPopAll();

		AITEST_EQUAL("All pending requests are expected to be selected", Popped.Num(), 3);
		AITEST_EQUAL("Lowest priority value is expected first", Popped[0].Priority, -3.f);
		AITEST_EQUAL("Middle priority value is expected second", Popped[1].Priority, 1.f);
		AITEST_EQUAL("Highest priority value is expected last", Popped[2].Priority, 5.f);
		// The handle serial numbers (1000 + index) pin that each candidate's handle was sampled from the same
		// request as its ordering key
		AITEST_EQUAL("First candidate's handle is expected to match its request", Popped[0].Handle.GetSerialNumber(), 1002u);
		AITEST_EQUAL("Second candidate's handle is expected to match its request", Popped[1].Handle.GetSerialNumber(), 1001u);
		AITEST_EQUAL("Third candidate's handle is expected to match its request", Popped[2].Handle.GetSerialNumber(), 1000u);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FSelection_PendingPriorityOrder, "System.Mass.ActorSpawner.Selection.PendingPriorityOrder");

struct FSelection_PendingSerialTiebreak : FSelectionTestBase
{
	virtual bool InstantTest() override
	{
		AddRequest(ESpawnRequestStatus::Pending, /*Priority=*/1.f, /*RequestSerialNumber=*/30);
		AddRequest(ESpawnRequestStatus::Pending, /*Priority=*/1.f, /*RequestSerialNumber=*/10);
		AddRequest(ESpawnRequestStatus::Pending, /*Priority=*/1.f, /*RequestSerialNumber=*/20);

		const TArray<FSpawnRequestCandidate> Popped = RunSelectionAndPopAll();

		AITEST_EQUAL("All pending requests are expected to be selected", Popped.Num(), 3);
		AITEST_EQUAL("Equal priorities are expected to tie-break by request serial number", Popped[0].RequestSerialNumber, 10u);
		AITEST_EQUAL("Equal priorities are expected to tie-break by request serial number", Popped[1].RequestSerialNumber, 20u);
		AITEST_EQUAL("Equal priorities are expected to tie-break by request serial number", Popped[2].RequestSerialNumber, 30u);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FSelection_PendingSerialTiebreak, "System.Mass.ActorSpawner.Selection.PendingSerialTiebreak");

struct FSelection_RetryFIFOIgnoresPriority : FSelectionTestBase
{
	virtual bool InstantTest() override
	{
		// Retry requests order by request serial number alone; give them priorities that would reverse the order if considered
		AddRequest(ESpawnRequestStatus::RetryPending, /*Priority=*/0.f, /*RequestSerialNumber=*/2);
		AddRequest(ESpawnRequestStatus::RetryPending, /*Priority=*/100.f, /*RequestSerialNumber=*/1);

		const TArray<FSpawnRequestCandidate> Popped = RunSelectionAndPopAll();

		AITEST_EQUAL("All retry requests are expected to be selected", Popped.Num(), 2);
		AITEST_EQUAL("Retries are expected in FIFO serial order regardless of priority", Popped[0].RequestSerialNumber, 1u);
		AITEST_EQUAL("Retries are expected in FIFO serial order regardless of priority", Popped[1].RequestSerialNumber, 2u);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FSelection_RetryFIFOIgnoresPriority, "System.Mass.ActorSpawner.Selection.RetryFIFOIgnoresPriority");

struct FSelection_PendingBeatsRetry : FSelectionTestBase
{
	virtual bool InstantTest() override
	{
		// The retry is older (lower serial) and would win on priority too; pending is still expected first
		AddRequest(ESpawnRequestStatus::RetryPending, /*Priority=*/-100.f, /*RequestSerialNumber=*/1);
		const FMassActorSpawnRequestHandle PendingHandle = AddRequest(ESpawnRequestStatus::Pending, /*Priority=*/100.f, /*RequestSerialNumber=*/99);

		const TArray<FSpawnRequestCandidate> Popped = RunSelectionAndPopAll();

		AITEST_EQUAL("Both requests are expected to be selected", Popped.Num(), 2);
		AITEST_EQUAL("Pending requests are expected before any retry", Popped[0].Handle.GetIndex(), PendingHandle.GetIndex());
		AITEST_TRUE("The retry candidate is expected to carry the retry tier", Popped[1].Tier == ESpawnCandidateTier::RetryPending);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FSelection_PendingBeatsRetry, "System.Mass.ActorSpawner.Selection.PendingBeatsRetry");

struct FSelection_IneligibleStatusesSkipped : FSelectionTestBase
{
	virtual bool InstantTest() override
	{
		AddRequest(ESpawnRequestStatus::None, /*Priority=*/1.f, /*RequestSerialNumber=*/1);
		AddRequest(ESpawnRequestStatus::Processing, /*Priority=*/1.f, /*RequestSerialNumber=*/2);
		AddRequest(ESpawnRequestStatus::Succeeded, /*Priority=*/1.f, /*RequestSerialNumber=*/3);
		AddRequest(ESpawnRequestStatus::Failed, /*Priority=*/1.f, /*RequestSerialNumber=*/4);
		const FMassActorSpawnRequestHandle PendingHandle = AddRequest(ESpawnRequestStatus::Pending, /*Priority=*/1.f, /*RequestSerialNumber=*/5);

		const TArray<FSpawnRequestCandidate> Popped = RunSelectionAndPopAll();

		AITEST_EQUAL("Only the pending request is expected to be selected", Popped.Num(), 1);
		AITEST_EQUAL("The pending request is expected to be the one selected", Popped[0].Handle.GetIndex(), PendingHandle.GetIndex());

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FSelection_IneligibleStatusesSkipped, "System.Mass.ActorSpawner.Selection.IneligibleStatusesSkipped");

struct FSelection_InvalidHandlesSkipped : FSelectionTestBase
{
	virtual bool InstantTest() override
	{
		AddRequest(ESpawnRequestStatus::Pending, /*Priority=*/1.f, /*RequestSerialNumber=*/1);
		// Freelist slots show up as invalid handles in the manager's handle array
		Handles.Add(FMassActorSpawnRequestHandle());
		// A valid handle pointing outside the request storage is expected to be ignored rather than crash
		Handles.Add(FMassActorSpawnRequestHandle(SpawnRequests.Num() + 7, /*InSerialNumber=*/42));

		const TArray<FSpawnRequestCandidate> Popped = RunSelectionAndPopAll();

		AITEST_EQUAL("Only the valid pending request is expected to be selected", Popped.Num(), 1);
		AITEST_EQUAL("The valid pending request is expected to be the one selected", Popped[0].RequestSerialNumber, 1u);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FSelection_InvalidHandlesSkipped, "System.Mass.ActorSpawner.Selection.InvalidHandlesSkipped");

struct FSelection_NaNPriorityDemoted : FSelectionTestBase
{
	virtual bool InstantTest() override
	{
		AddRequest(ESpawnRequestStatus::Pending, /*Priority=*/1.f, /*RequestSerialNumber=*/2);
		AddRequest(ESpawnRequestStatus::Pending, /*Priority=*/FMath::Sqrt(-1.f), /*RequestSerialNumber=*/1);

		const TArray<FSpawnRequestCandidate> Popped = RunSelectionAndPopAll();

		AITEST_EQUAL("Both pending requests are expected to be selected", Popped.Num(), 2);
		AITEST_EQUAL("The finite-priority request is expected first", Popped[0].RequestSerialNumber, 2u);
		AITEST_EQUAL("A NaN priority is expected to be demoted to MAX_FLT at sampling", Popped[1].Priority, MAX_FLT);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FSelection_NaNPriorityDemoted, "System.Mass.ActorSpawner.Selection.NaNPriorityDemoted");

struct FSelection_AppendsWithoutClearing : FSelectionTestBase
{
	virtual bool InstantTest() override
	{
		// The collector appends - entries already present in the output array survive and order with the collected ones
		Candidates.Add({.Handle = FMassActorSpawnRequestHandle(7, /*InSerialNumber=*/1007), .Priority = 5.f, .RequestSerialNumber = 50});
		AddRequest(ESpawnRequestStatus::Pending, /*Priority=*/1.f, /*RequestSerialNumber=*/1);

		const TArray<FSpawnRequestCandidate> Popped = RunSelectionAndPopAll();

		AITEST_EQUAL("Selection is expected to append to the output array without clearing it", Popped.Num(), 2);
		AITEST_EQUAL("Pre-existing entries are expected to order together with collected ones", Popped[0].RequestSerialNumber, 1u);
		AITEST_EQUAL("Pre-existing entries are expected to order together with collected ones", Popped[1].RequestSerialNumber, 50u);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FSelection_AppendsWithoutClearing, "System.Mass.ActorSpawner.Selection.AppendsWithoutClearing");

} // UE::Mass::Actors::Tests

UE_ENABLE_OPTIMIZATION_SHIP
