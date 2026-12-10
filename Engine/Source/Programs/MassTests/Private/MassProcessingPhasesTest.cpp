// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MassEntityLLTFixture.h"
#include "MassEntityLLTProcessors.h"
#include "MassEntityLLTTypes.h"
#include "Async/Async.h"
#include "Async/TaskGraphInterfaces.h"
#include "HAL/Event.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "Mass/PhaseCoordinator.h"
#include "MassEntitySettings.h"
#include "Misc/ScopeExit.h"
#include "Tests/EnsureScope.h"
#include "UObject/StrongObjectPtr.h"

#include "TestHarness.h"
#include "TestMacros/Assertions.h"

UE_DISABLE_OPTIMIZATION_SHIP

namespace UE::Mass::LLT
{

//-----------------------------------------------------------------------------
// Helpers
//-----------------------------------------------------------------------------
/**
 * RAII console-variable override, standing in for the automation suite's TGuardConsoleVariable. Tests that need
 * a code path the CVar gates force it on rather than skipping when it is off, so the coverage does not depend on
 * the environment's CVar state.
 */
struct FScopedBoolCVar
{
	explicit FScopedBoolCVar(const TCHAR* Name, const bool bValue)
		: Variable(IConsoleManager::Get().FindConsoleVariable(Name))
	{
		// a renamed CVar would otherwise leave the test running against the ambient value, passing or failing for the wrong reason
		INFO("The guarded console variable is expected to exist");
		CHECK(Variable != nullptr);
		if (Variable)
		{
			bPreviousValue = Variable->GetBool();
			Variable->Set(bValue);
			// a higher-priority setter (e.g. the command line) silently wins over SetByCode
			INFO("The guarded console variable is expected to take the forced value");
			CHECK(Variable->GetBool() == bValue);
		}
	}
	~FScopedBoolCVar()
	{
		if (Variable)
		{
			Variable->Set(bPreviousValue);
		}
	}

private:
	IConsoleVariable* Variable = nullptr;
	bool bPreviousValue = false;
};

/** Joins recorded phase names, so a failed sequence assertion logs the actual and expected orders. */
FString JoinNames(TConstArrayView<FName> Names)
{
	FString Result;
	for (const FName& Name : Names)
	{
		if (Result.Len() > 0)
		{
			Result += TEXT(", ");
		}
		Result += Name.ToString();
	}
	return Result;
}

/** Game-thread task driving a coordinator-registered phase by handle - the handle-keyed sibling of FMassLLTPhaseTickTask. */
struct FCustomPhaseTickTask
{
	FCustomPhaseTickTask(const TSharedRef<FMassProcessingPhaseManager>& InPhaseManager, const UE::Mass::FPhaseHandle InPhase, const float InDeltaTime)
		: PhaseManager(InPhaseManager), Phase(InPhase), DeltaTime(InDeltaTime)
	{
	}

	static TStatId GetStatId()
	{
		RETURN_QUICK_DECLARE_CYCLE_STAT(FCustomPhaseTickTask, STATGROUP_TaskGraphTasks);
	}
	static ENamedThreads::Type GetDesiredThread()
	{
		return ENamedThreads::GameThread;
	}
	static ESubsequentsMode::Type GetSubsequentsMode()
	{
		return ESubsequentsMode::TrackSubsequents;
	}
	void DoTask(ENamedThreads::Type CurrentThread, const FGraphEventRef& MyCompletionGraphEvent)
	{
		PhaseManager->GetPhaseCoordinator().ExecutePhase(Phase, DeltaTime, MyCompletionGraphEvent, CurrentThread);
	}

private:
	const TSharedRef<FMassProcessingPhaseManager> PhaseManager;
	const UE::Mass::FPhaseHandle Phase;
	const float DeltaTime = 0.f;
};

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
	// Forced on rather than skipped-when-off, so the coverage does not depend on the environment's CVar state.
	FScopedBoolCVar ForcedProcessingQueue(TEXT("mass.UseProcessingQueue"), true);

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

/**
 * Appends a custom phase to a live, initialized phase manager and drives it by handle: the append has to succeed,
 * leave the canonical phases' handles intact, and execute the custom phase's processors; malformed descriptors
 * (duplicate name, no name, cycle markers) have to get rejected with an invalid handle.
 */
TEST_CASE_METHOD(FMassLLTProcessingPhasesFixture, "Mass::ProcessingPhases::CustomPhaseRegistration", "[Mass][ProcessingPhases]")
{
	// canonical phases run empty - only the appended custom phase hosts a processor
	InitializePhaseManager();
	UMassLLTStaticCounterProcessor::StaticCounter = 0;

	UE::Mass::FPhaseCoordinator& Coordinator = PhaseManager->GetPhaseCoordinator();
	const UE::Mass::FPhaseHandle PrePhysicsHandleBefore = Coordinator.GetPhaseHandle(EMassProcessingPhase::PrePhysics);

	UE::Mass::FPhaseDescriptor CustomPhase;
	CustomPhase.Name = TEXT("LLTCustomPhase");
	CustomPhase.SeedProcessors.Add(GetMutableDefault<UMassLLTStaticCounterProcessor>());
	const UE::Mass::FPhaseHandle CustomPhaseHandle = Coordinator.RegisterPhase(CustomPhase);

	INFO("Appending a custom phase to an initialized coordinator is expected to succeed");
	REQUIRE(CustomPhaseHandle.IsValid());
	INFO("Appending is expected to grow the phase set by one");
	CHECK(Coordinator.GetNumPhases() == int32(EMassProcessingPhase::MAX) + 1);
	INFO("Canonical phase handles are expected to survive the append");
	CHECK(PrePhysicsHandleBefore == Coordinator.GetPhaseHandle(EMassProcessingPhase::PrePhysics));
	INFO("The appended phase is expected to be findable by name");
	CHECK(Coordinator.FindPhaseByName(CustomPhase.Name) == CustomPhaseHandle);

	{
		// every rejection below reports through a plain ensureMsgf that recovers on its return value, so the
		// refusal happens with or without the automation suite's expected-error registrations. The scope only
		// absorbs the ensures; counts are not asserted, since ensureMsgf is one-shot per callsite per process
		// and Catch2 randomises test order.
		FEnsureScope EnsureScope;

		UE::Mass::FPhaseDescriptor DuplicateNamePhase;
		DuplicateNamePhase.Name = CustomPhase.Name;
		INFO("Registering a phase under an already-taken name is expected to get rejected");
		CHECK_FALSE(Coordinator.RegisterPhase(DuplicateNamePhase).IsValid());

		UE::Mass::FPhaseDescriptor NoneNamePhase;
		INFO("Registering a phase without a name is expected to get rejected");
		CHECK_FALSE(Coordinator.RegisterPhase(NoneNamePhase).IsValid());

		UE::Mass::FPhaseDescriptor CycleMarkerPhase;
		CycleMarkerPhase.Name = TEXT("LLTCycleMarkerPhase");
		CycleMarkerPhase.bIsCycleStart = true;
		INFO("Registering an appended phase with cycle markers is expected to get rejected");
		CHECK_FALSE(Coordinator.RegisterPhase(CycleMarkerPhase).IsValid());

		UE::Mass::FPhaseDescriptor WellKnownIdentityPhase;
		WellKnownIdentityPhase.Name = TEXT("LLTWellKnownIdentityPhase");
		WellKnownIdentityPhase.WellKnownPhase = EMassProcessingPhase::PrePhysics;
		INFO("Registering an appended phase claiming a well-known phase identity is expected to get rejected");
		CHECK_FALSE(Coordinator.RegisterPhase(WellKnownIdentityPhase).IsValid());
	}

	for (int32 Index = 0; Index <= 2; ++Index)
	{
		Tick();
		const FGraphEventArray Prerequisites = { CompletionEvent };
		CompletionEvent = TGraphTask<FCustomPhaseTickTask>::CreateTask(&Prerequisites)
			.ConstructAndDispatchWhenReady(PhaseManager.ToSharedRef(), CustomPhaseHandle, DeltaTime);
	}

	WaitForCompletion();
	INFO("The custom phase's processor is expected to have run once per custom-phase execution");
	CHECK(UMassLLTStaticCounterProcessor::StaticCounter == TickIndex + 1);
}

/**
 * Chains a custom phase off a canonical one with ExecutePhaseDeferred: the request made at PrePhysics' end has to
 * execute at that same boundary - after PrePhysics' command flush (deferred commands visible, none pending) and
 * before the next canonical phase starts.
 */
TEST_CASE_METHOD(FMassLLTProcessingPhasesFixture, "Mass::ProcessingPhases::CustomPhaseDeferredExecution", "[Mass][ProcessingPhases]")
{
	InitializePhaseManager();
	UMassLLTStaticCounterProcessor::StaticCounter = 0;

	const FMassEntityHandle TestEntity = EntityManager->CreateEntity(FloatsArchetype);
	TArray<FName> FirstTickSequence;
	bool bSequenceRecorded = false;
	bool bCommandsPendingAtCustomStart = false;
	bool bFragmentVisibleAtCustomStart = false;
	bool bFragmentCommandPushed = false;

	UE::Mass::FPhaseCoordinator& Coordinator = PhaseManager->GetPhaseCoordinator();

	UE::Mass::FPhaseDescriptor CustomPhase;
	CustomPhase.Name = TEXT("LLTDeferredPhase");
	CustomPhase.SeedProcessors.Add(GetMutableDefault<UMassLLTStaticCounterProcessor>());
	const UE::Mass::FPhaseHandle CustomPhaseHandle = Coordinator.RegisterPhase(CustomPhase);
	REQUIRE(CustomPhaseHandle.IsValid());

	const UE::Mass::FPhaseHandle PrePhysicsHandle = Coordinator.GetPhaseHandle(EMassProcessingPhase::PrePhysics);
	const UE::Mass::FPhaseHandle StartPhysicsHandle = Coordinator.GetPhaseHandle(EMassProcessingPhase::StartPhysics);

	Coordinator.GetOnPhaseEnd(PrePhysicsHandle).AddLambda([&, CustomPhaseHandle](const float)
		{
			if (bSequenceRecorded == false)
			{
				FirstTickSequence.Add(TEXT("PrePhysicsEnd"));
			}
			if (bFragmentCommandPushed == false)
			{
				bFragmentCommandPushed = true;
				EntityManager->Defer().AddFragment<FTestFragment_Int>(TestEntity);
			}
			PhaseManager->GetPhaseCoordinator().ExecutePhaseDeferred(CustomPhaseHandle);
		});
	Coordinator.GetOnPhaseStart(CustomPhaseHandle).AddLambda([&](const float)
		{
			if (bSequenceRecorded == false)
			{
				FirstTickSequence.Add(TEXT("CustomStart"));
			}
			bCommandsPendingAtCustomStart |= EntityManager->Defer().HasPendingCommands();
			// sampled on the first tick only - the fragment persists, so later ticks would mask a first-tick miss
			if (bSequenceRecorded == false)
			{
				bFragmentVisibleAtCustomStart = (EntityManager->GetFragmentDataPtr<FTestFragment_Int>(TestEntity) != nullptr);
			}
		});
	Coordinator.GetOnPhaseStart(StartPhysicsHandle).AddLambda([&](const float)
		{
			if (bSequenceRecorded == false)
			{
				FirstTickSequence.Add(TEXT("StartPhysicsStart"));
				bSequenceRecorded = true;
			}
		});

	for (int32 Index = 0; Index <= 2; ++Index)
	{
		Tick();
	}
	WaitForCompletion();

	INFO("The deferred phase is expected to have executed once per tick");
	CHECK(UMassLLTStaticCounterProcessor::StaticCounter == TickIndex + 1);
	INFO("Expecting three recorded phase-boundary events on the first tick");
	REQUIRE(FirstTickSequence.Num() == 3);
	INFO("The deferred phase is expected to start after the requesting phase's end");
	CHECK(FirstTickSequence[0] == FName(TEXT("PrePhysicsEnd")));
	INFO("The deferred phase is expected to run at the requesting boundary");
	CHECK(FirstTickSequence[1] == FName(TEXT("CustomStart")));
	INFO("The next canonical phase is expected to start after the deferred phase");
	CHECK(FirstTickSequence[2] == FName(TEXT("StartPhysicsStart")));
	INFO("No commands are expected to be pending when the deferred phase starts");
	CHECK_FALSE(bCommandsPendingAtCustomStart);
	INFO("Commands deferred by the requesting phase are expected to be visible to the deferred phase");
	CHECK(bFragmentVisibleAtCustomStart);
}

/**
 * RegisterPhase called mid-phase (here from a phase-start delegate, with the appending phase still executing) must
 * issue a working phase, the appended phase must be requestable from the very callback that appended it (the
 * request executes at the appending phase's own boundary, running a real first graph build there), and the
 * appending phase's own graph must keep executing across the append.
 */
TEST_CASE_METHOD(FMassLLTProcessingPhasesFixture, "Mass::ProcessingPhases::MidPhaseAppend", "[Mass][ProcessingPhases]")
{
	PhasesConfig[0].ProcessorCDOs.Add(GetMutableDefault<UMassLLTStaticCounterProcessor>());
	InitializePhaseManager();
	UMassLLTStaticCounterProcessor::StaticCounter = 0;

	UE::Mass::FPhaseHandle AppendedHandle;
	int32 AppendedPhaseStartCount = 0;
	bool bAppended = false;
	bool bHandleValidAtAppendSite = false;

	UE::Mass::FPhaseCoordinator& Coordinator = PhaseManager->GetPhaseCoordinator();
	const UE::Mass::FPhaseHandle PrePhysicsHandle = Coordinator.GetPhaseHandle(EMassProcessingPhase::PrePhysics);
	Coordinator.GetOnPhaseStart(PrePhysicsHandle).AddLambda([&](const float)
		{
			UE::Mass::FPhaseCoordinator& LocalCoordinator = PhaseManager->GetPhaseCoordinator();
			if (bAppended == false)
			{
				bAppended = true;
				UE::Mass::FPhaseDescriptor AppendedPhase;
				AppendedPhase.Name = TEXT("LLTMidPhaseAppendedPhase");
				// a seed processor so the appended phase's first execution runs a real graph build inside the boundary drain
				AppendedPhase.SeedProcessors.Add(GetMutableDefault<UMassLLTInitializeHookProcessor>());
				AppendedHandle = LocalCoordinator.RegisterPhase(AppendedPhase);
				bHandleValidAtAppendSite = AppendedHandle.IsValid();
				if (bHandleValidAtAppendSite)
				{
					LocalCoordinator.GetOnPhaseStart(AppendedHandle).AddLambda([&AppendedPhaseStartCount](const float)
						{
							++AppendedPhaseStartCount;
						});
				}
			}
			if (AppendedHandle.IsValid())
			{
				LocalCoordinator.ExecutePhaseDeferred(AppendedHandle);
			}
		});

	for (int32 Index = 0; Index <= 2; ++Index)
	{
		Tick();
	}
	WaitForCompletion();

	INFO("RegisterPhase is expected to succeed from inside an executing phase");
	CHECK(bHandleValidAtAppendSite);
	INFO("The appended phase is expected to have executed once per tick, the appending tick included");
	CHECK(AppendedPhaseStartCount == TickIndex + 1);
	INFO("The appending phase's own graph is expected to have kept executing across the append");
	CHECK(UMassLLTStaticCounterProcessor::StaticCounter == TickIndex + 1);
}

/**
 * RegisterPhase called from inside a phase graph build - a seeded processor's InitializeInternal, running under
 * FPhaseProcessorConfigurationHelper::Configure - is the harshest append site: the rebuild holds a reference to
 * the appending phase's own build state across the call, and the first append always grows the build-state array.
 * The append must succeed and leave that build intact.
 */
TEST_CASE_METHOD(FMassLLTProcessingPhasesFixture, "Mass::ProcessingPhases::ConfigureWindowAppend", "[Mass][ProcessingPhases]")
{
	PhasesConfig[0].ProcessorCDOs.Add(GetMutableDefault<UMassLLTInitializeHookProcessor>());
	PhasesConfig[0].ProcessorCDOs.Add(GetMutableDefault<UMassLLTStaticCounterProcessor>());
	InitializePhaseManager();
	UMassLLTStaticCounterProcessor::StaticCounter = 0;

	UE::Mass::FPhaseHandle AppendedHandle;
	int32 AppendedPhaseStartCount = 0;
	int32 HookFireCount = 0;

	// OnInitializeHook is a process-wide static capturing this test's locals, so it has to be cleared before they
	// die - including on an assertion-triggered early exit, hence the scope exit rather than a trailing statement.
	// Graphs build at first execution, so installing it here is well ahead of the window it instruments.
	UMassLLTInitializeHookProcessor::OnInitializeHook = [&]()
		{
			++HookFireCount;
			if (AppendedHandle.IsValid())
			{
				return;
			}
			UE::Mass::FPhaseCoordinator& Coordinator = PhaseManager->GetPhaseCoordinator();
			UE::Mass::FPhaseDescriptor AppendedPhase;
			AppendedPhase.Name = TEXT("LLTConfigureWindowAppendedPhase");
			AppendedHandle = Coordinator.RegisterPhase(AppendedPhase);
			if (AppendedHandle.IsValid())
			{
				Coordinator.GetOnPhaseStart(AppendedHandle).AddLambda([&AppendedPhaseStartCount](const float)
					{
						++AppendedPhaseStartCount;
					});
				Coordinator.ExecutePhaseDeferred(AppendedHandle);
			}
		};
	ON_SCOPE_EXIT
	{
		UMassLLTInitializeHookProcessor::OnInitializeHook = nullptr;
	};

	for (int32 Index = 0; Index <= 2; ++Index)
	{
		Tick();
	}
	WaitForCompletion();

	INFO("The seeded processor's InitializeInternal is expected to have run");
	CHECK(HookFireCount > 0);
	INFO("RegisterPhase is expected to succeed from inside the appending phase's graph build");
	CHECK(AppendedHandle.IsValid());
	INFO("The appended phase is expected to have executed exactly once (requested from the build-time append site only)");
	CHECK(AppendedPhaseStartCount == 1);
	INFO("The appending phase's graph, built around the append, is expected to have executed every tick");
	CHECK(UMassLLTStaticCounterProcessor::StaticCounter == TickIndex + 1);
}

/**
 * RemovePhase tombstones an appended phase: its handles fail validation, its name frees for re-registration
 * (the replacement takes a fresh slot), its graph stops executing (the seeded processor's counter freezes)
 * and stays dead across a mid-run same-shape Initialize, its dynamic processors are dropped (a queued
 * unregister op carrying a divergent phase index included), base phases and mid-phase calls reject removal,
 * and a second removal of the same handle rejects.
 */
TEST_CASE_METHOD(FMassLLTProcessingPhasesFixture, "Mass::ProcessingPhases::PhaseRemoval", "[Mass][ProcessingPhases]")
{
	InitializePhaseManager();
	UMassLLTStaticCounterProcessor::StaticCounter = 0;

	UE::Mass::FPhaseHandle ReplacementHandle;
	int32 OldPhaseStartCount = 0;
	int32 NewPhaseStartCount = 0;
	int32 NumPhasesBeforeRemoval = 0;
	int32 NumPhasesAfterRemoval = 0;
	int32 NumPhasesAfterReplacement = 0;
	bool bRemovalSucceeded = false;
	bool bBaseRemovalRejected = false;
	bool bMidPhaseRemovalRejected = false;
	bool bMidPhaseRemovalAttempted = false;
	bool bDoubleRemovalRejected = false;
	bool bNameGoneAfterRemoval = false;

	UE::Mass::FPhaseCoordinator& Coordinator = PhaseManager->GetPhaseCoordinator();

	UE::Mass::FPhaseDescriptor RemovablePhase;
	RemovablePhase.Name = TEXT("LLTRemovablePhase");
	// a seeded processor gives the phase a real graph, so removal has a populated host and queue to drop
	RemovablePhase.SeedProcessors.Add(GetMutableDefault<UMassLLTStaticCounterProcessor>());
	const UE::Mass::FPhaseHandle RemovedHandle = Coordinator.RegisterPhase(RemovablePhase);
	REQUIRE(RemovedHandle.IsValid());

	// the three rejection paths under test report through ensureMsgf, which recovers on its return value. The
	// scope spans the whole test because one of them fires from inside a phase delegate rather than from the
	// drive loop; it only absorbs the ensures, and the booleans below are what the test asserts.
	FEnsureScope EnsureScope;

	Coordinator.GetOnPhaseStart(RemovedHandle).AddLambda([&, RemovedHandle](const float)
		{
			++OldPhaseStartCount;
			if (bMidPhaseRemovalAttempted == false)
			{
				bMidPhaseRemovalAttempted = true;
				// mid-phase removal (the removable phase is executing right now) must reject and change nothing
				bMidPhaseRemovalRejected = (PhaseManager->GetPhaseCoordinator().RemovePhase(RemovedHandle) == false);
			}
		});

	// a dynamic processor registered with the removable phase - removal must drop it and the divergent-index
	// unregister op queued for it below
	UMassLLTProcessor_A* DynamicProcessor = NewTestProcessor<UMassLLTProcessor_A>(EntityManager);
	DynamicProcessor->ExecutionFunction = [](FMassEntityManager&, FMassExecutionContext&) {};
	Coordinator.RegisterDynamicProcessor(*DynamicProcessor, RemovedHandle);

	// requested every tick, before and after removal - post-removal requests must discard quietly
	Coordinator.GetOnPhaseEnd(Coordinator.GetPhaseHandle(EMassProcessingPhase::PrePhysics)).AddLambda([&, RemovedHandle](const float)
		{
			UE::Mass::FPhaseCoordinator& LocalCoordinator = PhaseManager->GetPhaseCoordinator();
			LocalCoordinator.ExecutePhaseDeferred(RemovedHandle);
			if (ReplacementHandle.IsValid())
			{
				LocalCoordinator.ExecutePhaseDeferred(ReplacementHandle);
			}
		});

	for (int32 Index = 0; Index <= 3; ++Index)
	{
		WaitForCompletion();

		if (TickIndex == 0)
		{
			NumPhasesBeforeRemoval = Coordinator.GetNumPhases();

			// enqueued right before removal - it must discard quietly at the next boundary instead of executing
			Coordinator.ExecutePhaseDeferred(RemovedHandle);
			// a queued unregister carrying a divergent phase index - removal's pending-op filter must drop it
			// by processor identity, or its apply would checkf on the already-stripped processor
			Coordinator.UnregisterDynamicProcessor(*DynamicProcessor, Coordinator.GetPhaseHandle(EMassProcessingPhase::PrePhysics));

			bBaseRemovalRejected = (Coordinator.RemovePhase(Coordinator.GetPhaseHandle(EMassProcessingPhase::PrePhysics)) == false);
			bRemovalSucceeded = Coordinator.RemovePhase(RemovedHandle);
			bDoubleRemovalRejected = (Coordinator.RemovePhase(RemovedHandle) == false);
			NumPhasesAfterRemoval = Coordinator.GetNumPhases();
			bNameGoneAfterRemoval = (Coordinator.FindPhaseByName(TEXT("LLTRemovablePhase")).IsValid() == false);

			UE::Mass::FPhaseDescriptor ReplacementPhase;
			ReplacementPhase.Name = TEXT("LLTRemovablePhase");
			ReplacementHandle = Coordinator.RegisterPhase(ReplacementPhase);
			NumPhasesAfterReplacement = Coordinator.GetNumPhases();
			if (ReplacementHandle.IsValid())
			{
				Coordinator.GetOnPhaseStart(ReplacementHandle).AddLambda([&NewPhaseStartCount](const float)
					{
						++NewPhaseStartCount;
					});
			}
		}
		else if (TickIndex == 1)
		{
			// same-shape reconfigure while running; the tombstone must stay dead through it
			PhaseManager->Initialize(*GetTransientPackageAsObject(), PhasesConfig);
		}

		Tick();
	}
	WaitForCompletion();

	INFO("RemovePhase is expected to succeed for an appended phase");
	CHECK(bRemovalSucceeded);
	INFO("RemovePhase is expected to reject a base phase");
	CHECK(bBaseRemovalRejected);
	INFO("RemovePhase is expected to reject a call made while the phase executes");
	CHECK(bMidPhaseRemovalRejected);
	INFO("RemovePhase is expected to reject a second removal of the same handle");
	CHECK(bDoubleRemovalRejected);
	INFO("The removed phase's name is expected to stop resolving");
	CHECK(bNameGoneAfterRemoval);
	INFO("The removed phase's seeded processor is expected to have executed only before removal");
	CHECK(UMassLLTStaticCounterProcessor::StaticCounter == 1);
	INFO("Re-registering the freed name is expected to succeed");
	CHECK(ReplacementHandle.IsValid());
	INFO("The replacement is expected to take a fresh slot, not the tombstoned one");
	CHECK(ReplacementHandle != RemovedHandle);
	INFO("Removal is expected to keep the slot (index space unchanged)");
	CHECK(NumPhasesAfterRemoval == NumPhasesBeforeRemoval);
	INFO("The replacement is expected to append a new slot");
	CHECK(NumPhasesAfterReplacement == NumPhasesBeforeRemoval + 1);
	INFO("The removed phase is expected to have executed only before removal - "
		"the pre-removal pending request and every later stale request must discard");
	CHECK(OldPhaseStartCount == 1);
	INFO("The replacement phase is expected to have executed every tick since re-registration, the mid-run Initialize included");
	CHECK(NewPhaseStartCount == 3);
}

#if WITH_MASSENTITY_DEBUG
/**
 * A deferred request naming a removed phase is a legal race and must discard QUIETLY. The discard is asserted
 * through the coordinator's debug counter rather than the error channel: the stale-handle ensure a regression
 * would fall into fires once per session and other tests legitimately absorb it, so its absence here proves
 * nothing in a full-suite run.
 */
TEST_CASE_METHOD(FMassLLTProcessingPhasesFixture, "Mass::ProcessingPhases::StaleRequestQuietDiscard", "[Mass][ProcessingPhases][Debug]")
{
	InitializePhaseManager();

	int32 RemovedPhaseStartCount = 0;

	UE::Mass::FPhaseCoordinator& Coordinator = PhaseManager->GetPhaseCoordinator();
	UE::Mass::FPhaseDescriptor RemovablePhase;
	RemovablePhase.Name = TEXT("LLTQuietDiscardPhase");
	const UE::Mass::FPhaseHandle Handle = Coordinator.RegisterPhase(RemovablePhase);
	REQUIRE(Handle.IsValid());

	Coordinator.GetOnPhaseStart(Handle).AddLambda([&RemovedPhaseStartCount](const float)
		{
			++RemovedPhaseStartCount;
		});

	// request first, remove second: the request must survive to the first boundary and discard there
	Coordinator.ExecutePhaseDeferred(Handle);
	REQUIRE(Coordinator.RemovePhase(Handle));

	for (int32 Index = 0; Index <= 1; ++Index)
	{
		Tick();
	}
	WaitForCompletion();

	INFO("A request naming a removed phase is expected to discard without executing");
	CHECK(RemovedPhaseStartCount == 0);
	INFO("The discard is expected to take the quiet path, not the stale-handle ensure");
	CHECK(Coordinator.DebugGetNumQuietRequestDiscards() == 1);
}
#endif // WITH_MASSENTITY_DEBUG - the quiet path is only observable through the debug counter, so a config without it does not run the test

/**
 * Ordering edges execute as part of the anchor: the after-set at the anchor's boundary (transitively - an attached
 * phase's own after-set fires too), the before-set ahead of the anchor's graph, and a multi-anchor subject
 * executes once per anchor execution. The first tick's event order is asserted exactly.
 */
TEST_CASE_METHOD(FMassLLTProcessingPhasesFixture, "Mass::ProcessingPhases::PhaseOrderingChain", "[Mass][ProcessingPhases]")
{
	InitializePhaseManager();
	UMassLLTStaticCounterProcessor::StaticCounter = 0;

	TArray<FName> Sequence;
	int32 CountA = 0;
	int32 CountB = 0;
	int32 CountC = 0;
	int32 CountD = 0;

	UE::Mass::FPhaseCoordinator& Coordinator = PhaseManager->GetPhaseCoordinator();

	auto AppendCounting = [&Coordinator, &Sequence](const TCHAR* Name, int32& Counter) -> UE::Mass::FPhaseHandle
		{
			UE::Mass::FPhaseDescriptor Descriptor;
			Descriptor.Name = Name;
			const UE::Mass::FPhaseHandle Handle = Coordinator.RegisterPhase(Descriptor);
			if (Handle.IsValid())
			{
				Coordinator.GetOnPhaseStart(Handle).AddLambda([&Sequence, &Counter, PhaseName = FName(Name)](const float)
					{
						++Counter;
						if (Sequence.Num() < 7)
						{
							Sequence.Add(PhaseName);
						}
					});
			}
			return Handle;
		};

	const UE::Mass::FPhaseHandle HandleA = AppendCounting(TEXT("LLTOrderA"), CountA);
	const UE::Mass::FPhaseHandle HandleB = AppendCounting(TEXT("LLTOrderB"), CountB);
	const UE::Mass::FPhaseHandle HandleC = AppendCounting(TEXT("LLTOrderC"), CountC);
	const UE::Mass::FPhaseHandle HandleD = AppendCounting(TEXT("LLTOrderD"), CountD);
	REQUIRE((HandleA.IsValid() && HandleB.IsValid() && HandleC.IsValid() && HandleD.IsValid()));

	// a real graph on one chain member, so a chained execution covers the forced-inline path with work in it
	UE::Mass::FPhaseDescriptor SeededPhase;
	SeededPhase.Name = TEXT("LLTOrderSeeded");
	SeededPhase.SeedProcessors.Add(GetMutableDefault<UMassLLTStaticCounterProcessor>());
	const UE::Mass::FPhaseHandle SeededHandle = Coordinator.RegisterPhase(SeededPhase);
	REQUIRE(SeededHandle.IsValid());
	REQUIRE(Coordinator.AddPhaseOrdering(SeededHandle, UE::Mass::EPhaseOrdering::After, HandleC));

	const UE::Mass::FPhaseHandle PrePhysicsHandle = Coordinator.GetPhaseHandle(EMassProcessingPhase::PrePhysics);
	const UE::Mass::FPhaseHandle StartPhysicsHandle = Coordinator.GetPhaseHandle(EMassProcessingPhase::StartPhysics);
	Coordinator.GetOnPhaseEnd(PrePhysicsHandle).AddLambda([&Sequence](const float)
		{
			if (Sequence.Num() < 7)
			{
				Sequence.Add(TEXT("PrePhysicsEnd"));
			}
		});
	Coordinator.GetOnPhaseStart(StartPhysicsHandle).AddLambda([&Sequence](const float)
		{
			if (Sequence.Num() < 7)
			{
				Sequence.Add(TEXT("StartPhysicsStart"));
			}
		});

	// A after PrePhysics; C and D after A; B before StartPhysics; D also after B (multi-anchor)
	REQUIRE(Coordinator.AddPhaseOrdering(HandleA, UE::Mass::EPhaseOrdering::After, PrePhysicsHandle));
	REQUIRE(Coordinator.AddPhaseOrdering(HandleC, UE::Mass::EPhaseOrdering::After, HandleA));
	REQUIRE(Coordinator.AddPhaseOrdering(HandleD, UE::Mass::EPhaseOrdering::After, HandleA));
	REQUIRE(Coordinator.AddPhaseOrdering(HandleB, UE::Mass::EPhaseOrdering::Before, StartPhysicsHandle));
	REQUIRE(Coordinator.AddPhaseOrdering(HandleD, UE::Mass::EPhaseOrdering::After, HandleB));

	for (int32 Index = 0; Index <= 2; ++Index)
	{
		Tick();
	}
	WaitForCompletion();

	const TArray<FName> ExpectedSequence = { TEXT("PrePhysicsEnd"), TEXT("LLTOrderA"), TEXT("LLTOrderC"), TEXT("LLTOrderD")
		, TEXT("LLTOrderB"), TEXT("LLTOrderD"), TEXT("StartPhysicsStart") };
	INFO("Attached phases are expected to execute in chain order: anchor boundary, attachment order, "
		"before-set ahead of the anchor's start");
	CHECK(JoinNames(Sequence) == JoinNames(ExpectedSequence));
	INFO("A single-anchor subject is expected to execute once per tick");
	CHECK(CountA == TickIndex + 1);
	INFO("A transitively attached subject is expected to execute once per tick");
	CHECK(CountC == TickIndex + 1);
	INFO("A before-attached subject is expected to execute once per tick");
	CHECK(CountB == TickIndex + 1);
	INFO("A dual-anchor subject is expected to execute twice per tick");
	CHECK(CountD == (TickIndex + 1) * 2);
	INFO("A chain member with a real graph is expected to have run it once per tick");
	CHECK(UMassLLTStaticCounterProcessor::StaticCounter == TickIndex + 1);
}

/**
 * AddPhaseOrdering's rejections: cycles (direct and transitive), duplicates, base-phase subjects, and
 * self-edges all return false; RemovePhaseOrdering detaches a live edge (the subject stops auto-executing)
 * and rejects a nonexistent one.
 */
TEST_CASE_METHOD(FMassLLTProcessingPhasesFixture, "Mass::ProcessingPhases::PhaseOrderingValidation", "[Mass][ProcessingPhases]")
{
	InitializePhaseManager();

	int32 CountA = 0;
	bool bDirectCycleRejected = false;
	bool bTransitiveCycleRejected = false;
	bool bBeforeListCycleRejected = false;
	bool bDuplicateRejected = false;
	bool bBaseSubjectRejected = false;
	bool bSelfEdgeRejected = false;
	bool bEdgeRemoved = false;
	bool bMissingEdgeRemovalRejected = false;
	int32 CountAtDetach = 0;

	UE::Mass::FPhaseCoordinator& Coordinator = PhaseManager->GetPhaseCoordinator();
	UE::Mass::FPhaseDescriptor Descriptor;
	Descriptor.Name = TEXT("LLTEdgePhaseA");
	const UE::Mass::FPhaseHandle HandleA = Coordinator.RegisterPhase(Descriptor);
	Descriptor.Name = TEXT("LLTEdgePhaseB");
	const UE::Mass::FPhaseHandle HandleB = Coordinator.RegisterPhase(Descriptor);
	Descriptor.Name = TEXT("LLTEdgePhaseC");
	const UE::Mass::FPhaseHandle HandleC = Coordinator.RegisterPhase(Descriptor);
	Descriptor.Name = TEXT("LLTEdgePhaseD");
	const UE::Mass::FPhaseHandle HandleD = Coordinator.RegisterPhase(Descriptor);
	REQUIRE((HandleA.IsValid() && HandleB.IsValid() && HandleC.IsValid() && HandleD.IsValid()));

	Coordinator.GetOnPhaseStart(HandleA).AddLambda([&CountA](const float)
		{
			++CountA;
		});

	const UE::Mass::FPhaseHandle PrePhysicsHandle = Coordinator.GetPhaseHandle(EMassProcessingPhase::PrePhysics);

	// A after PrePhysics (the live edge removed later); B after A; C after B
	REQUIRE(Coordinator.AddPhaseOrdering(HandleA, UE::Mass::EPhaseOrdering::After, PrePhysicsHandle));
	REQUIRE(Coordinator.AddPhaseOrdering(HandleB, UE::Mass::EPhaseOrdering::After, HandleA));
	REQUIRE(Coordinator.AddPhaseOrdering(HandleC, UE::Mass::EPhaseOrdering::After, HandleB));

	{
		// each rejection is an ensureMsgf recovering on its return value; the scope absorbs them, and the
		// booleans below are what the test actually asserts
		FEnsureScope EnsureScope;

		bDirectCycleRejected = (Coordinator.AddPhaseOrdering(HandleA, UE::Mass::EPhaseOrdering::After, HandleB) == false);
		bTransitiveCycleRejected = (Coordinator.AddPhaseOrdering(HandleA, UE::Mass::EPhaseOrdering::Before, HandleC) == false);
		// a cycle whose detection has to walk a Before list: D before A, then A after D would close the loop
		bBeforeListCycleRejected = Coordinator.AddPhaseOrdering(HandleD, UE::Mass::EPhaseOrdering::Before, HandleA)
			&& (Coordinator.AddPhaseOrdering(HandleA, UE::Mass::EPhaseOrdering::After, HandleD) == false);
		bDuplicateRejected = (Coordinator.AddPhaseOrdering(HandleB, UE::Mass::EPhaseOrdering::After, HandleA) == false);
		bBaseSubjectRejected = (Coordinator.AddPhaseOrdering(PrePhysicsHandle, UE::Mass::EPhaseOrdering::After, HandleA) == false);
		bSelfEdgeRejected = (Coordinator.AddPhaseOrdering(HandleA, UE::Mass::EPhaseOrdering::After, HandleA) == false);
		bMissingEdgeRemovalRejected = (Coordinator.RemovePhaseOrdering(HandleC, UE::Mass::EPhaseOrdering::After, HandleA) == false);
	}

	for (int32 Index = 0; Index <= 2; ++Index)
	{
		WaitForCompletion();
		if (TickIndex == 0)
		{
			CountAtDetach = CountA;
			bEdgeRemoved = Coordinator.RemovePhaseOrdering(HandleA, UE::Mass::EPhaseOrdering::After, PrePhysicsHandle);
		}
		Tick();
	}
	WaitForCompletion();

	INFO("A direct cycle is expected to be rejected");
	CHECK(bDirectCycleRejected);
	INFO("A transitive cycle is expected to be rejected");
	CHECK(bTransitiveCycleRejected);
	INFO("A cycle reached through a Before list is expected to be rejected");
	CHECK(bBeforeListCycleRejected);
	INFO("A duplicate edge is expected to be rejected");
	CHECK(bDuplicateRejected);
	INFO("A base phase is expected to be rejected as a subject");
	CHECK(bBaseSubjectRejected);
	INFO("A self-edge is expected to be rejected");
	CHECK(bSelfEdgeRejected);
	INFO("Removing a nonexistent edge is expected to be rejected");
	CHECK(bMissingEdgeRemovalRejected);
	INFO("Removing a live edge is expected to succeed");
	CHECK(bEdgeRemoved);
	INFO("The detached subject is expected to have stopped auto-executing");
	CHECK(CountA == CountAtDetach);
}

/**
 * RemovePhase splices ordering edges through the removed phase, position-preservingly: with A's after-set
 * [B, Z], B's after-set [C], and S attached before B, removing B leaves A's after-set [S, C, Z] - B's
 * dependents (both directions) take B's slot ahead of Z, and B never executes again.
 */
TEST_CASE_METHOD(FMassLLTProcessingPhasesFixture, "Mass::ProcessingPhases::PhaseOrderingSplice", "[Mass][ProcessingPhases]")
{
	InitializePhaseManager();

	TArray<FName> FirstTickSequence;
	TArray<FName> PostRemovalSequence;
	int32 CountB = 0;
	int32 CountC = 0;
	bool bRemoved = false;
	bool bRemovalSucceeded = false;

	UE::Mass::FPhaseCoordinator& Coordinator = PhaseManager->GetPhaseCoordinator();

	auto AppendRecording = [&](const TCHAR* Name, int32* Counter) -> UE::Mass::FPhaseHandle
		{
			UE::Mass::FPhaseDescriptor Descriptor;
			Descriptor.Name = Name;
			const UE::Mass::FPhaseHandle Handle = Coordinator.RegisterPhase(Descriptor);
			if (Handle.IsValid())
			{
				Coordinator.GetOnPhaseStart(Handle).AddLambda(
					[&FirstTickSequence, &PostRemovalSequence, &bRemoved, Counter, PhaseName = FName(Name)](const float)
					{
						if (Counter)
						{
							++(*Counter);
						}
						TArray<FName>& Target = bRemoved ? PostRemovalSequence : FirstTickSequence;
						const int32 Cap = bRemoved ? 4 : 5;
						if (Target.Num() < Cap)
						{
							Target.Add(PhaseName);
						}
					});
			}
			return Handle;
		};

	const UE::Mass::FPhaseHandle HandleA = AppendRecording(TEXT("LLTSpliceA"), nullptr);
	const UE::Mass::FPhaseHandle HandleB = AppendRecording(TEXT("LLTSpliceB"), &CountB);
	const UE::Mass::FPhaseHandle HandleC = AppendRecording(TEXT("LLTSpliceC"), &CountC);
	const UE::Mass::FPhaseHandle HandleS = AppendRecording(TEXT("LLTSpliceS"), nullptr);
	const UE::Mass::FPhaseHandle HandleZ = AppendRecording(TEXT("LLTSpliceZ"), nullptr);
	REQUIRE((HandleA.IsValid() && HandleB.IsValid() && HandleC.IsValid() && HandleS.IsValid() && HandleZ.IsValid()));

	const UE::Mass::FPhaseHandle PrePhysicsHandle = Coordinator.GetPhaseHandle(EMassProcessingPhase::PrePhysics);
	REQUIRE(Coordinator.AddPhaseOrdering(HandleA, UE::Mass::EPhaseOrdering::After, PrePhysicsHandle));
	REQUIRE(Coordinator.AddPhaseOrdering(HandleB, UE::Mass::EPhaseOrdering::After, HandleA));
	REQUIRE(Coordinator.AddPhaseOrdering(HandleZ, UE::Mass::EPhaseOrdering::After, HandleA));
	REQUIRE(Coordinator.AddPhaseOrdering(HandleC, UE::Mass::EPhaseOrdering::After, HandleB));
	REQUIRE(Coordinator.AddPhaseOrdering(HandleS, UE::Mass::EPhaseOrdering::Before, HandleB));

	for (int32 Index = 0; Index <= 2; ++Index)
	{
		WaitForCompletion();
		if (TickIndex == 0 && bRemoved == false)
		{
			bRemovalSucceeded = Coordinator.RemovePhase(HandleB);
			bRemoved = true;
		}
		Tick();
	}
	WaitForCompletion();

	INFO("Removing the chain's middle phase is expected to succeed");
	CHECK(bRemovalSucceeded);
	const TArray<FName> ExpectedFirst = { TEXT("LLTSpliceA"), TEXT("LLTSpliceS"), TEXT("LLTSpliceB")
		, TEXT("LLTSpliceC"), TEXT("LLTSpliceZ") };
	INFO("Pre-removal, the chain is expected to run A, then B's chain (S before, C after), then Z");
	CHECK(JoinNames(FirstTickSequence) == JoinNames(ExpectedFirst));
	const TArray<FName> ExpectedPostRemoval = { TEXT("LLTSpliceA"), TEXT("LLTSpliceS")
		, TEXT("LLTSpliceC"), TEXT("LLTSpliceZ") };
	INFO("Post-removal, B's dependents are expected to hold B's position ahead of Z");
	CHECK(JoinNames(PostRemovalSequence) == JoinNames(ExpectedPostRemoval));
	INFO("The removed middle phase is expected to have executed only before removal");
	CHECK(CountB == 1);
	INFO("The chain tail is expected to have kept executing through the splice");
	CHECK(CountC == TickIndex + 1);
}

/**
 * Nothing may run between a chain member and its anchor: an ad-hoc deferred request pending while a chain executes
 * must wait for the anchor's own boundary, not sneak in at a member's - the member's boundary does not drain.
 */
TEST_CASE_METHOD(FMassLLTProcessingPhasesFixture, "Mass::ProcessingPhases::ChainMemberDrainGuard", "[Mass][ProcessingPhases]")
{
	InitializePhaseManager();

	TArray<FName> Sequence;
	UE::Mass::FPhaseCoordinator& Coordinator = PhaseManager->GetPhaseCoordinator();

	auto AppendRecording = [&Coordinator, &Sequence](const TCHAR* Name) -> UE::Mass::FPhaseHandle
		{
			UE::Mass::FPhaseDescriptor Descriptor;
			Descriptor.Name = Name;
			const UE::Mass::FPhaseHandle Handle = Coordinator.RegisterPhase(Descriptor);
			if (Handle.IsValid())
			{
				Coordinator.GetOnPhaseStart(Handle).AddLambda([&Sequence, PhaseName = FName(Name)](const float)
					{
						if (Sequence.Num() < 4)
						{
							Sequence.Add(PhaseName);
						}
					});
			}
			return Handle;
		};

	const UE::Mass::FPhaseHandle HandleX = AppendRecording(TEXT("LLTGuardX"));
	const UE::Mass::FPhaseHandle HandleM = AppendRecording(TEXT("LLTGuardM"));
	const UE::Mass::FPhaseHandle HandleR = AppendRecording(TEXT("LLTGuardR"));
	REQUIRE((HandleX.IsValid() && HandleM.IsValid() && HandleR.IsValid()));

	const UE::Mass::FPhaseHandle PrePhysicsHandle = Coordinator.GetPhaseHandle(EMassProcessingPhase::PrePhysics);
	Coordinator.GetOnPhaseEnd(PrePhysicsHandle).AddLambda([this, HandleR](const float)
		{
			// pending while X's chain executes at this boundary - it must run after the whole chain
			PhaseManager->GetPhaseCoordinator().ExecutePhaseDeferred(HandleR);
		});
	REQUIRE(Coordinator.AddPhaseOrdering(HandleX, UE::Mass::EPhaseOrdering::After, PrePhysicsHandle));
	REQUIRE(Coordinator.AddPhaseOrdering(HandleM, UE::Mass::EPhaseOrdering::Before, HandleX));

	Tick();
	WaitForCompletion();

	const TArray<FName> ExpectedSequence = { TEXT("LLTGuardM"), TEXT("LLTGuardX"), TEXT("LLTGuardR") };
	INFO("The pending request is expected to run after the whole chain, never between a member and its anchor");
	CHECK(JoinNames(Sequence) == JoinNames(ExpectedSequence));
}

/**
 * A drained request must not run a phase whose ordering chain reaches the boundary phase: with A's after-set
 * containing P, a request for A pending at P's own boundary would re-execute P nested inside its completion path.
 * The drain has to route such a request to a follow-up task - so at the moment P's trigger returns, P has executed
 * exactly once, and A (with its chained P) only runs when the queue gets pumped afterwards.
 */
TEST_CASE_METHOD(FMassLLTProcessingPhasesFixture, "Mass::ProcessingPhases::OrderedRequestNestingGuard", "[Mass][ProcessingPhases]")
{
	InitializePhaseManager();

	int32 CountP = 0;
	int32 CountA = 0;
	bool bRequested = false;

	UE::Mass::FPhaseCoordinator& Coordinator = PhaseManager->GetPhaseCoordinator();
	UE::Mass::FPhaseDescriptor Descriptor;
	Descriptor.Name = TEXT("LLTNestingP");
	const UE::Mass::FPhaseHandle HandleP = Coordinator.RegisterPhase(Descriptor);
	Descriptor.Name = TEXT("LLTNestingA");
	const UE::Mass::FPhaseHandle HandleA = Coordinator.RegisterPhase(Descriptor);
	REQUIRE((HandleP.IsValid() && HandleA.IsValid()));

	Coordinator.GetOnPhaseStart(HandleP).AddLambda([&CountP](const float)
		{
			++CountP;
		});
	Coordinator.GetOnPhaseStart(HandleA).AddLambda([&CountA](const float)
		{
			++CountA;
		});
	Coordinator.GetOnPhaseEnd(HandleP).AddLambda([this, &bRequested, HandleA](const float)
		{
			if (bRequested == false)
			{
				bRequested = true;
				PhaseManager->GetPhaseCoordinator().ExecutePhaseDeferred(HandleA);
			}
		});
	REQUIRE(Coordinator.AddPhaseOrdering(HandleP, UE::Mass::EPhaseOrdering::After, HandleA));

	const FGraphEventRef CompletionEventLocal = FGraphEvent::CreateGraphEvent();
	Coordinator.ExecutePhase(HandleP, DeltaTime, CompletionEventLocal, ENamedThreads::GameThread);
	const int32 CountPAtTriggerReturn = CountP;
	CompletionEventLocal->DispatchSubsequents();
	// the routed request executes from a follow-up game-thread task - give it its queue
	FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);

	INFO("At trigger return the phase is expected to have executed exactly once - "
		"the pending request for its chain anchor must not run inside its completion path");
	CHECK(CountPAtTriggerReturn == 1);
	INFO("The chain anchor is expected to have executed once, from the follow-up task");
	CHECK(CountA == 1);
	INFO("The chained phase is expected to have executed twice in total - its own drive plus the anchor's after-set");
	CHECK(CountP == 2);
}

/**
 * A phase re-requesting itself from its own OnPhaseEnd must not spin the boundary that drained it: each boundary
 * executes only the requests pending when it was reached, so a self-requeueing phase executes at most once per
 * boundary.
 */
TEST_CASE_METHOD(FMassLLTProcessingPhasesFixture, "Mass::ProcessingPhases::CustomPhaseSelfRequeue", "[Mass][ProcessingPhases]")
{
	InitializePhaseManager();
	UMassLLTStaticCounterProcessor::StaticCounter = 0;

	TArray<int32> ExecutionBoundaryIds;
	int32 BoundaryCounter = 0;
	int32 RemainingRequeues = 3;
	bool bKicked = false;

	UE::Mass::FPhaseCoordinator& Coordinator = PhaseManager->GetPhaseCoordinator();

	UE::Mass::FPhaseDescriptor CustomPhase;
	CustomPhase.Name = TEXT("LLTSelfRequeuePhase");
	CustomPhase.SeedProcessors.Add(GetMutableDefault<UMassLLTStaticCounterProcessor>());
	const UE::Mass::FPhaseHandle CustomPhaseHandle = Coordinator.RegisterPhase(CustomPhase);
	REQUIRE(CustomPhaseHandle.IsValid());

	for (int32 PhaseIndex = 0; PhaseIndex < int32(EMassProcessingPhase::MAX); ++PhaseIndex)
	{
		Coordinator.GetOnPhaseEnd(Coordinator.GetPhaseHandle(PhaseIndex)).AddLambda([&BoundaryCounter](const float)
			{
				++BoundaryCounter;
			});
	}

	Coordinator.GetOnPhaseEnd(Coordinator.GetPhaseHandle(EMassProcessingPhase::PrePhysics)).AddLambda(
		[this, &bKicked, CustomPhaseHandle](const float)
		{
			if (bKicked == false)
			{
				bKicked = true;
				PhaseManager->GetPhaseCoordinator().ExecutePhaseDeferred(CustomPhaseHandle);
			}
		});
	Coordinator.GetOnPhaseStart(CustomPhaseHandle).AddLambda([&ExecutionBoundaryIds, &BoundaryCounter](const float)
		{
			ExecutionBoundaryIds.Add(BoundaryCounter);
		});
	Coordinator.GetOnPhaseEnd(CustomPhaseHandle).AddLambda([this, &RemainingRequeues, CustomPhaseHandle](const float)
		{
			if (RemainingRequeues-- > 0)
			{
				PhaseManager->GetPhaseCoordinator().ExecutePhaseDeferred(CustomPhaseHandle);
			}
		});

	for (int32 Index = 0; Index <= 2; ++Index)
	{
		Tick();
	}
	WaitForCompletion();

	INFO("The self-requeueing phase is expected to have executed the kick plus one per requeue");
	CHECK(UMassLLTStaticCounterProcessor::StaticCounter == 4);
	INFO("Expecting one recorded boundary id per execution");
	CHECK(ExecutionBoundaryIds.Num() == 4);
	bool bBoundariesStrictlyIncreasing = true;
	for (int32 Index = 1; Index < ExecutionBoundaryIds.Num(); ++Index)
	{
		bBoundariesStrictlyIncreasing = bBoundariesStrictlyIncreasing && (ExecutionBoundaryIds[Index - 1] < ExecutionBoundaryIds[Index]);
	}
	INFO("Each execution is expected to land at a distinct, later boundary");
	CHECK(bBoundariesStrictlyIncreasing);
}

/**
 * A deferred request naming the boundary phase itself (here: a tick-driven phase re-requesting itself from its own
 * OnPhaseEnd) cannot execute at that boundary - executing a phase from within its own completion path would
 * re-enter its processing queue - so it executes from a follow-up task once that path unwinds.
 */
TEST_CASE_METHOD(FMassLLTProcessingPhasesFixture, "Mass::ProcessingPhases::CustomPhaseBoundarySelfRequest", "[Mass][ProcessingPhases]")
{
	InitializePhaseManager();

	int32 PrePhysicsStartCount = 0;
	bool bKicked = false;

	UE::Mass::FPhaseCoordinator& Coordinator = PhaseManager->GetPhaseCoordinator();
	const UE::Mass::FPhaseHandle PrePhysicsHandle = Coordinator.GetPhaseHandle(EMassProcessingPhase::PrePhysics);

	Coordinator.GetOnPhaseStart(PrePhysicsHandle).AddLambda([&PrePhysicsStartCount](const float)
		{
			++PrePhysicsStartCount;
		});
	Coordinator.GetOnPhaseEnd(PrePhysicsHandle).AddLambda([this, &bKicked](const float)
		{
			if (bKicked == false)
			{
				bKicked = true;
				UE::Mass::FPhaseCoordinator& LocalCoordinator = PhaseManager->GetPhaseCoordinator();
				LocalCoordinator.ExecutePhaseDeferred(LocalCoordinator.GetPhaseHandle(EMassProcessingPhase::PrePhysics));
			}
		});

	for (int32 Index = 0; Index <= 2; ++Index)
	{
		Tick();
		// the follow-up task lands on the main game-thread queue, which nothing in this program services on its
		// own - the automation twin gets that pumping for free from the latent-command loop between Update calls
		FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
	}
	WaitForCompletion();
	FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);

	// one tick-driven execution per tick, plus exactly one deferred execution at the boundary after the kick
	INFO("The self-requested phase is expected to have executed once per tick plus once deferred");
	CHECK(PrePhysicsStartCount == TickIndex + 2);
}

/**
 * A drained execution nesting a second processing queue's full run - blocking execution, cleanup, and command
 * flush - inside the boundary phase's completion path: both the requested phase and the phase whose boundary
 * drains the request carry processors, so both sides of the nesting are real queue runs. Completing at all is the
 * point - a lock held across either queue's completion fan-out wedges this shape instead of finishing it.
 */
TEST_CASE_METHOD(FMassLLTProcessingPhasesFixture, "Mass::ProcessingPhases::CustomPhaseNonEmptyNestedDrain", "[Mass][ProcessingPhases]")
{
	PhasesConfig[int32(EMassProcessingPhase::PrePhysics)].ProcessorCDOs.Add(GetMutableDefault<UMassLLTStaticCounterProcessor>());
	PhasesConfig[int32(EMassProcessingPhase::StartPhysics)].ProcessorCDOs.Add(GetMutableDefault<UMassLLTStaticCounterProcessor>());
	InitializePhaseManager();

	int32 StartPhysicsStartCount = 0;
	bool bKicked = false;

	UE::Mass::FPhaseCoordinator& Coordinator = PhaseManager->GetPhaseCoordinator();

	Coordinator.GetOnPhaseStart(Coordinator.GetPhaseHandle(EMassProcessingPhase::StartPhysics)).AddLambda([&StartPhysicsStartCount](const float)
		{
			++StartPhysicsStartCount;
		});
	Coordinator.GetOnPhaseEnd(Coordinator.GetPhaseHandle(EMassProcessingPhase::PrePhysics)).AddLambda([this, &bKicked](const float)
		{
			if (bKicked == false)
			{
				bKicked = true;
				// a request for a different, non-empty phase: drained at PrePhysics' boundary,
				// it runs StartPhysics' queue nested inside PrePhysics' completion path
				UE::Mass::FPhaseCoordinator& LocalCoordinator = PhaseManager->GetPhaseCoordinator();
				LocalCoordinator.ExecutePhaseDeferred(LocalCoordinator.GetPhaseHandle(EMassProcessingPhase::StartPhysics));
			}
		});

	for (int32 Index = 0; Index <= 2; ++Index)
	{
		Tick();
	}
	WaitForCompletion();

	// one tick-driven execution per tick, plus exactly one nested drained execution after the kick
	INFO("The requested non-empty phase is expected to have executed once per tick plus once from the nested drain");
	CHECK(StartPhysicsStartCount == TickIndex + 2);
}

/**
 * ExecutePhase called while another phase is executing must not start a second phase - the coordinator defers it
 * to the executing phase's boundary instead. The call is made from a phase-start delegate, so what this covers is
 * synchronous re-entry rather than the async-tail overlap a non-blocking tick group produces; both reach the gate
 * through the same CurrentPhaseIndex state, and this way round is deterministic.
 */
TEST_CASE_METHOD(FMassLLTProcessingPhasesFixture, "Mass::ProcessingPhases::PhaseOverlapDeferral", "[Mass][ProcessingPhases]")
{
	InitializePhaseManager();
	UMassLLTStaticCounterProcessor::StaticCounter = 0;

	TArray<FName> Sequence;
	FGraphEventRef DeferredCallEvent;
	bool bEventCompleteRightAfterDeferral = true;
	bool bKicked = false;

	UE::Mass::FPhaseCoordinator& Coordinator = PhaseManager->GetPhaseCoordinator();

	UE::Mass::FPhaseDescriptor CustomPhase;
	CustomPhase.Name = TEXT("LLTOverlapPhase");
	CustomPhase.SeedProcessors.Add(GetMutableDefault<UMassLLTStaticCounterProcessor>());
	const UE::Mass::FPhaseHandle CustomPhaseHandle = Coordinator.RegisterPhase(CustomPhase);
	REQUIRE(CustomPhaseHandle.IsValid());

	const UE::Mass::FPhaseHandle PrePhysicsHandle = Coordinator.GetPhaseHandle(EMassProcessingPhase::PrePhysics);

	Coordinator.GetOnPhaseStart(PrePhysicsHandle).AddLambda([&, CustomPhaseHandle](const float DeltaSeconds)
		{
			if (bKicked)
			{
				return;
			}
			bKicked = true;
			Sequence.Add(TEXT("PrePhysicsStart"));

			// the illegal call this test is about: PrePhysics is mid-execution, so this must not run inline
			UE::Mass::FPhaseCoordinator& LocalCoordinator = PhaseManager->GetPhaseCoordinator();
			DeferredCallEvent = FGraphEvent::CreateGraphEvent();
			LocalCoordinator.ExecutePhase(CustomPhaseHandle, DeltaSeconds, DeferredCallEvent, ENamedThreads::GameThread);
			DeferredCallEvent->DispatchSubsequents();
			// the deferred call's signal has to keep the event open until the phase actually runs -
			// a caller ordering other work against this phase relies on exactly that
			bEventCompleteRightAfterDeferral = DeferredCallEvent->IsComplete();
		});
	Coordinator.GetOnPhaseEnd(PrePhysicsHandle).AddLambda([&Sequence](const float)
		{
			if (Sequence.Num() == 1)
			{
				Sequence.Add(TEXT("PrePhysicsEnd"));
			}
		});
	Coordinator.GetOnPhaseStart(CustomPhaseHandle).AddLambda([&Sequence](const float)
		{
			Sequence.Add(TEXT("CustomStart"));
		});
	Coordinator.GetOnPhaseStart(Coordinator.GetPhaseHandle(EMassProcessingPhase::StartPhysics)).AddLambda([&Sequence](const float)
		{
			if (Sequence.Num() == 3)
			{
				Sequence.Add(TEXT("StartPhysicsStart"));
			}
		});

	{
		// the gate logs a production Warning for the first deferral it makes, which is this test's PASS path
		FExpectMassWarnings ExpectedDeferralWarning;

		for (int32 Index = 0; Index <= 2; ++Index)
		{
			Tick();
		}
		WaitForCompletion();
	}

	// the deferred phase belongs to the boundary of the phase that displaced it, so it has to land after that
	// phase ended and before the driver's next phase started - not merely "somewhere later"
	const TArray<FName> ExpectedSequence = { TEXT("PrePhysicsStart"), TEXT("PrePhysicsEnd"), TEXT("CustomStart"), TEXT("StartPhysicsStart") };
	INFO("The deferred phase is expected to run at the executing phase's boundary, after it ended and before the next phase started");
	CHECK(JoinNames(Sequence) == JoinNames(ExpectedSequence));
	INFO("The deferred phase is expected to have executed exactly once - deferring must not drop or duplicate it");
	CHECK(UMassLLTStaticCounterProcessor::StaticCounter == 1);
	INFO("The deferred call's completion event is expected to stay open until the phase actually runs");
	CHECK_FALSE(bEventCompleteRightAfterDeferral);
	INFO("The deferred call's completion event is expected to have completed once the phase ran");
	CHECK((DeferredCallEvent.IsValid() && DeferredCallEvent->IsComplete()));
}

/**
 * The overlap shape the gate exists for, produced asynchronously: a phase's async tail outliving its own driving
 * task, with the next phase's task already on the game thread. Two phase tasks are dispatched back-to-back with
 * deliberately no prerequisite between them, and the first phase's graph blocks on an event released only after
 * the second task's trigger has returned - the overlap is guaranteed, not raced for, so the gate must defer the
 * second phase. Both completion events resolving, in order, is the contract under test; a regression here wedges
 * rather than fails, so the blocking wait carries a timeout backstop and completion is polled with a budget.
 */
TEST_CASE_METHOD(FMassLLTProcessingPhasesFixture, "Mass::ProcessingPhases::AsyncPhaseOverlapDeferral", "[Mass][ProcessingPhases]")
{
	/** Runs a phase and records, right after the trigger returned, whether the phase had started - a deferred call returns without starting it. */
	struct FRecordingPhaseTickTask
	{
		FRecordingPhaseTickTask(const TSharedRef<FMassProcessingPhaseManager>& InPhaseManager, const EMassProcessingPhase InPhase
				, const float InDeltaTime, TFunction<void()> InAfterTrigger)
			: PhaseManager(InPhaseManager), Phase(InPhase), DeltaTime(InDeltaTime), AfterTrigger(MoveTemp(InAfterTrigger))
		{
		}
		static TStatId GetStatId()
		{
			RETURN_QUICK_DECLARE_CYCLE_STAT(FRecordingPhaseTickTask, STATGROUP_TaskGraphTasks);
		}
		static ENamedThreads::Type GetDesiredThread()
		{
			return ENamedThreads::GameThread;
		}
		static ESubsequentsMode::Type GetSubsequentsMode()
		{
			return ESubsequentsMode::TrackSubsequents;
		}
		void DoTask(ENamedThreads::Type CurrentThread, const FGraphEventRef& MyCompletionGraphEvent)
		{
			PhaseManager->TriggerPhase(Phase, DeltaTime, MyCompletionGraphEvent, CurrentThread);
			AfterTrigger();
		}

	private:
		const TSharedRef<FMassProcessingPhaseManager> PhaseManager;
		const EMassProcessingPhase Phase = EMassProcessingPhase::MAX;
		const float DeltaTime = 0.f;
		TFunction<void()> AfterTrigger;
	};

	// The async tail needs both; forced on rather than skipped-when-off, so the coverage does not depend on the environment.
	FScopedBoolCVar ForcedProcessingQueue(TEXT("mass.UseProcessingQueue"), true);
	FScopedBoolCVar ForcedFullyParallel(TEXT("mass.FullyParallel"), true);

	InitializePhaseManager();

	TArray<FName> Sequence;
	int32 StartPhysicsStartCount = 0;
	bool bDeferralObserved = false;

	UE::Mass::FPhaseCoordinator& Coordinator = PhaseManager->GetPhaseCoordinator();
	const UE::Mass::FPhaseHandle PrePhysicsHandle = Coordinator.GetPhaseHandle(EMassProcessingPhase::PrePhysics);

	// a worker-thread-capable payload holds PrePhysics' async tail open until the second task's trigger has
	// returned and released it - the overlap window is deterministic, not a timing bet. The timeout is a
	// wedge backstop only: with a working gate the release always comes first.
	FEvent* ReleaseTailEvent = FPlatformProcess::GetSynchEventFromPool(/*bIsManualReset=*/true);
	UMassLLTProcessor_A* SlowProcessor = NewTestProcessor<UMassLLTProcessor_A>(EntityManager);
	SlowProcessor->ExecutionFunction = [Event = ReleaseTailEvent](FMassEntityManager&, FMassExecutionContext&)
		{
			Event->Wait(/*WaitTime=*/10000);
		};
	Coordinator.RegisterDynamicProcessor(*SlowProcessor, PrePhysicsHandle);

	Coordinator.GetOnPhaseEnd(PrePhysicsHandle).AddLambda([&Sequence](const float)
		{
			if (Sequence.Num() == 0)
			{
				Sequence.Add(TEXT("PrePhysicsEnd"));
			}
		});
	Coordinator.GetOnPhaseStart(Coordinator.GetPhaseHandle(EMassProcessingPhase::StartPhysics)).AddLambda([&](const float)
		{
			++StartPhysicsStartCount;
			if (Sequence.Num() == 1)
			{
				Sequence.Add(TEXT("StartPhysicsStart"));
			}
		});

	bool bFirstPhaseCompleted = false;
	bool bSecondPhaseCompleted = false;
	{
		// the gate logs a production Warning for the first deferral it makes, which is this test's PASS path
		FExpectMassWarnings ExpectedDeferralWarning;

		// deliberately no prerequisite between the two - the second task has to arrive while the first phase's tail
		// is still in flight for the gate to engage
		const FGraphEventRef FirstPhaseEvent = TGraphTask<FMassLLTPhaseTickTask>::CreateTask()
			.ConstructAndDispatchWhenReady(PhaseManager.ToSharedRef(), EMassProcessingPhase::PrePhysics, DeltaTime);
		const FGraphEventRef SecondPhaseEvent = TGraphTask<FRecordingPhaseTickTask>::CreateTask()
			.ConstructAndDispatchWhenReady(PhaseManager.ToSharedRef(), EMassProcessingPhase::StartPhysics, DeltaTime
				, [&bDeferralObserved, &StartPhysicsStartCount, ReleaseTailEvent]()
				{
					// a deferred call returns without the phase having started; a direct one starts it inline.
					// Only now may the first phase's graph finish - the overlap existed for the whole trigger.
					bDeferralObserved = (StartPhysicsStartCount == 0);
					ReleaseTailEvent->Trigger();
				});

		int32 PumpBudget = 30000;
		while (PumpBudget-- > 0)
		{
			FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
			if (FirstPhaseEvent->IsComplete() && SecondPhaseEvent->IsComplete())
			{
				break;
			}
			FPlatformProcess::Sleep(0.001f);
		}

		// sampled before the waits below, which would otherwise make the two completion assertions tautological
		bFirstPhaseCompleted = FirstPhaseEvent->IsComplete();
		bSecondPhaseCompleted = SecondPhaseEvent->IsComplete();

		// releases the blocked processor on the wedged path too, so the fixture's teardown wait can finish
		ReleaseTailEvent->Trigger();
		// the release above unblocks the tail, so both graphs can now be waited to completion. Teardown destroys the
		// entity manager and stops the phase manager, and FPhaseCoordinator::Deinitialize ensures if a phase is still
		// executing, so a task left in flight here would turn a failed CHECK into an unabsorbed ensure and a use-after-free
		FTaskGraphInterface::Get().WaitUntilTaskCompletes(FirstPhaseEvent);
		FTaskGraphInterface::Get().WaitUntilTaskCompletes(SecondPhaseEvent);
	}

	INFO("The gate is expected to have deferred the overlapping call - the second phase must not start inside its own trigger");
	CHECK(bDeferralObserved);
	INFO("The first phase's completion event is expected to resolve");
	CHECK(bFirstPhaseCompleted);
	INFO("The overlapping second phase's completion event is expected to resolve - deferral must not strand it");
	CHECK(bSecondPhaseCompleted);
	const TArray<FName> ExpectedSequence = { TEXT("PrePhysicsEnd"), TEXT("StartPhysicsStart") };
	INFO("The second phase is expected to start only after the first one fully ended");
	CHECK(JoinNames(Sequence) == JoinNames(ExpectedSequence));

	// the waits above returned, so no task can still be inside the processor's Wait on this event
	FPlatformProcess::ReturnSynchEventToPool(ReleaseTailEvent);
}

/**
 * The follow-up-task path end to end: a phase re-requested through ExecutePhase from its own OnPhaseEnd gets
 * gate-deferred, and the boundary drain cannot run it inside the phase's own completion path - it executes from a
 * follow-up game-thread task after that path unwinds, still within the frame, with the deferred call's completion
 * event resolving only once the extra execution ran.
 */
TEST_CASE_METHOD(FMassLLTProcessingPhasesFixture, "Mass::ProcessingPhases::SamePhaseGateDeferral", "[Mass][ProcessingPhases]")
{
	InitializePhaseManager();

	FGraphEventRef GateDeferredEvent;
	int32 PrePhysicsStartCount = 0;
	bool bKicked = false;

	UE::Mass::FPhaseCoordinator& Coordinator = PhaseManager->GetPhaseCoordinator();
	const UE::Mass::FPhaseHandle PrePhysicsHandle = Coordinator.GetPhaseHandle(EMassProcessingPhase::PrePhysics);

	Coordinator.GetOnPhaseStart(PrePhysicsHandle).AddLambda([&PrePhysicsStartCount](const float)
		{
			++PrePhysicsStartCount;
		});
	Coordinator.GetOnPhaseEnd(PrePhysicsHandle).AddLambda([this, &GateDeferredEvent, &bKicked](const float DeltaSeconds)
		{
			if (bKicked)
			{
				return;
			}
			bKicked = true;
			// re-requesting the phase from its own end: the gate defers (the phase is still executing), and the
			// boundary cannot run it inline - the follow-up task has to
			UE::Mass::FPhaseCoordinator& LocalCoordinator = PhaseManager->GetPhaseCoordinator();
			GateDeferredEvent = FGraphEvent::CreateGraphEvent();
			LocalCoordinator.ExecutePhase(LocalCoordinator.GetPhaseHandle(EMassProcessingPhase::PrePhysics)
				, DeltaSeconds, GateDeferredEvent, ENamedThreads::GameThread);
			GateDeferredEvent->DispatchSubsequents();
		});

	{
		// the gate logs a production Warning for the first deferral it makes, which is this test's PASS path
		FExpectMassWarnings ExpectedDeferralWarning;

		for (int32 Index = 0; Index <= 2; ++Index)
		{
			Tick();
			// give the follow-up task a chance to run between ticks - it lands on the main game-thread queue
			FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
		}
		WaitForCompletion();
		FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
	}

	INFO("The re-requested phase is expected to have executed once per tick plus once from the follow-up task");
	CHECK(PrePhysicsStartCount == TickIndex + 2);
	INFO("The deferred call's completion event is expected to have resolved with the follow-up execution");
	CHECK((GateDeferredEvent.IsValid() && GateDeferredEvent->IsComplete()));
}

/**
 * The local-queue sibling of the same-phase gate test: a driver that dispatches phases on the game thread's local
 * queue and pumps only that queue (the editor's phase manager does exactly this) has to be able to resolve a
 * same-phase deferral without anyone servicing the main queue - the follow-up task must land on the requesting
 * call's queue, not a hardcoded one. Covers both request kinds: a gate-deferred ExecutePhase carries its own
 * CurrentThread, while a default-argument ExecutePhaseDeferred has to resolve to the queue the coordinator learned
 * from the driver.
 */
TEST_CASE_METHOD(FMassLLTProcessingPhasesFixture, "Mass::ProcessingPhases::LocalQueueSamePhaseDeferral", "[Mass][ProcessingPhases]")
{
	// Forced on rather than skipped-when-off, so the coverage does not depend on the environment.
	FScopedBoolCVar ForcedProcessingQueue(TEXT("mass.UseProcessingQueue"), true);

	InitializePhaseManager();

	// the local-queue driver shape: blocking execution, phases dispatched and pumped on GameThread_Local
	PhaseManager->SetBlockMainThreadDuringProcessing(true);

	FGraphEventRef GateDeferredEvent;
	int32 PrePhysicsStartCount = 0;
	bool bKicked = false;

	UE::Mass::FPhaseCoordinator& Coordinator = PhaseManager->GetPhaseCoordinator();
	const UE::Mass::FPhaseHandle PrePhysicsHandle = Coordinator.GetPhaseHandle(EMassProcessingPhase::PrePhysics);

	Coordinator.GetOnPhaseStart(PrePhysicsHandle).AddLambda([&PrePhysicsStartCount](const float)
		{
			++PrePhysicsStartCount;
		});
	Coordinator.GetOnPhaseEnd(PrePhysicsHandle).AddLambda([this, &GateDeferredEvent, &bKicked](const float DeltaSeconds)
		{
			if (bKicked)
			{
				return;
			}
			bKicked = true;
			UE::Mass::FPhaseCoordinator& LocalCoordinator = PhaseManager->GetPhaseCoordinator();
			GateDeferredEvent = FGraphEvent::CreateGraphEvent();
			LocalCoordinator.ExecutePhase(LocalCoordinator.GetPhaseHandle(EMassProcessingPhase::PrePhysics)
				, DeltaSeconds, GateDeferredEvent, ENamedThreads::GameThread_Local);
			GateDeferredEvent->DispatchSubsequents();
			// the default-argument flavour: this one has to resolve to the driver's queue on its own
			LocalCoordinator.ExecutePhaseDeferred(LocalCoordinator.GetPhaseHandle(EMassProcessingPhase::PrePhysics));
		});

	{
		// the gate logs a production Warning for the first deferral it makes, which is this test's PASS path
		FExpectMassWarnings ExpectedDeferralWarning;

		FGraphEventRef LocalQueueCompletionEvent;
		for (int32 PhaseIndex = 0; PhaseIndex < int32(EMassProcessingPhase::MAX); ++PhaseIndex)
		{
			const FGraphEventArray Prerequisites = { LocalQueueCompletionEvent };
			LocalQueueCompletionEvent = TGraphTask<FMassLLTPhaseTickTask>::CreateTask(&Prerequisites)
				.ConstructAndDispatchWhenReady(PhaseManager.ToSharedRef(), EMassProcessingPhase(PhaseIndex), DeltaTime
					, ENamedThreads::GameThread_Local);
		}

		// pumping ONLY the local queue is the point: the deferral this test causes has to resolve without anything
		// servicing the main game-thread queue
		if (LocalQueueCompletionEvent.IsValid())
		{
			FTaskGraphInterface::Get().ProcessUntilTasksComplete({ LocalQueueCompletionEvent }, ENamedThreads::GameThread_Local);
		}
		FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread_Local);
	}

	INFO("The phase is expected to have executed from the tick plus once per same-phase request kind");
	CHECK(PrePhysicsStartCount == 3);
	INFO("The deferred call's completion event is expected to have resolved from the local queue alone");
	CHECK((GateDeferredEvent.IsValid() && GateDeferredEvent->IsComplete()));

	// hygiene: if a regression parked the follow-up on the main queue, run it now rather than leaking it into the next test
	FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
}

/**
 * The driver-queue stamp must learn only from calls that actually execute a phase. Under a local-queue driver, a
 * gate-deferred mid-phase ExecutePhase naming the main queue (the interloper) must not re-point the learned driver
 * queue - a default-argument ExecutePhaseDeferred made in the same phase has to keep resolving to the local queue
 * the driver pumps. With the stamp above the gate the interloper re-points the queue, the fire-and-forget
 * follow-up lands where nothing pumps, and the local-pump execution count falls short - a failure, not a hang,
 * since the wait is on the phase-task chain. The interloper's own follow-up lands on the main queue by explicit
 * request and only runs at the hygiene pump.
 */
TEST_CASE_METHOD(FMassLLTProcessingPhasesFixture, "Mass::ProcessingPhases::LocalQueueDriverStamp", "[Mass][ProcessingPhases]")
{
	// Forced on rather than skipped-when-off, so the coverage does not depend on the environment.
	FScopedBoolCVar ForcedProcessingQueue(TEXT("mass.UseProcessingQueue"), true);

	InitializePhaseManager();
	PhaseManager->SetBlockMainThreadDuringProcessing(true);

	FGraphEventRef InterloperEvent;
	int32 PrePhysicsStartCount = 0;
	bool bKicked = false;

	UE::Mass::FPhaseCoordinator& Coordinator = PhaseManager->GetPhaseCoordinator();
	const UE::Mass::FPhaseHandle PrePhysicsHandle = Coordinator.GetPhaseHandle(EMassProcessingPhase::PrePhysics);

	Coordinator.GetOnPhaseStart(PrePhysicsHandle).AddLambda([&PrePhysicsStartCount](const float)
		{
			++PrePhysicsStartCount;
		});
	Coordinator.GetOnPhaseEnd(PrePhysicsHandle).AddLambda([this, &InterloperEvent, &bKicked](const float DeltaSeconds)
		{
			if (bKicked)
			{
				return;
			}
			bKicked = true;
			UE::Mass::FPhaseCoordinator& LocalCoordinator = PhaseManager->GetPhaseCoordinator();
			const UE::Mass::FPhaseHandle Handle = LocalCoordinator.GetPhaseHandle(EMassProcessingPhase::PrePhysics);

			// the interloper: gate-deferred, naming the main queue - its thread must not get learned
			InterloperEvent = FGraphEvent::CreateGraphEvent();
			LocalCoordinator.ExecutePhase(Handle, DeltaSeconds, InterloperEvent, ENamedThreads::GameThread);
			InterloperEvent->DispatchSubsequents();

			// the probe: the default argument means "the driver's queue", which has to still be the local one the driver pumps
			LocalCoordinator.ExecutePhaseDeferred(Handle);
		});

	{
		// the gate logs a production Warning for the first deferral it makes, which is this test's PASS path
		FExpectMassWarnings ExpectedDeferralWarning;

		FGraphEventRef LocalQueueCompletionEvent;
		for (int32 PhaseIndex = 0; PhaseIndex < int32(EMassProcessingPhase::MAX); ++PhaseIndex)
		{
			const FGraphEventArray Prerequisites = { LocalQueueCompletionEvent };
			LocalQueueCompletionEvent = TGraphTask<FMassLLTPhaseTickTask>::CreateTask(&Prerequisites)
				.ConstructAndDispatchWhenReady(PhaseManager.ToSharedRef(), EMassProcessingPhase(PhaseIndex), DeltaTime
					, ENamedThreads::GameThread_Local);
		}

		if (LocalQueueCompletionEvent.IsValid())
		{
			FTaskGraphInterface::Get().ProcessUntilTasksComplete({ LocalQueueCompletionEvent }, ENamedThreads::GameThread_Local);
		}
		FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread_Local);
	}
	const int32 CountAfterLocalPump = PrePhysicsStartCount;

	// tick execution plus the probe's follow-up; the interloper's follow-up sits on the main queue
	INFO("The default-argument request is expected to have resolved to the driver's local queue despite the interloper");
	CHECK(CountAfterLocalPump == 2);

	// hygiene plus completing the picture: the interloper asked for the main queue, so its follow-up runs exactly there
	FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
	INFO("The interloper's follow-up is expected to have run from the main queue");
	CHECK(PrePhysicsStartCount == 3);
	INFO("The interloper's completion event is expected to have resolved once its queue was pumped");
	CHECK((InterloperEvent.IsValid() && InterloperEvent->IsComplete()));
}

/**
 * The chain bound: a phase that re-requests itself through ExecutePhase on every one of its own executions may
 * only advance at driver-reached boundaries - requests made during a followed-up or drained execution wait for the
 * next boundary the driver itself reaches. Without that (the follow-up execution escaping the drain guard), each
 * follow-up's own boundary would drain the next request immediately and the whole budget would burn in one chain;
 * the execution-count ceiling is what pins the difference. The request budget also bounds the failure mode, so a
 * regression fails on the count instead of wedging the run.
 */
TEST_CASE_METHOD(FMassLLTProcessingPhasesFixture, "Mass::ProcessingPhases::SamePhaseChainBound", "[Mass][ProcessingPhases]")
{
	PhasesConfig[int32(EMassProcessingPhase::PrePhysics)].ProcessorCDOs.Add(GetMutableDefault<UMassLLTStaticCounterProcessor>());
	InitializePhaseManager();

	TArray<FGraphEventRef> RequestEvents;
	int32 PrePhysicsStartCount = 0;
	int32 RemainingRequests = 100;

	UE::Mass::FPhaseCoordinator& Coordinator = PhaseManager->GetPhaseCoordinator();
	const UE::Mass::FPhaseHandle PrePhysicsHandle = Coordinator.GetPhaseHandle(EMassProcessingPhase::PrePhysics);

	Coordinator.GetOnPhaseStart(PrePhysicsHandle).AddLambda([&PrePhysicsStartCount](const float)
		{
			++PrePhysicsStartCount;
		});
	Coordinator.GetOnPhaseEnd(PrePhysicsHandle).AddLambda([this, &RequestEvents, &RemainingRequests](const float DeltaSeconds)
		{
			// re-request from EVERY execution's end (tick-driven, drained, and followed-up alike) while the budget lasts;
			// the last tick makes no requests so every pending one resolves in-run
			if (RemainingRequests > 0 && TickIndex <= 1)
			{
				--RemainingRequests;
				UE::Mass::FPhaseCoordinator& LocalCoordinator = PhaseManager->GetPhaseCoordinator();
				const FGraphEventRef RequestEvent = FGraphEvent::CreateGraphEvent();
				LocalCoordinator.ExecutePhase(LocalCoordinator.GetPhaseHandle(EMassProcessingPhase::PrePhysics)
					, DeltaSeconds, RequestEvent, ENamedThreads::GameThread);
				RequestEvent->DispatchSubsequents();
				RequestEvents.Add(RequestEvent);
			}
		});

	{
		// the gate logs a production Warning for the first deferral it makes, which is this test's PASS path
		FExpectMassWarnings ExpectedDeferralWarning;

		for (int32 Index = 0; Index <= 2; ++Index)
		{
			Tick();
			FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
		}
		WaitForCompletion();
		FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
	}

	// the chain has to advance at all...
	INFO("The self-chaining phase is expected to have executed several extra times");
	CHECK(PrePhysicsStartCount >= TickIndex + 1 + 3);
	// ...but only by one execution per pending request per driver-reached boundary: three ticks of six boundaries each cannot legitimately reach
	// even half the request budget, while a chain advancing at its own boundaries burns the whole budget within the first tick
	INFO("The self-chain is expected to advance only at driver-reached boundaries");
	CHECK(PrePhysicsStartCount <= 40);

	bool bAllRequestEventsResolved = RequestEvents.Num() > 0;
	for (const FGraphEventRef& RequestEvent : RequestEvents)
	{
		bAllRequestEventsResolved = bAllRequestEventsResolved && RequestEvent->IsComplete();
	}
	INFO("Every chained request's completion event is expected to have resolved");
	CHECK(bAllRequestEventsResolved);
}

/**
 * A blocking execution (the processing queue on with EBlockMainThread::Yes, which is also the shape of every drained or followed-up request)
 * runs the phase to completion inside the ExecutePhase call, and the coordinator promises the caller's completion event covers the phase's work.
 * That promise is only worth anything if the event is resolvable the moment the call returns:
 * a waiter that checks it right after (a chained request's signal, a same-tick test verification) must not need a worker thread to run first.
 * Driven directly from the game thread rather than through the tick-task fixture, so nothing but the call itself can resolve the event.
 */
TEST_CASE_METHOD(FMassLLTProcessingPhasesFixture, "Mass::ProcessingPhases::BlockingExecutionCompletesEventInline", "[Mass][ProcessingPhases]")
{
	FScopedBoolCVar ForcedProcessingQueue(TEXT("mass.UseProcessingQueue"), true);
	FScopedBoolCVar ForcedFullyParallel(TEXT("mass.FullyParallel"), true);

	// enough repetitions that a worker winning the sub-microsecond race on most of them still leaves the leak visible
	constexpr int32 NumExecutions = 256;
	int32 NumIncompleteOnReturn = 0;
	int32 PrePhysicsEndCount = 0;

	// a processor keeps the execution on the real processing-queue path rather than the empty-phase shortcut
	PhasesConfig[int32(EMassProcessingPhase::PrePhysics)].ProcessorCDOs.Add(GetMutableDefault<UMassLLTStaticCounterProcessor>());
	InitializePhaseManager();
	PhaseManager->SetBlockMainThreadDuringProcessing(true);

	UE::Mass::FPhaseCoordinator& Coordinator = PhaseManager->GetPhaseCoordinator();
	const UE::Mass::FPhaseHandle PrePhysicsHandle = Coordinator.GetPhaseHandle(EMassProcessingPhase::PrePhysics);
	Coordinator.GetOnPhaseEnd(PrePhysicsHandle).AddLambda([&PrePhysicsEndCount](const float)
		{
			++PrePhysicsEndCount;
		});

	for (int32 ExecutionIndex = 0; ExecutionIndex < NumExecutions; ++ExecutionIndex)
	{
		const FGraphEventRef ExecutionEvent = FGraphEvent::CreateGraphEvent();
		Coordinator.ExecutePhase(PrePhysicsHandle, DeltaTime, ExecutionEvent, ENamedThreads::GameThread);
		// a task event closes synchronously here unless the call above chained something still pending into it
		ExecutionEvent->DispatchSubsequents();
		if (ExecutionEvent->IsComplete() == false)
		{
			++NumIncompleteOnReturn;
			// hygiene: never leave the event dangling into the next execution or the next test
			FTaskGraphInterface::Get().WaitUntilTaskCompletes(ExecutionEvent);
		}
	}

	INFO("Every blocking execution is expected to have run the phase to completion within the call");
	CHECK(PrePhysicsEndCount == NumExecutions);
	INFO("A blocking execution's completion event is expected to be complete when ExecutePhase returns");
	CHECK(NumIncompleteOnReturn == 0);
}

/**
 * ExecutePhaseDeferred is documented callable from any thread; every other call site in this suite is a
 * game-thread phase delegate. This one requests from a worker task, then drives the canonical phases and expects
 * the request to execute at the first boundary.
 */
TEST_CASE_METHOD(FMassLLTProcessingPhasesFixture, "Mass::ProcessingPhases::CustomPhaseWorkerThreadRequest", "[Mass][ProcessingPhases]")
{
	InitializePhaseManager();
	UMassLLTStaticCounterProcessor::StaticCounter = 0;

	UE::Mass::FPhaseCoordinator& Coordinator = PhaseManager->GetPhaseCoordinator();
	UE::Mass::FPhaseDescriptor CustomPhase;
	CustomPhase.Name = TEXT("LLTWorkerRequestedPhase");
	CustomPhase.SeedProcessors.Add(GetMutableDefault<UMassLLTStaticCounterProcessor>());
	const UE::Mass::FPhaseHandle CustomPhaseHandle = Coordinator.RegisterPhase(CustomPhase);
	REQUIRE(CustomPhaseHandle.IsValid());

	for (int32 Index = 0; Index <= 2; ++Index)
	{
		// the request is made off the game thread and has to be in the queue before the phases run
		const FGraphEventRef RequestEvent = FFunctionGraphTask::CreateAndDispatchWhenReady([this, CustomPhaseHandle]()
			{
				PhaseManager->GetPhaseCoordinator().ExecutePhaseDeferred(CustomPhaseHandle);
			}, TStatId(), nullptr, ENamedThreads::AnyThread);
		FTaskGraphInterface::Get().WaitUntilTaskCompletes(RequestEvent);

		Tick();
	}
	WaitForCompletion();

	INFO("A worker-thread request is expected to execute at the next boundary, once per request");
	CHECK(UMassLLTStaticCounterProcessor::StaticCounter == TickIndex + 1);
}

/**
 * The name-overrides-enum rule in one place.
 * GetResolvedProcessingPhase maps a declared well-known name to its enum value (regardless of the configured ProcessingPhase)
 * and any other name to MAX.
 * AppendDeclaredProcessors matches on the declared name gated by the auto-register flag, deduplicating against seeds already present.
 */
TEST_CASE("Mass::ProcessingPhases::DeclaredPhaseResolution", "[Mass][ProcessingPhases]")
{
	UMassLLTProcessor_A* Processor = NewObject<UMassLLTProcessor_A>(GetTransientPackageAsObject());

	INFO("With no declared name the configured enum is expected to resolve as-is");
	CHECK(Processor->GetResolvedProcessingPhase() == EMassProcessingPhase::PrePhysics);

	Processor->SetProcessingPhaseName(TEXT("DuringPhysics"));
	INFO("A declared well-known name is expected to override the configured enum");
	CHECK(Processor->GetResolvedProcessingPhase() == EMassProcessingPhase::DuringPhysics);

	Processor->SetProcessingPhaseName(TEXT("LLTOnlyCustomPhase"));
	INFO("A declared name that is not a well-known phase is expected to resolve to MAX");
	CHECK(Processor->GetResolvedProcessingPhase() == EMassProcessingPhase::MAX);

	Processor->SetProcessingPhaseName(TEXT("MAX"));
	INFO("The MAX sentinel's own entry name is expected to resolve to MAX, not to a phase");
	CHECK(Processor->GetResolvedProcessingPhase() == EMassProcessingPhase::MAX);

	Processor->SetProcessingPhaseName(TEXT("LLTOnlyCustomPhase"));
	const TArray<TObjectPtr<UMassProcessor>> CandidateCDOs = { Processor, nullptr };

	UE::Mass::FPhaseDescriptor Descriptor;
	Descriptor.Name = TEXT("LLTOnlyCustomPhase");
	UE::Mass::Settings::AppendDeclaredProcessors(CandidateCDOs, Descriptor);
	INFO("A non-auto-registering processor is expected to be left out of declared membership");
	CHECK(Descriptor.SeedProcessors.Num() == 0);

	Processor->SetAutoRegisterForTests(true);
	UE::Mass::Settings::AppendDeclaredProcessors(CandidateCDOs, Descriptor);
	INFO("An auto-registering processor declaring the descriptor's name is expected to get appended");
	CHECK(Descriptor.SeedProcessors.Num() == 1);

	UE::Mass::Settings::AppendDeclaredProcessors(CandidateCDOs, Descriptor);
	INFO("Re-resolving against the same candidates is expected to not duplicate the seed");
	CHECK(Descriptor.SeedProcessors.Num() == 1);

	UE::Mass::FPhaseDescriptor OtherDescriptor;
	OtherDescriptor.Name = TEXT("SomeOtherPhase");
	UE::Mass::Settings::AppendDeclaredProcessors(CandidateCDOs, OtherDescriptor);
	INFO("A descriptor whose name nothing declares is expected to stay seedless");
	CHECK(OtherDescriptor.SeedProcessors.Num() == 0);
}

/**
 * Declarative membership end to end:
 * a CDO declaring a phase name (via the settings' processor list) joins the phase at RegisterDeclaredPhase without being named in the descriptor,
 * and a later Initialize re-resolves the membership.
 * After the declaration is withdrawn, the re-resolved phase runs empty, matching the settings-change cadence base phases get.
 * Disabled: RegisterDeclaredPhase resolves through the settings' processor list,
 * which UMassEntitySettings builds only after FCoreDelegates::OnPostEngineInit.
 * This harness never broadcasts it, so AppendDeclaredProcessors ensures and appends nothing.
 * System.Mass.ProcessingPhases.DeclaredMembershipRegistration in MassEntityTestSuite covers it.
 */
DISABLED_TEST_CASE_METHOD(FMassLLTProcessingPhasesFixture, "Mass::ProcessingPhases::DeclaredMembershipRegistration", "[Mass][ProcessingPhases]")
{
	static constexpr const TCHAR* DeclaredPhaseName = TEXT("LLTDeclaredCounterPhase");

	InitializePhaseManager();
	UMassLLTStaticCounterProcessor::StaticCounter = 0;

	// route the counter CDO through the settings' processor list, the same table production processors are swept into
	// SetShouldAutoRegisterWithGlobalList would persist the flag to DefaultMass.ini in editor builds
	UMassLLTStaticCounterProcessor* CounterCDO = GetMutableDefault<UMassLLTStaticCounterProcessor>();
	CounterCDO->SetProcessingPhaseName(DeclaredPhaseName);
	CounterCDO->SetAutoRegisterForTests(true);
	TArray<TObjectPtr<UMassProcessor>>& SettingsCDOs = GetMutableDefault<UMassEntitySettings>()->ProcessorCDOs;
	const bool bAddedCounterCDOToSettings = (SettingsCDOs.Contains(CounterCDO) == false);
	SettingsCDOs.AddUnique(CounterCDO);
	ON_SCOPE_EXIT
	{
		CounterCDO->SetProcessingPhaseName(FName());
		CounterCDO->SetAutoRegisterForTests(false);
		if (bAddedCounterCDOToSettings)
		{
			GetMutableDefault<UMassEntitySettings>()->ProcessorCDOs.Remove(CounterCDO);
		}
	};

	UE::Mass::FPhaseDescriptor Descriptor;
	Descriptor.Name = DeclaredPhaseName;
	const UE::Mass::FPhaseHandle DeclaredPhaseHandle = PhaseManager->RegisterDeclaredPhase(Descriptor);
	INFO("Registering a declared phase is expected to succeed");
	REQUIRE(DeclaredPhaseHandle.IsValid());

	bool bHandleSurvivedReinitialize = false;
	int32 CounterAfterFirstFrame = -1;
	for (int32 Index = 0; Index <= 2; ++Index)
	{
		if (TickIndex == 0)
		{
			// between executions: withdraw the declaration and reinitialize - the re-resolution has to leave the phase registered but seedless
			WaitForCompletion();
			CounterAfterFirstFrame = UMassLLTStaticCounterProcessor::StaticCounter;
			CounterCDO->SetAutoRegisterForTests(false);
			PhaseManager->Initialize(*GetTransientPackageAsObject(), PhasesConfig);
			bHandleSurvivedReinitialize = (PhaseManager->GetPhaseCoordinator().FindPhaseByName(DeclaredPhaseName) == DeclaredPhaseHandle);
		}
		Tick();
		const FGraphEventArray Prerequisites = { CompletionEvent };
		CompletionEvent = TGraphTask<FCustomPhaseTickTask>::CreateTask(&Prerequisites)
			.ConstructAndDispatchWhenReady(PhaseManager.ToSharedRef(), DeclaredPhaseHandle, DeltaTime);
	}
	WaitForCompletion();

	INFO("The declared CDO is expected to have run with the phase's first frame despite not being named in the descriptor");
	CHECK(CounterAfterFirstFrame == 1);
	INFO("The declared phase's handle is expected to survive reinitialization");
	CHECK(bHandleSurvivedReinitialize);
	INFO("After the declaration got withdrawn and the manager reinitialized, the phase is expected to have run empty");
	CHECK(UMassLLTStaticCounterProcessor::StaticCounter == 1);
}

/**
 * The manager's dynamic path applies the name-overrides-enum rule:
 * a processor declaring a registered custom phase's name lands there and not in its configured (class-default) ProcessingPhase,
 * and a declaration nothing registered is a diagnosed no-op rather than a silent fallback to the enum.
 */
TEST_CASE_METHOD(FMassLLTProcessingPhasesFixture, "Mass::ProcessingPhases::DeclaredDynamicProcessorRouting", "[Mass][ProcessingPhases]")
{
	InitializePhaseManager();

	UE::Mass::FPhaseDescriptor Descriptor;
	Descriptor.Name = TEXT("LLTDeclaredRoutingPhase");
	const UE::Mass::FPhaseHandle CustomPhaseHandle = PhaseManager->GetPhaseCoordinator().RegisterPhase(Descriptor);
	INFO("Registering the routing test's custom phase is expected to succeed");
	REQUIRE(CustomPhaseHandle.IsValid());

	int32 DeclaredRunCount = 0;
	TStrongObjectPtr<UMassLLTProcessor_A> DeclaredProcessor(NewObject<UMassLLTProcessor_A>(GetTransientPackageAsObject()));
	DeclaredProcessor->ExecutionFunction = [&DeclaredRunCount](FMassEntityManager&, FMassExecutionContext&)
	{
		++DeclaredRunCount;
	};
	// ProcessingPhase stays at its class default (PrePhysics) on purpose - the declared name has to win
	DeclaredProcessor->SetProcessingPhaseName(Descriptor.Name);
	const bool bDeclaredRegisterAccepted = PhaseManager->RegisterDynamicProcessor(*DeclaredProcessor);

	TStrongObjectPtr<UMassLLTProcessor_B> UnresolvableProcessor(NewObject<UMassLLTProcessor_B>(GetTransientPackageAsObject()));
	UnresolvableProcessor->ExecutionFunction = [&DeclaredRunCount](FMassEntityManager&, FMassExecutionContext&)
	{
		++DeclaredRunCount;
	};
	UnresolvableProcessor->SetProcessingPhaseName(TEXT("LLTLateRegisteredPhase"));
	bool bUnresolvableRegisterRejected = false;
	{
		// the unresolved declaration logs a production Warning, which is this step's PASS path
		FExpectMassWarnings ExpectedUnresolvedWarning;
		bUnresolvableRegisterRejected = (PhaseManager->RegisterDynamicProcessor(*UnresolvableProcessor) == false);
	}

	for (int32 Index = 0; Index <= 2; ++Index)
	{
		if (TickIndex == 1)
		{
			// between frames, the two unregister asymmetries:
			// the declared processor's name is changed to something unregistered before its unregister (the record carries the removal),
			// and the rejected processor's name is registered before its unregister,
			// which finds no record and so is a warning-logged no-op rather than a forward into the coordinator's checkf
			WaitForCompletion();
			DeclaredProcessor->SetProcessingPhaseName(TEXT("LLTRenamedAwayPhase"));
			PhaseManager->UnregisterDynamicProcessor(*DeclaredProcessor);

			UE::Mass::FPhaseDescriptor LateDescriptor;
			LateDescriptor.Name = TEXT("LLTLateRegisteredPhase");
			PhaseManager->GetPhaseCoordinator().RegisterPhase(LateDescriptor);
			{
				FExpectMassWarnings ExpectedNoRegistrationWarning;
				PhaseManager->UnregisterDynamicProcessor(*UnresolvableProcessor);
			}
		}
		Tick();
		// canonical phases run every frame, the custom phase on frames 1 and 2
		// a processor misrouted to PrePhysics would overshoot the expected count, and one surviving its unregister would too
		if (TickIndex >= 1)
		{
			const FGraphEventArray Prerequisites = { CompletionEvent };
			CompletionEvent = TGraphTask<FCustomPhaseTickTask>::CreateTask(&Prerequisites)
				.ConstructAndDispatchWhenReady(PhaseManager.ToSharedRef(), CustomPhaseHandle, DeltaTime);
		}
	}
	WaitForCompletion();

	INFO("Registering the name-declaring processor is expected to report acceptance");
	CHECK(bDeclaredRegisterAccepted);
	INFO("Registering a processor declaring an unregistered phase is expected to report rejection");
	CHECK(bUnresolvableRegisterRejected);
	INFO("The name-declaring processor is expected to have run with the custom phase only - once, not once per canonical frame");
	CHECK(DeclaredRunCount == 1);
}

/**
 * SetPhaseSeedProcessors replaces an appended phase's seeds wholesale between executions:
 * a seedless phase picks up a seed and runs it, a subsequent replacement with an empty set silences it again,
 * and the primitive rejects base phases and invalid handles.
 */
TEST_CASE_METHOD(FMassLLTProcessingPhasesFixture, "Mass::ProcessingPhases::SetPhaseSeedProcessors", "[Mass][ProcessingPhases]")
{
	InitializePhaseManager();
	UMassLLTStaticCounterProcessor::StaticCounter = 0;

	UE::Mass::FPhaseCoordinator& Coordinator = PhaseManager->GetPhaseCoordinator();
	UE::Mass::FPhaseDescriptor Descriptor;
	Descriptor.Name = TEXT("LLTSeedSwapPhase");
	const UE::Mass::FPhaseHandle CustomPhaseHandle = Coordinator.RegisterPhase(Descriptor);
	INFO("Registering the seed-swap test's custom phase is expected to succeed");
	REQUIRE(CustomPhaseHandle.IsValid());

	bool bBasePhaseRejected = false;
	bool bInvalidHandleRejected = false;
	{
		// both rejections are testableEnsureMsgf guards whose failure arm returns false
		// the scope only absorbs the ensures
		FEnsureScope EnsureScope;
		bBasePhaseRejected = (Coordinator.SetPhaseSeedProcessors(Coordinator.GetPhaseHandle(EMassProcessingPhase::PrePhysics), {}) == false);
		bInvalidHandleRejected = (Coordinator.SetPhaseSeedProcessors(UE::Mass::FPhaseHandle(), {}) == false);
	}

	int32 CounterAfterSeedlessFrame = -1;
	int32 CounterAfterSeededFrame = -1;
	for (int32 Index = 0; Index <= 2; ++Index)
	{
		// the seed swaps below have to land between executions
		WaitForCompletion();
		if (TickIndex == 0)
		{
			CounterAfterSeedlessFrame = UMassLLTStaticCounterProcessor::StaticCounter;
			UMassProcessor* CounterCDO = GetMutableDefault<UMassLLTStaticCounterProcessor>();
			Coordinator.SetPhaseSeedProcessors(CustomPhaseHandle, MakeArrayView(&CounterCDO, 1));
		}
		else if (TickIndex == 1)
		{
			CounterAfterSeededFrame = UMassLLTStaticCounterProcessor::StaticCounter;
			Coordinator.SetPhaseSeedProcessors(CustomPhaseHandle, {});
		}
		Tick();
		const FGraphEventArray Prerequisites = { CompletionEvent };
		CompletionEvent = TGraphTask<FCustomPhaseTickTask>::CreateTask(&Prerequisites)
			.ConstructAndDispatchWhenReady(PhaseManager.ToSharedRef(), CustomPhaseHandle, DeltaTime);
	}
	WaitForCompletion();

	INFO("Replacing a base phase's seeds is expected to get rejected");
	CHECK(bBasePhaseRejected);
	INFO("Replacing seeds through an invalid handle is expected to get rejected");
	CHECK(bInvalidHandleRejected);
	INFO("The phase is expected to have run its first frame seedless");
	CHECK(CounterAfterSeedlessFrame == 0);
	INFO("The replacement seed is expected to have run with the following frame");
	CHECK(CounterAfterSeededFrame == 1);
	INFO("Replacing the seeds with an empty set is expected to silence the phase again");
	CHECK(UMassLLTStaticCounterProcessor::StaticCounter == 1);
}

/**
 * The dynamic-processor path applies the same per-world execution-flags filter the seed path gets:
 * a processor whose flags exclude the owner's execution mode never joins the graph (logged, not asserted),
 * and unregistering it afterwards is a quiet no-op instead of the not-found checkf.
 */
TEST_CASE_METHOD(FMassLLTProcessingPhasesFixture, "Mass::ProcessingPhases::DynamicProcessorExecutionFlagsFilter", "[Mass][ProcessingPhases]")
{
	// an owner without a world resolves to EProcessorExecutionFlags::All, which no processor's flags can be excluded from
	// pinning Standalone gives the filter a net mode that excludes server-only processors
	PhaseManager = MakeShareable(new FMassLLTProcessingPhaseManager(EProcessorExecutionFlags::Standalone));
	InitializePhaseManager();

	int32 RunCount = 0;
	TStrongObjectPtr<UMassLLTProcessor_A> ServerOnlyProcessor(NewObject<UMassLLTProcessor_A>(GetTransientPackageAsObject()));
	ServerOnlyProcessor->ExecutionFunction = [&RunCount](FMassEntityManager&, FMassExecutionContext&)
	{
		++RunCount;
	};
	ServerOnlyProcessor->SetExecutionFlags(EProcessorExecutionFlags::Server);

	UE::Mass::FPhaseCoordinator& Coordinator = PhaseManager->GetPhaseCoordinator();
	const UE::Mass::FPhaseHandle PrePhysicsHandle = Coordinator.GetPhaseHandle(EMassProcessingPhase::PrePhysics);
	Coordinator.RegisterDynamicProcessor(*ServerOnlyProcessor, PrePhysicsHandle);

	for (int32 Index = 0; Index <= 2; ++Index)
	{
		if (TickIndex == 0)
		{
			// the filtered registration was applied with the previous frame's first phase
			// the unregister queued here takes the quiet-no-op path when the next frame drains it
			WaitForCompletion();
			Coordinator.UnregisterDynamicProcessor(*ServerOnlyProcessor, PrePhysicsHandle);
		}
		Tick();
	}
	WaitForCompletion();

	INFO("A dynamic processor whose execution flags exclude the owner's execution mode is expected to never run");
	CHECK(RunCount == 0);
	// the run count alone cannot distinguish the registration-time filter from the graph build's own flag gate
	// staying uninitialized is what only the former delivers
	INFO("The filtered processor is expected to have been left uninitialized, not just unscheduled");
	CHECK_FALSE(ServerOnlyProcessor->IsInitialized());
}

/**
 * Concurrency groups, formation and execution: RegisterPhaseGroup merges appended phases into one executable slot.
 * Executing the group's handle runs every member's processors and broadcasts every member's events in member order at the group's start and boundary.
 * Each formation rule rejects with an invalid handle, grouped members refuse ordering edges and standalone execution,
 * and a deferred request naming a member discards quietly.
 */
TEST_CASE_METHOD(FMassLLTProcessingPhasesFixture, "Mass::ProcessingPhases::PhaseGroupFormationAndExecution", "[Mass][ProcessingPhases]")
{
	// pinned so the event-order assertion covers the feature's own path (queue + OnParallelExecutionDone), whatever the ambient CVar state
	FScopedBoolCVar ForcedProcessingQueue(TEXT("mass.UseProcessingQueue"), true);
	FScopedBoolCVar ForcedFullyParallel(TEXT("mass.FullyParallel"), true);

	// canonical phases run empty - only the group under test hosts processors
	InitializePhaseManager();
	UE::Mass::FPhaseCoordinator& Coordinator = PhaseManager->GetPhaseCoordinator();

	int32 RunCountA = 0;
	int32 RunCountB = 0;
	TArray<FName> FirstExecutionEvents;

	TStrongObjectPtr<UMassLLTProcessor_A> ProcessorA(NewObject<UMassLLTProcessor_A>(GetTransientPackageAsObject()));
	ProcessorA->ExecutionFunction = [&RunCountA](FMassEntityManager&, FMassExecutionContext&) { ++RunCountA; };
	TStrongObjectPtr<UMassLLTProcessor_B> ProcessorB(NewObject<UMassLLTProcessor_B>(GetTransientPackageAsObject()));
	ProcessorB->ExecutionFunction = [&RunCountB](FMassEntityManager&, FMassExecutionContext&) { ++RunCountB; };

	// the counting processors register as dynamics: seeds get runtime-copied at graph build, and a copy
	// does not carry the test's ExecutionFunction
	UE::Mass::FPhaseDescriptor DescriptorA;
	DescriptorA.Name = TEXT("LLTGroupMemberA");
	const UE::Mass::FPhaseHandle MemberA = Coordinator.RegisterPhase(DescriptorA);
	Coordinator.RegisterDynamicProcessor(*ProcessorA, MemberA);

	UE::Mass::FPhaseDescriptor DescriptorB;
	DescriptorB.Name = TEXT("LLTGroupMemberB");
	const UE::Mass::FPhaseHandle MemberB = Coordinator.RegisterPhase(DescriptorB);
	Coordinator.RegisterDynamicProcessor(*ProcessorB, MemberB);

	UE::Mass::FPhaseDescriptor LoneDescriptor;
	LoneDescriptor.Name = TEXT("LLTGroupLonePhase");
	const UE::Mass::FPhaseHandle LonePhase = Coordinator.RegisterPhase(LoneDescriptor);

	UE::Mass::FPhaseDescriptor SingleThreadedDescriptor;
	SingleThreadedDescriptor.Name = TEXT("LLTGroupSingleThreaded");
	SingleThreadedDescriptor.bRunInParallelMode = false;
	const UE::Mass::FPhaseHandle SingleThreadedPhase = Coordinator.RegisterPhase(SingleThreadedDescriptor);

	UE::Mass::FPhaseDescriptor ContractualFlushDescriptor;
	ContractualFlushDescriptor.Name = TEXT("LLTGroupContractualFlush");
	ContractualFlushDescriptor.bBoundaryFlushIsContractual = true;
	const UE::Mass::FPhaseHandle ContractualFlushPhase = Coordinator.RegisterPhase(ContractualFlushDescriptor);

	UE::Mass::FPhaseDescriptor CustomHostDescriptor;
	CustomHostDescriptor.Name = TEXT("LLTGroupCustomHost");
	CustomHostDescriptor.GroupClass = UMassCompositeProcessor::StaticClass();
	const UE::Mass::FPhaseHandle CustomHostPhase = Coordinator.RegisterPhase(CustomHostDescriptor);

	// two phases seeding the same exact class, for the cross-member collision rule, never executed
	UE::Mass::FPhaseDescriptor CollidingDescriptor;
	CollidingDescriptor.Name = TEXT("LLTGroupSeedCollision");
	CollidingDescriptor.SeedProcessors.Add(NewObject<UMassLLTProcessor_C>(GetTransientPackageAsObject()));
	const UE::Mass::FPhaseHandle CollidingPhase = Coordinator.RegisterPhase(CollidingDescriptor);
	UE::Mass::FPhaseDescriptor SecondCollidingDescriptor;
	SecondCollidingDescriptor.Name = TEXT("LLTGroupSeedCollisionPeer");
	SecondCollidingDescriptor.SeedProcessors.Add(NewObject<UMassLLTProcessor_C>(GetTransientPackageAsObject()));
	const UE::Mass::FPhaseHandle SecondCollidingPhase = Coordinator.RegisterPhase(SecondCollidingDescriptor);

	Coordinator.GetOnPhaseStart(MemberA).AddLambda([&FirstExecutionEvents](const float) { FirstExecutionEvents.Add(TEXT("A_start")); });
	Coordinator.GetOnPhaseStart(MemberB).AddLambda([&FirstExecutionEvents](const float) { FirstExecutionEvents.Add(TEXT("B_start")); });
	Coordinator.GetOnPhaseEnd(MemberA).AddLambda([&FirstExecutionEvents](const float) { FirstExecutionEvents.Add(TEXT("A_end")); });
	Coordinator.GetOnPhaseEnd(MemberB).AddLambda([&FirstExecutionEvents](const float) { FirstExecutionEvents.Add(TEXT("B_end")); });

	// every rejection below is a testableEnsureMsgf whose failure arm returns false or an invalid handle
	// each must report
	FEnsureTally Rejections({
		TEXT("base phases cannot join groups"),
		TEXT("is registered single-threaded"),
		TEXT("declares its boundary flush contractual"),
		TEXT("registered a custom host class"),
		TEXT("carries ordering edges"),
		TEXT("duplicate member handle"),
		TEXT("already belongs to a group"),
		TEXT("groups cannot nest"),
		TEXT("appears in two members"),
		TEXT("grouped phases carry no ordering edges"),
		TEXT("belongs to a group and executes only through it")
	});
	bool bBasePhaseMemberRejected = false;
	bool bSingleThreadedMemberRejected = false;
	bool bContractualFlushMemberRejected = false;
	bool bCustomHostMemberRejected = false;
	bool bDuplicateMemberRejected = false;
	bool bSeedClassCollisionRejected = false;
	bool bEdgeCarryingMemberRejected = false;
	bool bEdgeSubjectMemberRejected = false;
	{
		FReArmedEnsureScope EnsureScope(Rejections.MakeFilter());
		const UE::Mass::FPhaseHandle BasePhase = Coordinator.GetPhaseHandle(EMassProcessingPhase::PrePhysics);
		bBasePhaseMemberRejected = (Coordinator.RegisterPhaseGroup({ BasePhase }, TEXT("LLTGroupOfBase")).IsValid() == false);
		bSingleThreadedMemberRejected =
			(Coordinator.RegisterPhaseGroup({ SingleThreadedPhase }, TEXT("LLTGroupOfSingleThreaded")).IsValid() == false);
		bContractualFlushMemberRejected =
			(Coordinator.RegisterPhaseGroup({ ContractualFlushPhase }, TEXT("LLTGroupOfContractual")).IsValid() == false);
		bCustomHostMemberRejected =
			(Coordinator.RegisterPhaseGroup({ CustomHostPhase }, TEXT("LLTGroupOfCustomHosts")).IsValid() == false);
		bDuplicateMemberRejected =
			(Coordinator.RegisterPhaseGroup({ MemberA, MemberA }, TEXT("LLTGroupOfDuplicates")).IsValid() == false);
		bSeedClassCollisionRejected =
			(Coordinator.RegisterPhaseGroup({ CollidingPhase, SecondCollidingPhase }, TEXT("LLTGroupOfCollisions")).IsValid() == false);

		// an edge in either direction blocks membership
		// removed after each check so the real formation succeeds
		// MemberA anchors an edge (caught by its own edge lists), MemberB subjects one (caught by the reverse scan over the other slots' lists)
		Coordinator.AddPhaseOrdering(LonePhase, UE::Mass::EPhaseOrdering::After, MemberA);
		bEdgeCarryingMemberRejected = (Coordinator.RegisterPhaseGroup({ MemberA }, TEXT("LLTGroupOfAnchors")).IsValid() == false);
		Coordinator.RemovePhaseOrdering(LonePhase, UE::Mass::EPhaseOrdering::After, MemberA);
		Coordinator.AddPhaseOrdering(MemberB, UE::Mass::EPhaseOrdering::After, LonePhase);
		bEdgeSubjectMemberRejected = (Coordinator.RegisterPhaseGroup({ MemberB }, TEXT("LLTGroupOfSubjects")).IsValid() == false);
		Coordinator.RemovePhaseOrdering(MemberB, UE::Mass::EPhaseOrdering::After, LonePhase);
	}

	const UE::Mass::FPhaseHandle GroupHandle = Coordinator.RegisterPhaseGroup({ MemberA, MemberB }, TEXT("LLTGroup"));
	INFO("Forming a group of two appended phases is expected to succeed");
	REQUIRE(GroupHandle.IsValid());
	const bool bGroupHandleIsGroup = Coordinator.IsGroupHandle(GroupHandle);
	// the group's own event leads the members' at both boundaries: starts precede the graph, ends follow the flush
	Coordinator.GetOnPhaseStart(GroupHandle).AddLambda([&FirstExecutionEvents](const float) { FirstExecutionEvents.Add(TEXT("Group_start")); });
	Coordinator.GetOnPhaseEnd(GroupHandle).AddLambda([&FirstExecutionEvents](const float) { FirstExecutionEvents.Add(TEXT("Group_end")); });

	const bool bOwningGroupQueryable = (Coordinator.GetOwningGroup(MemberA) == GroupHandle)
		&& (Coordinator.GetOwningGroup(LonePhase).IsValid() == false)
		&& (Coordinator.GetOwningGroup(GroupHandle).IsValid() == false);

	bool bDoubleMembershipRejected = false;
	bool bNestedGroupRejected = false;
	bool bGroupedOrderingRejected = false;
	bool bGroupedSubjectOrderingRejected = false;
	{
		FReArmedEnsureScope EnsureScope(Rejections.MakeFilter());
		bDoubleMembershipRejected = (Coordinator.RegisterPhaseGroup({ MemberA }, TEXT("LLTSecondGroup")).IsValid() == false);
		bNestedGroupRejected = (Coordinator.RegisterPhaseGroup({ GroupHandle }, TEXT("LLTGroupOfGroups")).IsValid() == false);
		bGroupedOrderingRejected = (Coordinator.AddPhaseOrdering(LonePhase, UE::Mass::EPhaseOrdering::After, MemberA) == false);
		bGroupedSubjectOrderingRejected = (Coordinator.AddPhaseOrdering(MemberA, UE::Mass::EPhaseOrdering::After, LonePhase) == false);
	}

#if WITH_MASSENTITY_DEBUG
	const int32 QuietDiscardsBefore = Coordinator.DebugGetNumQuietRequestDiscards();
	int32 QuietDiscardsAfter = 0;
#endif
	// discards quietly at the next boundary
	// the standalone rejection below is the loud, direct-call variant
	Coordinator.ExecutePhaseDeferred(MemberA);

	for (int32 Index = 0; Index <= 2; ++Index)
	{
		Tick();
		const FGraphEventArray Prerequisites = { CompletionEvent };
		CompletionEvent = TGraphTask<FCustomPhaseTickTask>::CreateTask(&Prerequisites)
			.ConstructAndDispatchWhenReady(PhaseManager.ToSharedRef(), GroupHandle, DeltaTime);
		if (TickIndex == 1)
		{
			WaitForCompletion();
			// the loud rejection: a member executes only through its group
			FReArmedEnsureScope EnsureScope(Rejections.MakeFilter());
			const FGraphEventRef MemberEvent = FGraphEvent::CreateGraphEvent();
			Coordinator.ExecutePhase(MemberA, DeltaTime, MemberEvent, ENamedThreads::GameThread);
			MemberEvent->DispatchSubsequents();
#if WITH_MASSENTITY_DEBUG
			QuietDiscardsAfter = Coordinator.DebugGetNumQuietRequestDiscards();
#endif
		}
	}
	WaitForCompletion();

	for (const TPair<const TCHAR*, int32>& Rejection : Rejections.GetEntries())
	{
		INFO("Expected to report: " << TCHAR_TO_UTF8(Rejection.Key));
		CHECK(Rejection.Value > 0);
	}
	INFO("The formation's handle is expected to name a group");
	CHECK(bGroupHandleIsGroup);
	INFO("A base phase is expected to get rejected as a member");
	CHECK(bBasePhaseMemberRejected);
	INFO("A single-threaded phase is expected to get rejected as a member");
	CHECK(bSingleThreadedMemberRejected);
	INFO("A phase declaring its boundary flush contractual is expected to get rejected as a member");
	CHECK(bContractualFlushMemberRejected);
	INFO("A phase registered with a custom host class is expected to get rejected as a member");
	CHECK(bCustomHostMemberRejected);
	INFO("GetOwningGroup is expected to answer the member direction and nothing else");
	CHECK(bOwningGroupQueryable);
	INFO("A phase carrying ordering edges is expected to get rejected as a member");
	CHECK(bEdgeCarryingMemberRejected);
	INFO("A phase subjecting an ordering edge is expected to get rejected as a member");
	CHECK(bEdgeSubjectMemberRejected);
	INFO("A duplicated member handle is expected to get rejected");
	CHECK(bDuplicateMemberRejected);
	INFO("A phase already in a group is expected to get rejected by a second formation");
	CHECK(bDoubleMembershipRejected);
	INFO("A group is expected to get rejected as a member of another group");
	CHECK(bNestedGroupRejected);
	INFO("Members seeding the same exact processor class are expected to get rejected");
	CHECK(bSeedClassCollisionRejected);
	INFO("An ordering edge with a grouped anchor is expected to get rejected");
	CHECK(bGroupedOrderingRejected);
	INFO("An ordering edge with a grouped subject is expected to get rejected");
	CHECK(bGroupedSubjectOrderingRejected);
	INFO("Member A's processor is expected to have run once per group execution");
	CHECK(RunCountA == 3);
	INFO("Member B's processor is expected to have run once per group execution");
	CHECK(RunCountB == 3);
	INFO("Each of the three group executions is expected to broadcast the group's and both members' events");
	CHECK(FirstExecutionEvents.Num() == 18);
	if (FirstExecutionEvents.Num() >= 6)
	{
		const FString FirstSix = JoinNames(TConstArrayView<FName>(FirstExecutionEvents.GetData(), 6));
		INFO("Member events are expected in member order, the group's own event leading at both boundaries");
		CHECK(FirstSix == FString(TEXT("Group_start, A_start, B_start, Group_end, A_end, B_end")));
	}
#if WITH_MASSENTITY_DEBUG
	INFO("A deferred request naming a grouped member is expected to discard quietly");
	CHECK(QuietDiscardsAfter == QuietDiscardsBefore + 1);
#endif
}

/**
 * Concurrency groups, membership lifecycle: a dynamic processor registered with a member executes through the group's graph.
 * A member removed from the group returns to standalone execution with a fresh graph while the group keeps running the rest.
 * AddPhaseToGroup routes the rejoined member back through the group's graph.
 * Dissolving the group tombstones its slot and frees every member.
 */
TEST_CASE_METHOD(FMassLLTProcessingPhasesFixture, "Mass::ProcessingPhases::PhaseGroupMembershipLifecycle", "[Mass][ProcessingPhases]")
{
	// pinned for the same reason as the formation test: the covered execution branch must not depend on ambient CVar state
	FScopedBoolCVar ForcedProcessingQueue(TEXT("mass.UseProcessingQueue"), true);
	FScopedBoolCVar ForcedFullyParallel(TEXT("mass.FullyParallel"), true);

	InitializePhaseManager();
	UE::Mass::FPhaseCoordinator& Coordinator = PhaseManager->GetPhaseCoordinator();

	int32 RunCountA = 0;
	int32 RunCountB = 0;
	int32 DynamicRunCount = 0;

	TStrongObjectPtr<UMassLLTProcessor_A> ProcessorA(NewObject<UMassLLTProcessor_A>(GetTransientPackageAsObject()));
	ProcessorA->ExecutionFunction = [&RunCountA](FMassEntityManager&, FMassExecutionContext&) { ++RunCountA; };
	TStrongObjectPtr<UMassLLTProcessor_B> ProcessorB(NewObject<UMassLLTProcessor_B>(GetTransientPackageAsObject()));
	ProcessorB->ExecutionFunction = [&RunCountB](FMassEntityManager&, FMassExecutionContext&) { ++RunCountB; };

	// dynamics rather than seeds: a seed's runtime copy would not carry the test's ExecutionFunction
	UE::Mass::FPhaseDescriptor DescriptorA;
	DescriptorA.Name = TEXT("LLTLifecycleMemberA");
	const UE::Mass::FPhaseHandle MemberA = Coordinator.RegisterPhase(DescriptorA);
	Coordinator.RegisterDynamicProcessor(*ProcessorA, MemberA);

	UE::Mass::FPhaseDescriptor DescriptorB;
	DescriptorB.Name = TEXT("LLTLifecycleMemberB");
	const UE::Mass::FPhaseHandle MemberB = Coordinator.RegisterPhase(DescriptorB);
	Coordinator.RegisterDynamicProcessor(*ProcessorB, MemberB);

	const UE::Mass::FPhaseHandle GroupHandle = Coordinator.RegisterPhaseGroup({ MemberA, MemberB }, TEXT("LLTLifecycleGroup"));
	INFO("Forming the lifecycle group is expected to succeed");
	REQUIRE(GroupHandle.IsValid());
	UMassLLTStaticCounterProcessor::StaticCounter = 0;

	// registered with the member, has to execute through the group's graph
	TStrongObjectPtr<UMassLLTProcessor_C> DynamicProcessor(NewObject<UMassLLTProcessor_C>(GetTransientPackageAsObject()));
	DynamicProcessor->ExecutionFunction = [&DynamicRunCount](FMassEntityManager&, FMassExecutionContext&) { ++DynamicRunCount; };
	Coordinator.RegisterDynamicProcessor(*DynamicProcessor, MemberA);

	int32 RunCountBWhenRemoved = 0;
	int32 RunCountBAtRejoin = 0;
	bool bMemberRemoved = false;
	bool bMemberRejoined = false;
	bool bDoubleJoinRejected = false;
	bool bGroupDissolved = false;
	bool bGroupHandleDeadAfterDissolve = false;
	bool bMemberListReflectsRejoin = false;
	bool bFreedMemberAcceptsOrdering = false;

	auto DispatchPhase = [this](const UE::Mass::FPhaseHandle Phase)
		{
			const FGraphEventArray Prerequisites = { CompletionEvent };
			CompletionEvent = TGraphTask<FCustomPhaseTickTask>::CreateTask(&Prerequisites)
				.ConstructAndDispatchWhenReady(PhaseManager.ToSharedRef(), Phase, DeltaTime);
		};

	for (int32 Index = 0; Index <= 4; ++Index)
	{
		Tick();
		if (TickIndex == 1)
		{
			WaitForCompletion();
			bMemberRemoved = Coordinator.RemovePhaseFromGroup(GroupHandle, MemberB);
			RunCountBWhenRemoved = RunCountB;
			// replacing a grouped member's seeds has to reach the group's graph - the one that executes them
			Coordinator.SetPhaseSeedProcessors(MemberA, { NewObject<UMassLLTStaticCounterProcessor>(GetTransientPackageAsObject()) });
		}
		if (TickIndex == 2)
		{
			WaitForCompletion();
			RunCountBAtRejoin = RunCountB;
			bMemberRejoined = Coordinator.AddPhaseToGroup(GroupHandle, MemberB);
			// a testableEnsureMsgf whose failure arm returns false
			// the scope only absorbs the ensure
			FEnsureScope EnsureScope;
			bDoubleJoinRejected = (Coordinator.AddPhaseToGroup(GroupHandle, MemberA) == false);
		}
		if (Coordinator.IsGroupHandle(GroupHandle))
		{
			DispatchPhase(GroupHandle);
		}
		// the freed member drives itself only on the removal frame - it rejoins the group the frame after
		if (TickIndex == 1 && bMemberRemoved)
		{
			DispatchPhase(MemberB);
		}
		if (TickIndex == 3)
		{
			WaitForCompletion();
#if WITH_MASSENTITY_DEBUG
			// pre-dissolve evidence the accessor can actually fail on: both members are back after B's rejoin
			bMemberListReflectsRejoin = (Coordinator.DebugGetGroupMemberIndices(GroupHandle).Num() == 2);
#else
			bMemberListReflectsRejoin = true;
#endif
			bGroupDissolved = Coordinator.UnregisterPhaseGroup(GroupHandle);
			bGroupHandleDeadAfterDissolve = (Coordinator.IsValidHandle(GroupHandle) == false);
			// the only direct evidence a member was freed rather than merely unreachable
			// removed at once so the post-dissolve standalone dispatches below stay unchained
			bFreedMemberAcceptsOrdering = Coordinator.AddPhaseOrdering(MemberB, UE::Mass::EPhaseOrdering::After, MemberA);
			Coordinator.RemovePhaseOrdering(MemberB, UE::Mass::EPhaseOrdering::After, MemberA);
			// both members standalone again - one more execution each
			DispatchPhase(MemberA);
			DispatchPhase(MemberB);
		}
	}
	WaitForCompletion();

	INFO("Removing a member from the group is expected to succeed");
	CHECK(bMemberRemoved);
	INFO("Rejoining the removed member via AddPhaseToGroup is expected to succeed");
	CHECK(bMemberRejoined);
	INFO("AddPhaseToGroup is expected to reject a phase that is already a member");
	CHECK(bDoubleJoinRejected);
	INFO("Dissolving the group is expected to succeed");
	CHECK(bGroupDissolved);
	INFO("The dissolved group's handle is expected to fail validation");
	CHECK(bGroupHandleDeadAfterDissolve);
	INFO("The group is expected to report both members again ahead of the dissolve");
	CHECK(bMemberListReflectsRejoin);
	INFO("A freed member is expected to accept ordering edges again");
	CHECK(bFreedMemberAcceptsOrdering);
	// tick 0 runs the group with A and B
	// tick 1 removes B then runs the group (A only, replaced seed) plus B standalone
	// tick 2 rejoins B and runs the group with both
	// tick 3 runs the group with both once more, then dissolves and runs both members standalone
	INFO("Member A's processor is expected to have run every tick - through the group, then standalone");
	CHECK(RunCountA == 5);
	INFO("Member B's processor is expected to have run every tick - grouped, standalone, regrouped, standalone");
	CHECK(RunCountB == 5);
	INFO("Member B is expected to have run through the group before its removal");
	CHECK(RunCountBWhenRemoved == 1);
	// B's post-rejoin executions have no standalone dispatch to come from, since a grouped member's direct execution is rejected,
	// so the increments past this count are evidence the rejoined member ran through the group
	INFO("Member B is expected to have run twice by the time it rejoins");
	CHECK(RunCountBAtRejoin == 2);
	INFO("The member-registered dynamic processor is expected to have run with every group and post-group member execution");
	CHECK(DynamicRunCount == 5);
	INFO("A grouped member's replaced seed is expected to execute through the group, then standalone after the dissolve");
	CHECK(UMassLLTStaticCounterProcessor::StaticCounter == 4);
}

} // namespace UE::Mass::LLT

UE_ENABLE_OPTIMIZATION_SHIP
