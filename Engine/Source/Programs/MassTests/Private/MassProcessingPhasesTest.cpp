// Copyright Epic Games, Inc. All Rights Reserved.

#include "MassEntityLLTFixture.h"
#include "MassEntityLLTProcessors.h"
#include "MassEntityLLTTypes.h"
#include "Async/Async.h"
#include "Async/TaskGraphInterfaces.h"
#include "HAL/IConsoleManager.h"

#include "TestHarness.h"

UE_DISABLE_OPTIMIZATION_SHIP

namespace UE::Mass::LLT
{

//----------------------------------------------------------------------//
// This test verifies the basic phase-ticking setup works: the processor
// gets ticked once per tick, and the count matches the tick index.
//----------------------------------------------------------------------//
TEST_CASE_METHOD(FMassLLTProcessingPhasesFixture, "Mass::ProcessingPhases::SetupTest", "[Mass][ProcessingPhases]")
{
	UMassLLTStaticCounterProcessor::StaticCounter = -1;

	PhasesConfig[0].ProcessorCDOs.Add(GetMutableDefault<UMassLLTStaticCounterProcessor>());
	InitializePhaseManager();

	for (int32 TickIdx = 0; TickIdx < 4; ++TickIdx)
	{
		Tick();
	}

	WaitForCompletion();
	INFO("Expecting the UMassLLTStaticCounterProcessor getting ticked as many times as the test ticked");
	CHECK(UMassLLTStaticCounterProcessor::StaticCounter == TickIndex);
}

//----------------------------------------------------------------------//
// Consumers that need the game thread to themselves during processing dispatch
// their phases to the game thread's local queue and pump only that queue, which
// relies on the dispatch thread surviving the trip through TriggerPhase.
// This covers that: with phases on the local queue, a local-queue pump has to
// run them, and anything else already waiting on that queue runs too.
//----------------------------------------------------------------------//
TEST_CASE_METHOD(FMassLLTProcessingPhasesFixture, "Mass::ProcessingPhases::LocalQueueDispatch", "[Mass][ProcessingPhases]")
{
	const IConsoleVariable* UseProcessingQueueCVar = IConsoleManager::Get().FindConsoleVariable(TEXT("mass.UseProcessingQueue"));
	if (UseProcessingQueueCVar == nullptr || UseProcessingQueueCVar->GetBool() == false)
	{
		SUCCEED("Skipped: this test requires mass.UseProcessingQueue to be enabled, so the local-queue path was never exercised.");
		return;
	}

	PhasesConfig[0].ProcessorCDOs.Add(GetMutableDefault<UMassLLTStaticCounterProcessor>());
	InitializePhaseManager();

	// Local-queue dispatch needs both this and mass.UseProcessingQueue. Without blocking, the queue's
	// cleanup task goes to the main queue, which this test never pumps, so the phases never complete.
	PhaseManager->SetBlockMainThreadDuringProcessing(true);

	bool bLocalQueueTaskRan = false;

	// Queued ahead of the phase tasks, so pumping the local queue must run it.
	AsyncTask(ENamedThreads::GameThread_Local, [&bLocalQueueTaskRan]()
	{
		bLocalQueueTaskRan = true;
	});

	FGraphEventRef LocalQueueCompletionEvent;
	for (int32 PhaseIndex = 0; PhaseIndex < static_cast<int32>(EMassProcessingPhase::MAX); ++PhaseIndex)
	{
		const FGraphEventArray Prerequisites = { LocalQueueCompletionEvent };
		LocalQueueCompletionEvent = TGraphTask<FMassLLTPhaseTickTask>::CreateTask(&Prerequisites)
			.ConstructAndDispatchWhenReady(PhaseManager.ToSharedRef(), EMassProcessingPhase(PhaseIndex), DeltaTime, ENamedThreads::GameThread_Local);
	}

	if (LocalQueueCompletionEvent.IsValid())
	{
		FTaskGraphInterface::Get().ProcessUntilTasksComplete({ LocalQueueCompletionEvent }, ENamedThreads::GameThread_Local);
	}

	// The task above captures a local, so make sure it has run before returning rather than leaving it on
	// the shared queue.
	FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread_Local);

	INFO("Pumping the local queue should also run work already waiting on it");
	CHECK(bLocalQueueTaskRan);
}

} // namespace UE::Mass::LLT

UE_ENABLE_OPTIMIZATION_SHIP
