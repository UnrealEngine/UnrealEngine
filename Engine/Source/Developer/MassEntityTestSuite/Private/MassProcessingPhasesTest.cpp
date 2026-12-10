// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AITestsCommon.h"
#include "Async/Async.h"
#include "Async/TaskGraphInterfaces.h"
#include "HAL/IConsoleManager.h"
#include "Mass/EntityManager.h"
#include "MassProcessingPhaseManager.h"
#include "MassEntitySettings.h"
#include "MassEntityTestTypes.h"
#include "Mass/TestableEnsures.h"
#include "Misc/Optional.h"
#include "Engine/World.h"

#define LOCTEXT_NAMESPACE "MassTest"


UE_DISABLE_OPTIMIZATION_SHIP

//----------------------------------------------------------------------//
// FProcessingPhasesTestBase
//----------------------------------------------------------------------//
FProcessingPhasesTestBase::FProcessingPhasesTestBase()
{
	bMakeWorldEntityManagersOwner = true;
}

bool FProcessingPhasesTestBase::SetUp()
{
	if (Super::SetUp())
	{
		PhaseManager = MakeShareable(new UE::Mass::Testing::FMassTestProcessingPhaseManager());

		FMassEntityManagerStorageInitParams InitializationParams;
#if WITH_MASS_CONCURRENT_RESERVE

		InitializationParams.Emplace<FMassEntityManager_InitParams_Concurrent>();
#else
PRAGMA_DISABLE_DEPRECATION_WARNINGS
		InitializationParams.Emplace<FMassEntityManager_InitParams_SingleThreaded>();
PRAGMA_ENABLE_DEPRECATION_WARNINGS
#endif // WITH_MASS_CONCURRENT_RESERVE

		EntityManager->Initialize(InitializationParams);

		if (PopulatePhasesConfig())
		{
			TickIndex = -1;

			World = FAITestHelpers::GetWorld();
			check(World);

			PhaseManager->Initialize(*World, PhasesConfig);

			PhaseManager->Start(EntityManager);

			return true;
		}
	}

	return false;
}

bool FProcessingPhasesTestBase::Update() 
{
	if (CompletionEvent.IsValid())
	{
		CompletionEvent->Wait();
	}

	for (int PhaseIndex = 0; PhaseIndex < (int)EMassProcessingPhase::MAX; ++PhaseIndex)
	{
		const FGraphEventArray Prerequisites = { CompletionEvent };
		CompletionEvent = TGraphTask<UE::Mass::Testing::FMassTestPhaseTickTask>::CreateTask(&Prerequisites)
			.ConstructAndDispatchWhenReady(PhaseManager.ToSharedRef(), EMassProcessingPhase(PhaseIndex), DeltaTime);
	}

	++TickIndex;
	return false;
}

void FProcessingPhasesTestBase::TearDown()
{
	if (CompletionEvent.IsValid())
	{
		CompletionEvent->Wait();
	}

	PhaseManager->Stop();
	PhaseManager = nullptr;
	Super::TearDown();
}

void FProcessingPhasesTestBase::VerifyLatentResults()
{
	// we need to make sure all the phases are done before attempting to test results
	if (CompletionEvent.IsValid())
	{
		CompletionEvent->Wait();
	}
}


//----------------------------------------------------------------------//
// FMassProcessingPhasesTest
//----------------------------------------------------------------------//
namespace FMassProcessingPhasesTest
{

/** this test is here to make sure that the set up that other tests rely on actually works, i.e. the phases are getting ticked at all*/
struct FTestSetupTest : FProcessingPhasesTestBase
{
	using Super = FProcessingPhasesTestBase;

	virtual bool SetUp() override
	{
		if (Super::SetUp())
		{
			UMassTestStaticCounterProcessor::StaticCounter = -1;
			return true;
		}
		return false;
	}

	virtual bool PopulatePhasesConfig() override
	{
		PhasesConfig[0].ProcessorCDOs.Add(GetMutableDefault<UMassTestStaticCounterProcessor>());
		return true;
	}

	virtual bool Update() override
	{
		Super::Update();
		return TickIndex >= 3;
	}

	virtual void VerifyLatentResults() override
	{
		Super::VerifyLatentResults();
		AITEST_EQUAL_LATENT("Expecting the UMassTestStaticCounterProcessor getting ticked as many times as the test ticked", UMassTestStaticCounterProcessor::StaticCounter, TickIndex);
	}
};
IMPLEMENT_AI_LATENT_TEST(FTestSetupTest, "System.Mass.ProcessingPhases.SetupTest");

/**
 * FProcessingPhasesTestBase with SetUp failure reporting: a latent SetUp returning false is retried every
 * frame with no diagnostic until the controller times the test out (FAITestCommand_SetUpTest::Update returns
 * it straight to the latent-command loop), so derived tests implement TrySetUp instead - a failure is
 * recorded, Update turns into a no-op, and VerifyLatentResults reports it as an ordinary assertion.
 */
struct FReportingPhasesTestBase : FProcessingPhasesTestBase
{
	using Super = FProcessingPhasesTestBase;

	bool bSetUpComplete = false;

	/** Emplaced by BeginTestableEnsureScope; a member, not a SetUp local, since rejections under test also fire from Update. */
	TOptional<UE::Mass::Test::FInProgressTestScope> TestableEnsureScope;

	virtual bool TrySetUp()
	{
		return Super::SetUp();
	}

	virtual bool SetUp() override
	{
		bSetUpComplete = TrySetUp();
		return true;
	}

	virtual void VerifyLatentResults() override
	{
		Super::VerifyLatentResults();
		AITEST_TRUE_LATENT("Test setup is expected to succeed", bSetUpComplete);
	}

	/** Callers still add an expected-error pattern per rejection message; the scope only turns the ensures into warnings. */
	void BeginTestableEnsureScope()
	{
		TestableEnsureScope.Emplace();
	}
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

/**
 * Consumers that need the game thread to themselves during processing dispatch their phases to the game thread's
 * local queue and pump only that queue, which relies on the dispatch thread surviving the trip through TriggerPhase.
 * This covers that: with phases on the local queue, a local-queue pump has to run them, and anything else already
 * waiting on that queue runs too.
 */
struct FLocalQueuePhaseDispatchTest : FReportingPhasesTestBase
{
	using Super = FReportingPhasesTestBase;

	bool bLocalQueueTaskRan = false;
	/** Forced on rather than skipped-when-off, so the coverage does not depend on the environment's CVar state. */
	TGuardConsoleVariable<bool> ForcedProcessingQueue{ TEXT("mass.UseProcessingQueue"), true };

	virtual bool TrySetUp() override
	{
		if (Super::TrySetUp())
		{
			// Local-queue dispatch needs both this and mass.UseProcessingQueue. Without blocking, the queue's
			// cleanup task goes to the main queue, which this test never pumps, so the phases never complete.
			PhaseManager->SetBlockMainThreadDuringProcessing(true);
			return true;
		}
		return false;
	}

	virtual bool PopulatePhasesConfig() override
	{
		PhasesConfig[0].ProcessorCDOs.Add(GetMutableDefault<UMassTestStaticCounterProcessor>());
		return true;
	}

	virtual bool Update() override
	{
		if (bSetUpComplete == false)
		{
			return true;
		}

		// Queued ahead of the phase tasks, so pumping the local queue must run it.
		AsyncTask(ENamedThreads::GameThread_Local, [this]()
		{
			bLocalQueueTaskRan = true;
		});

		FGraphEventRef LocalQueueCompletionEvent;
		for (int PhaseIndex = 0; PhaseIndex < (int)EMassProcessingPhase::MAX; ++PhaseIndex)
		{
			const FGraphEventArray Prerequisites = { LocalQueueCompletionEvent };
			LocalQueueCompletionEvent = TGraphTask<UE::Mass::Testing::FMassTestPhaseTickTask>::CreateTask(&Prerequisites)
				.ConstructAndDispatchWhenReady(PhaseManager.ToSharedRef(), EMassProcessingPhase(PhaseIndex), DeltaTime, ENamedThreads::GameThread_Local);
		}

		if (LocalQueueCompletionEvent.IsValid())
		{
			FTaskGraphInterface::Get().ProcessUntilTasksComplete({ LocalQueueCompletionEvent }, ENamedThreads::GameThread_Local);
		}

		// The task above captures this fixture, so make sure it has run before returning rather than leaving it on
		// the shared queue.
		FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread_Local);

		return true;
	}

	virtual void VerifyLatentResults() override
	{
		Super::VerifyLatentResults();
		AITEST_TRUE_LATENT("Pumping the local queue should also run work already waiting on it", bLocalQueueTaskRan);
	}
};
IMPLEMENT_AI_LATENT_TEST(FLocalQueuePhaseDispatchTest, "System.Mass.ProcessingPhases.LocalQueueDispatch");

/** Game-thread task driving a coordinator-registered phase by handle - the handle-keyed sibling of FMassTestPhaseTickTask. */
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

/**
 * Appends a custom phase to a live, initialized phase manager and drives it by handle: the append has to succeed,
 * leave the canonical phases' handles intact, and execute the custom phase's processors; malformed descriptors (duplicate name, no name,
 * cycle markers) have to get rejected with an invalid handle.
 */
struct FCustomPhaseRegistrationTest : FReportingPhasesTestBase
{
	using Super = FReportingPhasesTestBase;

	UE::Mass::FPhaseHandle CustomPhaseHandle;
	bool bCanonicalHandleStable = false;
	bool bFoundByName = false;
	bool bDuplicateNameRejected = false;
	bool bNoneNameRejected = false;
	bool bCycleMarkersRejected = false;
	bool bWellKnownIdentityRejected = false;
	int32 NumPhasesAfterAppend = 0;

	virtual bool PopulatePhasesConfig() override
	{
		// canonical phases run empty - only the appended custom phase hosts a processor
		return true;
	}

	virtual bool TrySetUp() override
	{
		if (Super::TrySetUp() == false)
		{
			return false;
		}
		UMassTestStaticCounterProcessor::StaticCounter = 0;

		UE::Mass::FPhaseCoordinator& Coordinator = PhaseManager->GetPhaseCoordinator();
		const UE::Mass::FPhaseHandle PrePhysicsHandleBefore = Coordinator.GetPhaseHandle(EMassProcessingPhase::PrePhysics);

		UE::Mass::FPhaseDescriptor CustomPhase;
		CustomPhase.Name = TEXT("TestCustomPhase");
		CustomPhase.SeedProcessors.Add(GetMutableDefault<UMassTestStaticCounterProcessor>());
		CustomPhaseHandle = Coordinator.RegisterPhase(CustomPhase);

		NumPhasesAfterAppend = Coordinator.GetNumPhases();
		bCanonicalHandleStable = (PrePhysicsHandleBefore == Coordinator.GetPhaseHandle(EMassProcessingPhase::PrePhysics));
		bFoundByName = (Coordinator.FindPhaseByName(CustomPhase.Name) == CustomPhaseHandle);

		BeginTestableEnsureScope();
		GetTestRunner().AddExpectedError(TEXT("is already registered"), EAutomationExpectedErrorFlags::Contains, -1);
		GetTestRunner().AddExpectedError(TEXT("requires a valid phase name"), EAutomationExpectedErrorFlags::Contains, -1);
		GetTestRunner().AddExpectedError(TEXT("cannot carry cycle markers"), EAutomationExpectedErrorFlags::Contains, -1);
		GetTestRunner().AddExpectedError(TEXT("cannot claim a well-known phase identity"), EAutomationExpectedErrorFlags::Contains, -1);

		UE::Mass::FPhaseDescriptor DuplicateNamePhase;
		DuplicateNamePhase.Name = CustomPhase.Name;
		bDuplicateNameRejected = (Coordinator.RegisterPhase(DuplicateNamePhase).IsValid() == false);

		UE::Mass::FPhaseDescriptor NoneNamePhase;
		bNoneNameRejected = (Coordinator.RegisterPhase(NoneNamePhase).IsValid() == false);

		UE::Mass::FPhaseDescriptor CycleMarkerPhase;
		CycleMarkerPhase.Name = TEXT("TestCycleMarkerPhase");
		CycleMarkerPhase.bIsCycleStart = true;
		bCycleMarkersRejected = (Coordinator.RegisterPhase(CycleMarkerPhase).IsValid() == false);

		UE::Mass::FPhaseDescriptor WellKnownIdentityPhase;
		WellKnownIdentityPhase.Name = TEXT("TestWellKnownIdentityPhase");
		WellKnownIdentityPhase.WellKnownPhase = EMassProcessingPhase::PrePhysics;
		bWellKnownIdentityRejected = (Coordinator.RegisterPhase(WellKnownIdentityPhase).IsValid() == false);

		return true;
	}

	virtual bool Update() override
	{
		if (bSetUpComplete == false)
		{
			return true;
		}
		Super::Update();
		if (CustomPhaseHandle.IsValid())
		{
			const FGraphEventArray Prerequisites = { CompletionEvent };
			CompletionEvent = TGraphTask<FCustomPhaseTickTask>::CreateTask(&Prerequisites)
				.ConstructAndDispatchWhenReady(PhaseManager.ToSharedRef(), CustomPhaseHandle, DeltaTime);
		}
		return TickIndex >= 2;
	}

	virtual void VerifyLatentResults() override
	{
		Super::VerifyLatentResults();
		AITEST_TRUE_LATENT("Appending a custom phase to an initialized coordinator is expected to succeed", CustomPhaseHandle.IsValid());
		AITEST_EQUAL_LATENT("Appending is expected to grow the phase set by one", NumPhasesAfterAppend, int32(EMassProcessingPhase::MAX) + 1);
		AITEST_TRUE_LATENT("Canonical phase handles are expected to survive the append", bCanonicalHandleStable);
		AITEST_TRUE_LATENT("The appended phase is expected to be findable by name", bFoundByName);
		AITEST_TRUE_LATENT("Registering a phase under an already-taken name is expected to get rejected", bDuplicateNameRejected);
		AITEST_TRUE_LATENT("Registering a phase without a name is expected to get rejected", bNoneNameRejected);
		AITEST_TRUE_LATENT("Registering an appended phase with cycle markers is expected to get rejected", bCycleMarkersRejected);
		AITEST_TRUE_LATENT("Registering an appended phase claiming a well-known phase identity is expected to get rejected"
			, bWellKnownIdentityRejected);
		AITEST_EQUAL_LATENT("The custom phase's processor is expected to have run once per custom-phase execution"
			, UMassTestStaticCounterProcessor::StaticCounter, TickIndex + 1);
	}
};
IMPLEMENT_AI_LATENT_TEST(FCustomPhaseRegistrationTest, "System.Mass.ProcessingPhases.CustomPhaseRegistration");

/**
 * Chains a custom phase off a canonical one with ExecutePhaseDeferred: the request made at PrePhysics' end has to execute at that same boundary -
 * after PrePhysics' command flush (deferred commands visible, none pending) and before the next canonical phase starts.
 */
struct FCustomPhaseDeferredExecutionTest : FReportingPhasesTestBase
{
	using Super = FReportingPhasesTestBase;

	UE::Mass::FPhaseHandle CustomPhaseHandle;
	FMassEntityHandle TestEntity;
	TArray<FName> FirstTickSequence;
	bool bSequenceRecorded = false;
	bool bCommandsPendingAtCustomStart = false;
	bool bFragmentVisibleAtCustomStart = false;
	bool bFragmentCommandPushed = false;

	virtual bool PopulatePhasesConfig() override
	{
		return true;
	}

	virtual bool TrySetUp() override
	{
		if (Super::TrySetUp() == false)
		{
			return false;
		}
		UMassTestStaticCounterProcessor::StaticCounter = 0;

		TestEntity = EntityManager->CreateEntity(FloatsArchetype);

		UE::Mass::FPhaseCoordinator& Coordinator = PhaseManager->GetPhaseCoordinator();

		UE::Mass::FPhaseDescriptor CustomPhase;
		CustomPhase.Name = TEXT("TestDeferredPhase");
		CustomPhase.SeedProcessors.Add(GetMutableDefault<UMassTestStaticCounterProcessor>());
		CustomPhaseHandle = Coordinator.RegisterPhase(CustomPhase);
		if (CustomPhaseHandle.IsValid() == false)
		{
			return false;
		}

		const UE::Mass::FPhaseHandle PrePhysicsHandle = Coordinator.GetPhaseHandle(EMassProcessingPhase::PrePhysics);
		const UE::Mass::FPhaseHandle StartPhysicsHandle = Coordinator.GetPhaseHandle(EMassProcessingPhase::StartPhysics);

		Coordinator.GetOnPhaseEnd(PrePhysicsHandle).AddLambda([this](const float)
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
		Coordinator.GetOnPhaseStart(CustomPhaseHandle).AddLambda([this](const float)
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
		Coordinator.GetOnPhaseStart(StartPhysicsHandle).AddLambda([this](const float)
			{
				if (bSequenceRecorded == false)
				{
					FirstTickSequence.Add(TEXT("StartPhysicsStart"));
					bSequenceRecorded = true;
				}
			});

		return true;
	}

	virtual bool Update() override
	{
		if (bSetUpComplete == false)
		{
			return true;
		}
		Super::Update();
		return TickIndex >= 2;
	}

	virtual void VerifyLatentResults() override
	{
		Super::VerifyLatentResults();
		AITEST_EQUAL_LATENT("The deferred phase is expected to have executed once per tick"
			, UMassTestStaticCounterProcessor::StaticCounter, TickIndex + 1);
		AITEST_EQUAL_LATENT("Expecting three recorded phase-boundary events on the first tick", FirstTickSequence.Num(), 3);
		if (FirstTickSequence.Num() == 3)
		{
			AITEST_TRUE_LATENT("The deferred phase is expected to start after the requesting phase's end"
				, FirstTickSequence[0] == FName(TEXT("PrePhysicsEnd")));
			AITEST_TRUE_LATENT("The deferred phase is expected to run at the requesting boundary"
				, FirstTickSequence[1] == FName(TEXT("CustomStart")));
			AITEST_TRUE_LATENT("The next canonical phase is expected to start after the deferred phase"
				, FirstTickSequence[2] == FName(TEXT("StartPhysicsStart")));
		}
		AITEST_FALSE_LATENT("No commands are expected to be pending when the deferred phase starts", bCommandsPendingAtCustomStart);
		AITEST_TRUE_LATENT("Commands deferred by the requesting phase are expected to be visible to the deferred phase"
			, bFragmentVisibleAtCustomStart);
	}
};
IMPLEMENT_AI_LATENT_TEST(FCustomPhaseDeferredExecutionTest, "System.Mass.ProcessingPhases.CustomPhaseDeferredExecution");

/**
 * RegisterPhase called mid-phase (here from a phase-start delegate, with the appending phase still executing) must issue a working phase,
 * the appended phase must be requestable from the very callback that appended it (the request executes at the appending phase's own boundary,
 * running a real first graph build there), and the appending phase's own graph must keep executing across the append.
 */
struct FMidPhaseAppendTest : FReportingPhasesTestBase
{
	using Super = FReportingPhasesTestBase;

	UE::Mass::FPhaseHandle AppendedHandle;
	int32 AppendedPhaseStartCount = 0;
	bool bAppended = false;
	bool bHandleValidAtAppendSite = false;

	virtual bool PopulatePhasesConfig() override
	{
		PhasesConfig[0].ProcessorCDOs.Add(GetMutableDefault<UMassTestStaticCounterProcessor>());
		return true;
	}

	virtual bool TrySetUp() override
	{
		if (Super::TrySetUp() == false)
		{
			return false;
		}
		UMassTestStaticCounterProcessor::StaticCounter = 0;

		UE::Mass::FPhaseCoordinator& Coordinator = PhaseManager->GetPhaseCoordinator();
		const UE::Mass::FPhaseHandle PrePhysicsHandle = Coordinator.GetPhaseHandle(EMassProcessingPhase::PrePhysics);
		Coordinator.GetOnPhaseStart(PrePhysicsHandle).AddLambda([this](const float)
			{
				UE::Mass::FPhaseCoordinator& LocalCoordinator = PhaseManager->GetPhaseCoordinator();
				if (bAppended == false)
				{
					bAppended = true;
					UE::Mass::FPhaseDescriptor AppendedPhase;
					AppendedPhase.Name = TEXT("TestMidPhaseAppendedPhase");
					// a seed processor so the appended phase's first execution runs a real graph build inside the boundary drain
					AppendedPhase.SeedProcessors.Add(GetMutableDefault<UMassTestInitializeHookProcessor>());
					AppendedHandle = LocalCoordinator.RegisterPhase(AppendedPhase);
					bHandleValidAtAppendSite = AppendedHandle.IsValid();
					if (bHandleValidAtAppendSite)
					{
						LocalCoordinator.GetOnPhaseStart(AppendedHandle).AddLambda([this](const float)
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

		return true;
	}

	virtual bool Update() override
	{
		if (bSetUpComplete == false)
		{
			return true;
		}
		Super::Update();
		return TickIndex >= 2;
	}

	virtual void VerifyLatentResults() override
	{
		Super::VerifyLatentResults();
		AITEST_TRUE_LATENT("RegisterPhase is expected to succeed from inside an executing phase", bHandleValidAtAppendSite);
		AITEST_EQUAL_LATENT("The appended phase is expected to have executed once per tick, the appending tick included"
			, AppendedPhaseStartCount, TickIndex + 1);
		AITEST_EQUAL_LATENT("The appending phase's own graph is expected to have kept executing across the append"
			, UMassTestStaticCounterProcessor::StaticCounter, TickIndex + 1);
	}
};
IMPLEMENT_AI_LATENT_TEST(FMidPhaseAppendTest, "System.Mass.ProcessingPhases.MidPhaseAppend");

/**
 * RegisterPhase called from inside a phase graph build - a seeded processor's InitializeInternal, running under
 * FPhaseProcessorConfigurationHelper::Configure - is the harshest append site: the rebuild holds a reference to the appending phase's own build
 * state across the call, and the first append always grows the build-state array. The append must succeed and leave that build intact.
 */
struct FConfigureWindowAppendTest : FReportingPhasesTestBase
{
	using Super = FReportingPhasesTestBase;

	UE::Mass::FPhaseHandle AppendedHandle;
	int32 AppendedPhaseStartCount = 0;
	int32 HookFireCount = 0;

	virtual bool PopulatePhasesConfig() override
	{
		PhasesConfig[0].ProcessorCDOs.Add(GetMutableDefault<UMassTestInitializeHookProcessor>());
		PhasesConfig[0].ProcessorCDOs.Add(GetMutableDefault<UMassTestStaticCounterProcessor>());
		return true;
	}

	virtual bool TrySetUp() override
	{
		if (Super::TrySetUp() == false)
		{
			return false;
		}
		UMassTestStaticCounterProcessor::StaticCounter = 0;

		// assigned only after setup succeeded: the static hook captures `this`, and TearDown - its only
		// cleanup point - is unreachable from a failed setup. Graphs build at first execution, so the hook
		// is in place well ahead of the window it instruments.
		UMassTestInitializeHookProcessor::OnInitializeHook = [this]()
			{
				++HookFireCount;
				if (AppendedHandle.IsValid())
				{
					return;
				}
				UE::Mass::FPhaseCoordinator& Coordinator = PhaseManager->GetPhaseCoordinator();
				UE::Mass::FPhaseDescriptor AppendedPhase;
				AppendedPhase.Name = TEXT("TestConfigureWindowAppendedPhase");
				AppendedHandle = Coordinator.RegisterPhase(AppendedPhase);
				if (AppendedHandle.IsValid())
				{
					Coordinator.GetOnPhaseStart(AppendedHandle).AddLambda([this](const float)
						{
							++AppendedPhaseStartCount;
						});
					Coordinator.ExecutePhaseDeferred(AppendedHandle);
				}
			};
		return true;
	}

	virtual void TearDown() override
	{
		UMassTestInitializeHookProcessor::OnInitializeHook = nullptr;
		Super::TearDown();
	}

	virtual bool Update() override
	{
		if (bSetUpComplete == false)
		{
			return true;
		}
		Super::Update();
		return TickIndex >= 2;
	}

	virtual void VerifyLatentResults() override
	{
		Super::VerifyLatentResults();
		AITEST_TRUE_LATENT("The seeded processor's InitializeInternal is expected to have run", HookFireCount > 0);
		AITEST_TRUE_LATENT("RegisterPhase is expected to succeed from inside the appending phase's graph build", AppendedHandle.IsValid());
		AITEST_EQUAL_LATENT("The appended phase is expected to have executed exactly once (requested from the build-time append site only)"
			, AppendedPhaseStartCount, 1);
		AITEST_EQUAL_LATENT("The appending phase's graph, built around the append, is expected to have executed every tick"
			, UMassTestStaticCounterProcessor::StaticCounter, TickIndex + 1);
	}
};
IMPLEMENT_AI_LATENT_TEST(FConfigureWindowAppendTest, "System.Mass.ProcessingPhases.ConfigureWindowAppend");

/**
 * RemovePhase tombstones an appended phase: its handles fail validation, its name frees for re-registration
 * (the replacement takes a fresh slot), its graph stops executing (the seeded processor's counter freezes)
 * and stays dead across a mid-run same-shape Initialize, its dynamic processors are dropped (a queued
 * unregister op carrying a divergent phase index included), base phases and mid-phase calls reject removal,
 * and a second removal of the same handle rejects.
 */
struct FPhaseRemovalTest : FReportingPhasesTestBase
{
	using Super = FReportingPhasesTestBase;

	UE::Mass::FPhaseHandle RemovedHandle;
	UE::Mass::FPhaseHandle ReplacementHandle;
	UMassTestProcessor_A* DynamicProcessor = nullptr;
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
	bool bRemovalDone = false;
	bool bReinitialized = false;

	virtual bool PopulatePhasesConfig() override
	{
		return true;
	}

	virtual bool TrySetUp() override
	{
		if (Super::TrySetUp() == false)
		{
			return false;
		}
		UMassTestStaticCounterProcessor::StaticCounter = 0;

		UE::Mass::FPhaseCoordinator& Coordinator = PhaseManager->GetPhaseCoordinator();

		UE::Mass::FPhaseDescriptor RemovablePhase;
		RemovablePhase.Name = TEXT("TestRemovablePhase");
		// a seeded processor gives the phase a real graph, so removal has a populated host and queue to drop
		RemovablePhase.SeedProcessors.Add(GetMutableDefault<UMassTestStaticCounterProcessor>());
		RemovedHandle = Coordinator.RegisterPhase(RemovablePhase);
		if (RemovedHandle.IsValid() == false)
		{
			return false;
		}
		Coordinator.GetOnPhaseStart(RemovedHandle).AddLambda([this](const float)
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
		DynamicProcessor = NewTestProcessor<UMassTestProcessor_A>(EntityManager);
		DynamicProcessor->ExecutionFunction = [](FMassEntityManager&, FMassExecutionContext&) {};
		Coordinator.RegisterDynamicProcessor(*DynamicProcessor, RemovedHandle);

		// requested every tick, before and after removal - post-removal requests must discard quietly
		Coordinator.GetOnPhaseEnd(Coordinator.GetPhaseHandle(EMassProcessingPhase::PrePhysics)).AddLambda([this](const float)
			{
				UE::Mass::FPhaseCoordinator& LocalCoordinator = PhaseManager->GetPhaseCoordinator();
				LocalCoordinator.ExecutePhaseDeferred(RemovedHandle);
				if (ReplacementHandle.IsValid())
				{
					LocalCoordinator.ExecutePhaseDeferred(ReplacementHandle);
				}
			});

		// FStaleRequestQuietDiscardTest covers the quiet-discard path outside this scope, where a regressed diagnostic stays visible.
		BeginTestableEnsureScope();
		GetTestRunner().AddExpectedError(TEXT("base phases are not removable"), EAutomationExpectedErrorFlags::Contains, -1);
		GetTestRunner().AddExpectedError(TEXT("called while the coordinator is busy"), EAutomationExpectedErrorFlags::Contains, -1);
		GetTestRunner().AddExpectedError(TEXT("called with an invalid phase handle"), EAutomationExpectedErrorFlags::Contains, -1);

		return true;
	}

	virtual bool Update() override
	{
		if (bSetUpComplete == false)
		{
			return true;
		}
		if (CompletionEvent.IsValid())
		{
			CompletionEvent->Wait();
		}

		UE::Mass::FPhaseCoordinator& Coordinator = PhaseManager->GetPhaseCoordinator();
		if (TickIndex == 0 && bRemovalDone == false)
		{
			bRemovalDone = true;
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
			bNameGoneAfterRemoval = (Coordinator.FindPhaseByName(TEXT("TestRemovablePhase")).IsValid() == false);

			UE::Mass::FPhaseDescriptor ReplacementPhase;
			ReplacementPhase.Name = TEXT("TestRemovablePhase");
			ReplacementHandle = Coordinator.RegisterPhase(ReplacementPhase);
			NumPhasesAfterReplacement = Coordinator.GetNumPhases();
			if (ReplacementHandle.IsValid())
			{
				Coordinator.GetOnPhaseStart(ReplacementHandle).AddLambda([this](const float)
					{
						++NewPhaseStartCount;
					});
			}
		}
		else if (TickIndex == 1 && bReinitialized == false)
		{
			bReinitialized = true;
			// same-shape reconfigure while running; the tombstone must stay dead through it
			PhaseManager->Initialize(*World, PhasesConfig);
		}

		Super::Update();
		return TickIndex >= 3;
	}

	virtual void VerifyLatentResults() override
	{
		Super::VerifyLatentResults();
		AITEST_TRUE_LATENT("RemovePhase is expected to succeed for an appended phase", bRemovalSucceeded);
		AITEST_TRUE_LATENT("RemovePhase is expected to reject a base phase", bBaseRemovalRejected);
		AITEST_TRUE_LATENT("RemovePhase is expected to reject a call made while the phase executes", bMidPhaseRemovalRejected);
		AITEST_TRUE_LATENT("RemovePhase is expected to reject a second removal of the same handle", bDoubleRemovalRejected);
		AITEST_TRUE_LATENT("The removed phase's name is expected to stop resolving", bNameGoneAfterRemoval);
		AITEST_EQUAL_LATENT("The removed phase's seeded processor is expected to have executed only before removal"
			, UMassTestStaticCounterProcessor::StaticCounter, 1);
		AITEST_TRUE_LATENT("Re-registering the freed name is expected to succeed", ReplacementHandle.IsValid());
		AITEST_TRUE_LATENT("The replacement is expected to take a fresh slot, not the tombstoned one"
			, ReplacementHandle != RemovedHandle);
		AITEST_EQUAL_LATENT("Removal is expected to keep the slot (index space unchanged)"
			, NumPhasesAfterRemoval, NumPhasesBeforeRemoval);
		AITEST_EQUAL_LATENT("The replacement is expected to append a new slot"
			, NumPhasesAfterReplacement, NumPhasesBeforeRemoval + 1);
		AITEST_EQUAL_LATENT("The removed phase is expected to have executed only before removal - "
			"the pre-removal pending request and every later stale request must discard"
			, OldPhaseStartCount, 1);
		AITEST_EQUAL_LATENT("The replacement phase is expected to have executed every tick since re-registration, "
			"the mid-run Initialize included", NewPhaseStartCount, 3);
	}
};
IMPLEMENT_AI_LATENT_TEST(FPhaseRemovalTest, "System.Mass.ProcessingPhases.PhaseRemoval");

#if WITH_MASSENTITY_DEBUG
/**
 * A deferred request naming a removed phase is a legal race and must discard QUIETLY. The discard is asserted
 * through the coordinator's debug counter rather than the error channel: the stale-handle ensure a regression
 * would fall into fires once per session and other tests legitimately suppress it, so its absence here proves
 * nothing in a full-suite run.
 */
struct FStaleRequestQuietDiscardTest : FReportingPhasesTestBase
{
	using Super = FReportingPhasesTestBase;

	int32 RemovedPhaseStartCount = 0;

	virtual bool PopulatePhasesConfig() override
	{
		return true;
	}

	virtual bool TrySetUp() override
	{
		if (Super::TrySetUp() == false)
		{
			return false;
		}

		UE::Mass::FPhaseCoordinator& Coordinator = PhaseManager->GetPhaseCoordinator();
		UE::Mass::FPhaseDescriptor RemovablePhase;
		RemovablePhase.Name = TEXT("TestQuietDiscardPhase");
		const UE::Mass::FPhaseHandle Handle = Coordinator.RegisterPhase(RemovablePhase);
		if (Handle.IsValid() == false)
		{
			return false;
		}
		Coordinator.GetOnPhaseStart(Handle).AddLambda([this](const float)
			{
				++RemovedPhaseStartCount;
			});

		// request first, remove second: the request must survive to the first boundary and discard there
		Coordinator.ExecutePhaseDeferred(Handle);
		if (Coordinator.RemovePhase(Handle) == false)
		{
			return false;
		}

		return true;
	}

	virtual bool Update() override
	{
		if (bSetUpComplete == false)
		{
			return true;
		}
		Super::Update();
		return TickIndex >= 1;
	}

	virtual void VerifyLatentResults() override
	{
		Super::VerifyLatentResults();
		AITEST_EQUAL_LATENT("A request naming a removed phase is expected to discard without executing"
			, RemovedPhaseStartCount, 0);
#if WITH_MASSENTITY_DEBUG
		AITEST_EQUAL_LATENT("The discard is expected to take the quiet path, not the stale-handle ensure"
			, PhaseManager->GetPhaseCoordinator().DebugGetNumQuietRequestDiscards(), 1);
#endif // WITH_MASSENTITY_DEBUG
	}
};
IMPLEMENT_AI_LATENT_TEST(FStaleRequestQuietDiscardTest, "System.Mass.ProcessingPhases.StaleRequestQuietDiscard");
#endif // WITH_MASSENTITY_DEBUG - the quiet path is only observable through the debug counter, so a config without it does not run the test

/**
 * Ordering edges execute as part of the anchor: the after-set at the anchor's boundary (transitively - an attached phase's own after-set fires too),
 * the before-set ahead of the anchor's graph, and a multi-anchor subject executes once per anchor execution.
 * The first tick's event order is asserted exactly.
 */
struct FPhaseOrderingChainTest : FReportingPhasesTestBase
{
	using Super = FReportingPhasesTestBase;

	TArray<FName> Sequence;
	UE::Mass::FPhaseHandle SeededHandle;
	int32 CountA = 0;
	int32 CountB = 0;
	int32 CountC = 0;
	int32 CountD = 0;

	virtual bool PopulatePhasesConfig() override
	{
		return true;
	}

	UE::Mass::FPhaseHandle AppendCounting(const TCHAR* Name, int32& Counter)
	{
		UE::Mass::FPhaseCoordinator& Coordinator = PhaseManager->GetPhaseCoordinator();
		UE::Mass::FPhaseDescriptor Descriptor;
		Descriptor.Name = Name;
		const UE::Mass::FPhaseHandle Handle = Coordinator.RegisterPhase(Descriptor);
		if (Handle.IsValid())
		{
			Coordinator.GetOnPhaseStart(Handle).AddLambda([this, &Counter, PhaseName = FName(Name)](const float)
				{
					++Counter;
					if (Sequence.Num() < 7)
					{
						Sequence.Add(PhaseName);
					}
				});
		}
		return Handle;
	}

	virtual bool TrySetUp() override
	{
		if (Super::TrySetUp() == false)
		{
			return false;
		}

		UMassTestStaticCounterProcessor::StaticCounter = 0;
		UE::Mass::FPhaseCoordinator& Coordinator = PhaseManager->GetPhaseCoordinator();
		const UE::Mass::FPhaseHandle HandleA = AppendCounting(TEXT("TestOrderA"), CountA);
		const UE::Mass::FPhaseHandle HandleB = AppendCounting(TEXT("TestOrderB"), CountB);
		const UE::Mass::FPhaseHandle HandleC = AppendCounting(TEXT("TestOrderC"), CountC);
		const UE::Mass::FPhaseHandle HandleD = AppendCounting(TEXT("TestOrderD"), CountD);
		if (!(HandleA.IsValid() && HandleB.IsValid() && HandleC.IsValid() && HandleD.IsValid()))
		{
			return false;
		}
		// a real graph on one chain member, so a chained execution covers the forced-inline path with work in it
		{
			UE::Mass::FPhaseDescriptor SeededPhase;
			SeededPhase.Name = TEXT("TestOrderSeeded");
			SeededPhase.SeedProcessors.Add(GetMutableDefault<UMassTestStaticCounterProcessor>());
			SeededHandle = Coordinator.RegisterPhase(SeededPhase);
			if (SeededHandle.IsValid() == false || Coordinator.AddPhaseOrdering(SeededHandle, UE::Mass::EPhaseOrdering::After, HandleC) == false)
			{
				return false;
			}
		}

		const UE::Mass::FPhaseHandle PrePhysicsHandle = Coordinator.GetPhaseHandle(EMassProcessingPhase::PrePhysics);
		const UE::Mass::FPhaseHandle StartPhysicsHandle = Coordinator.GetPhaseHandle(EMassProcessingPhase::StartPhysics);
		Coordinator.GetOnPhaseEnd(PrePhysicsHandle).AddLambda([this](const float)
			{
				if (Sequence.Num() < 7)
				{
					Sequence.Add(TEXT("PrePhysicsEnd"));
				}
			});
		Coordinator.GetOnPhaseStart(StartPhysicsHandle).AddLambda([this](const float)
			{
				if (Sequence.Num() < 7)
				{
					Sequence.Add(TEXT("StartPhysicsStart"));
				}
			});

		// A after PrePhysics; C and D after A; B before StartPhysics; D also after B (multi-anchor)
		bool bAllAdded = Coordinator.AddPhaseOrdering(HandleA, UE::Mass::EPhaseOrdering::After, PrePhysicsHandle);
		bAllAdded &= Coordinator.AddPhaseOrdering(HandleC, UE::Mass::EPhaseOrdering::After, HandleA);
		bAllAdded &= Coordinator.AddPhaseOrdering(HandleD, UE::Mass::EPhaseOrdering::After, HandleA);
		bAllAdded &= Coordinator.AddPhaseOrdering(HandleB, UE::Mass::EPhaseOrdering::Before, StartPhysicsHandle);
		bAllAdded &= Coordinator.AddPhaseOrdering(HandleD, UE::Mass::EPhaseOrdering::After, HandleB);
		return bAllAdded;
	}

	virtual bool Update() override
	{
		if (bSetUpComplete == false)
		{
			return true;
		}
		Super::Update();
		return TickIndex >= 2;
	}

	virtual void VerifyLatentResults() override
	{
		Super::VerifyLatentResults();
		const TArray<FName> ExpectedSequence = { TEXT("PrePhysicsEnd"), TEXT("TestOrderA"), TEXT("TestOrderC"), TEXT("TestOrderD")
			, TEXT("TestOrderB"), TEXT("TestOrderD"), TEXT("StartPhysicsStart") };
		AITEST_EQUAL_LATENT("Attached phases are expected to execute in chain order: anchor boundary, attachment order, "
			"before-set ahead of the anchor's start", JoinNames(Sequence), JoinNames(ExpectedSequence));
		AITEST_EQUAL_LATENT("A single-anchor subject is expected to execute once per tick", CountA, TickIndex + 1);
		AITEST_EQUAL_LATENT("A transitively attached subject is expected to execute once per tick", CountC, TickIndex + 1);
		AITEST_EQUAL_LATENT("A before-attached subject is expected to execute once per tick", CountB, TickIndex + 1);
		AITEST_EQUAL_LATENT("A dual-anchor subject is expected to execute twice per tick", CountD, (TickIndex + 1) * 2);
		AITEST_EQUAL_LATENT("A chain member with a real graph is expected to have run it once per tick"
			, UMassTestStaticCounterProcessor::StaticCounter, TickIndex + 1);
	}
};
IMPLEMENT_AI_LATENT_TEST(FPhaseOrderingChainTest, "System.Mass.ProcessingPhases.PhaseOrderingChain");

/**
 * AddPhaseOrdering's rejections: cycles (direct and transitive), duplicates, base-phase subjects, and
 * self-edges all return false;
 * RemovePhaseOrdering detaches a live edge (the subject stops auto-executing)
 * and rejects a nonexistent one.
 */
struct FPhaseOrderingValidationTest : FReportingPhasesTestBase
{
	using Super = FReportingPhasesTestBase;

	int32 CountA = 0;
	bool bDirectCycleRejected = false;
	bool bTransitiveCycleRejected = false;
	bool bBeforeListCycleRejected = false;
	bool bDuplicateRejected = false;
	bool bBaseSubjectRejected = false;
	bool bSelfEdgeRejected = false;
	bool bEdgeRemoved = false;
	bool bMissingEdgeRemovalRejected = false;
	bool bDetached = false;
	int32 CountAtDetach = 0;

	virtual bool PopulatePhasesConfig() override
	{
		return true;
	}

	virtual bool TrySetUp() override
	{
		if (Super::TrySetUp() == false)
		{
			return false;
		}

		UE::Mass::FPhaseCoordinator& Coordinator = PhaseManager->GetPhaseCoordinator();
		UE::Mass::FPhaseDescriptor Descriptor;
		Descriptor.Name = TEXT("TestEdgePhaseA");
		const UE::Mass::FPhaseHandle HandleA = Coordinator.RegisterPhase(Descriptor);
		Descriptor.Name = TEXT("TestEdgePhaseB");
		const UE::Mass::FPhaseHandle HandleB = Coordinator.RegisterPhase(Descriptor);
		Descriptor.Name = TEXT("TestEdgePhaseC");
		const UE::Mass::FPhaseHandle HandleC = Coordinator.RegisterPhase(Descriptor);
		Descriptor.Name = TEXT("TestEdgePhaseD");
		const UE::Mass::FPhaseHandle HandleD = Coordinator.RegisterPhase(Descriptor);
		if (!(HandleA.IsValid() && HandleB.IsValid() && HandleC.IsValid() && HandleD.IsValid()))
		{
			return false;
		}
		Coordinator.GetOnPhaseStart(HandleA).AddLambda([this](const float)
			{
				++CountA;
			});

		const UE::Mass::FPhaseHandle PrePhysicsHandle = Coordinator.GetPhaseHandle(EMassProcessingPhase::PrePhysics);

		BeginTestableEnsureScope();
		GetTestRunner().AddExpectedError(TEXT("trigger itself"), EAutomationExpectedErrorFlags::Contains, -1);
		GetTestRunner().AddExpectedError(TEXT("the edge already exists"), EAutomationExpectedErrorFlags::Contains, -1);
		GetTestRunner().AddExpectedError(TEXT("base phases cannot be ordering subjects"), EAutomationExpectedErrorFlags::Contains, -1);
		GetTestRunner().AddExpectedError(TEXT("cannot be ordered against itself"), EAutomationExpectedErrorFlags::Contains, -1);
		GetTestRunner().AddExpectedError(TEXT("no such edge"), EAutomationExpectedErrorFlags::Contains, -1);

		// A after PrePhysics (the live edge removed later); B after A; C after B
		if (!Coordinator.AddPhaseOrdering(HandleA, UE::Mass::EPhaseOrdering::After, PrePhysicsHandle)
			|| !Coordinator.AddPhaseOrdering(HandleB, UE::Mass::EPhaseOrdering::After, HandleA)
			|| !Coordinator.AddPhaseOrdering(HandleC, UE::Mass::EPhaseOrdering::After, HandleB))
		{
			return false;
		}
		bDirectCycleRejected = (Coordinator.AddPhaseOrdering(HandleA, UE::Mass::EPhaseOrdering::After, HandleB) == false);
		bTransitiveCycleRejected = (Coordinator.AddPhaseOrdering(HandleA, UE::Mass::EPhaseOrdering::Before, HandleC) == false);
		// a cycle whose detection has to walk a Before list: D before A, then A after D would close the loop
		bBeforeListCycleRejected = Coordinator.AddPhaseOrdering(HandleD, UE::Mass::EPhaseOrdering::Before, HandleA)
			&& (Coordinator.AddPhaseOrdering(HandleA, UE::Mass::EPhaseOrdering::After, HandleD) == false);
		bDuplicateRejected = (Coordinator.AddPhaseOrdering(HandleB, UE::Mass::EPhaseOrdering::After, HandleA) == false);
		bBaseSubjectRejected = (Coordinator.AddPhaseOrdering(PrePhysicsHandle, UE::Mass::EPhaseOrdering::After, HandleA) == false);
		bSelfEdgeRejected = (Coordinator.AddPhaseOrdering(HandleA, UE::Mass::EPhaseOrdering::After, HandleA) == false);
		bMissingEdgeRemovalRejected = (Coordinator.RemovePhaseOrdering(HandleC, UE::Mass::EPhaseOrdering::After, HandleA) == false);

		// stash for the detach step in Update
		DetachSubject = HandleA;
		DetachAnchor = PrePhysicsHandle;
		return true;
	}

	UE::Mass::FPhaseHandle DetachSubject;
	UE::Mass::FPhaseHandle DetachAnchor;

	virtual bool Update() override
	{
		if (bSetUpComplete == false)
		{
			return true;
		}
		if (CompletionEvent.IsValid())
		{
			CompletionEvent->Wait();
		}
		if (TickIndex == 0 && bDetached == false)
		{
			bDetached = true;
			CountAtDetach = CountA;
			bEdgeRemoved = PhaseManager->GetPhaseCoordinator().RemovePhaseOrdering(
				DetachSubject, UE::Mass::EPhaseOrdering::After, DetachAnchor);
		}
		Super::Update();
		return TickIndex >= 2;
	}

	virtual void VerifyLatentResults() override
	{
		Super::VerifyLatentResults();
		AITEST_TRUE_LATENT("A direct cycle is expected to be rejected", bDirectCycleRejected);
		AITEST_TRUE_LATENT("A transitive cycle is expected to be rejected", bTransitiveCycleRejected);
		AITEST_TRUE_LATENT("A cycle reached through a Before list is expected to be rejected", bBeforeListCycleRejected);
		AITEST_TRUE_LATENT("A duplicate edge is expected to be rejected", bDuplicateRejected);
		AITEST_TRUE_LATENT("A base phase is expected to be rejected as a subject", bBaseSubjectRejected);
		AITEST_TRUE_LATENT("A self-edge is expected to be rejected", bSelfEdgeRejected);
		AITEST_TRUE_LATENT("Removing a nonexistent edge is expected to be rejected", bMissingEdgeRemovalRejected);
		AITEST_TRUE_LATENT("Removing a live edge is expected to succeed", bEdgeRemoved);
		AITEST_EQUAL_LATENT("The detached subject is expected to have stopped auto-executing", CountA, CountAtDetach);
	}
};
IMPLEMENT_AI_LATENT_TEST(FPhaseOrderingValidationTest, "System.Mass.ProcessingPhases.PhaseOrderingValidation");

/**
 * RemovePhase splices ordering edges through the removed phase, position-preservingly: with A's after-set
 * [B, Z], B's after-set [C], and S attached before B, removing B leaves A's after-set [S, C, Z] - B's
 * dependents (both directions) take B's slot ahead of Z, and B never executes again.
 */
struct FPhaseOrderingSpliceTest : FReportingPhasesTestBase
{
	using Super = FReportingPhasesTestBase;

	UE::Mass::FPhaseHandle HandleA;
	UE::Mass::FPhaseHandle HandleB;
	UE::Mass::FPhaseHandle HandleC;
	UE::Mass::FPhaseHandle HandleS;
	UE::Mass::FPhaseHandle HandleZ;
	TArray<FName> FirstTickSequence;
	TArray<FName> PostRemovalSequence;
	int32 CountB = 0;
	int32 CountC = 0;
	bool bRemoved = false;
	bool bRemovalSucceeded = false;

	virtual bool PopulatePhasesConfig() override
	{
		return true;
	}

	UE::Mass::FPhaseHandle AppendRecording(const TCHAR* Name, int32* Counter = nullptr)
	{
		UE::Mass::FPhaseCoordinator& Coordinator = PhaseManager->GetPhaseCoordinator();
		UE::Mass::FPhaseDescriptor Descriptor;
		Descriptor.Name = Name;
		const UE::Mass::FPhaseHandle Handle = Coordinator.RegisterPhase(Descriptor);
		if (Handle.IsValid())
		{
			Coordinator.GetOnPhaseStart(Handle).AddLambda([this, Counter, PhaseName = FName(Name)](const float)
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
	}

	virtual bool TrySetUp() override
	{
		if (Super::TrySetUp() == false)
		{
			return false;
		}

		UE::Mass::FPhaseCoordinator& Coordinator = PhaseManager->GetPhaseCoordinator();
		HandleA = AppendRecording(TEXT("TestSpliceA"));
		HandleB = AppendRecording(TEXT("TestSpliceB"), &CountB);
		HandleC = AppendRecording(TEXT("TestSpliceC"), &CountC);
		HandleS = AppendRecording(TEXT("TestSpliceS"));
		HandleZ = AppendRecording(TEXT("TestSpliceZ"));
		if (!(HandleA.IsValid() && HandleB.IsValid() && HandleC.IsValid() && HandleS.IsValid() && HandleZ.IsValid()))
		{
			return false;
		}

		const UE::Mass::FPhaseHandle PrePhysicsHandle = Coordinator.GetPhaseHandle(EMassProcessingPhase::PrePhysics);
		return Coordinator.AddPhaseOrdering(HandleA, UE::Mass::EPhaseOrdering::After, PrePhysicsHandle)
			&& Coordinator.AddPhaseOrdering(HandleB, UE::Mass::EPhaseOrdering::After, HandleA)
			&& Coordinator.AddPhaseOrdering(HandleZ, UE::Mass::EPhaseOrdering::After, HandleA)
			&& Coordinator.AddPhaseOrdering(HandleC, UE::Mass::EPhaseOrdering::After, HandleB)
			&& Coordinator.AddPhaseOrdering(HandleS, UE::Mass::EPhaseOrdering::Before, HandleB);
	}

	virtual bool Update() override
	{
		if (bSetUpComplete == false)
		{
			return true;
		}
		if (CompletionEvent.IsValid())
		{
			CompletionEvent->Wait();
		}
		if (TickIndex == 0 && bRemoved == false)
		{
			bRemoved = true;
			bRemovalSucceeded = PhaseManager->GetPhaseCoordinator().RemovePhase(HandleB);
		}
		Super::Update();
		return TickIndex >= 2;
	}

	virtual void VerifyLatentResults() override
	{
		Super::VerifyLatentResults();
		AITEST_TRUE_LATENT("Removing the chain's middle phase is expected to succeed", bRemovalSucceeded);
		const TArray<FName> ExpectedFirst = { TEXT("TestSpliceA"), TEXT("TestSpliceS"), TEXT("TestSpliceB")
			, TEXT("TestSpliceC"), TEXT("TestSpliceZ") };
		AITEST_EQUAL_LATENT("Pre-removal, the chain is expected to run A, then B's chain (S before, C after), then Z"
			, JoinNames(FirstTickSequence), JoinNames(ExpectedFirst));
		const TArray<FName> ExpectedPostRemoval = { TEXT("TestSpliceA"), TEXT("TestSpliceS")
			, TEXT("TestSpliceC"), TEXT("TestSpliceZ") };
		AITEST_EQUAL_LATENT("Post-removal, B's dependents are expected to hold B's position ahead of Z"
			, JoinNames(PostRemovalSequence), JoinNames(ExpectedPostRemoval));
		AITEST_EQUAL_LATENT("The removed middle phase is expected to have executed only before removal", CountB, 1);
		AITEST_EQUAL_LATENT("The chain tail is expected to have kept executing through the splice", CountC, TickIndex + 1);
	}
};
IMPLEMENT_AI_LATENT_TEST(FPhaseOrderingSpliceTest, "System.Mass.ProcessingPhases.PhaseOrderingSplice");

/**
 * Nothing may run between a chain member and its anchor: an ad-hoc deferred request pending while a chain executes
 * must wait for the anchor's own boundary, not sneak in at a member's -
 * the member's boundary does not drain.
 * Suppression-free: a guard regression changes the asserted sequence.
 */
struct FChainMemberDrainGuardTest : FReportingPhasesTestBase
{
	using Super = FReportingPhasesTestBase;

	TArray<FName> Sequence;

	virtual bool PopulatePhasesConfig() override
	{
		return true;
	}

	UE::Mass::FPhaseHandle AppendRecording(const TCHAR* Name)
	{
		UE::Mass::FPhaseCoordinator& Coordinator = PhaseManager->GetPhaseCoordinator();
		UE::Mass::FPhaseDescriptor Descriptor;
		Descriptor.Name = Name;
		const UE::Mass::FPhaseHandle Handle = Coordinator.RegisterPhase(Descriptor);
		if (Handle.IsValid())
		{
			Coordinator.GetOnPhaseStart(Handle).AddLambda([this, PhaseName = FName(Name)](const float)
				{
					if (Sequence.Num() < 4)
					{
						Sequence.Add(PhaseName);
					}
				});
		}
		return Handle;
	}

	virtual bool TrySetUp() override
	{
		if (Super::TrySetUp() == false)
		{
			return false;
		}

		UE::Mass::FPhaseCoordinator& Coordinator = PhaseManager->GetPhaseCoordinator();
		const UE::Mass::FPhaseHandle HandleX = AppendRecording(TEXT("TestGuardX"));
		const UE::Mass::FPhaseHandle HandleM = AppendRecording(TEXT("TestGuardM"));
		const UE::Mass::FPhaseHandle HandleR = AppendRecording(TEXT("TestGuardR"));
		if (!(HandleX.IsValid() && HandleM.IsValid() && HandleR.IsValid()))
		{
			return false;
		}

		const UE::Mass::FPhaseHandle PrePhysicsHandle = Coordinator.GetPhaseHandle(EMassProcessingPhase::PrePhysics);
		Coordinator.GetOnPhaseEnd(PrePhysicsHandle).AddLambda([this, HandleR](const float)
			{
				// pending while X's chain executes at this boundary - it must run after the whole chain
				PhaseManager->GetPhaseCoordinator().ExecutePhaseDeferred(HandleR);
			});
		return Coordinator.AddPhaseOrdering(HandleX, UE::Mass::EPhaseOrdering::After, PrePhysicsHandle)
			&& Coordinator.AddPhaseOrdering(HandleM, UE::Mass::EPhaseOrdering::Before, HandleX);
	}

	virtual bool Update() override
	{
		if (bSetUpComplete == false)
		{
			return true;
		}
		Super::Update();
		return TickIndex >= 0;
	}

	virtual void VerifyLatentResults() override
	{
		Super::VerifyLatentResults();
		const TArray<FName> ExpectedSequence = { TEXT("TestGuardM"), TEXT("TestGuardX"), TEXT("TestGuardR") };
		AITEST_EQUAL_LATENT("The pending request is expected to run after the whole chain, never between a member and its anchor"
			, JoinNames(Sequence), JoinNames(ExpectedSequence));
	}
};
IMPLEMENT_AI_LATENT_TEST(FChainMemberDrainGuardTest, "System.Mass.ProcessingPhases.ChainMemberDrainGuard");

/**
 * A drained request must not run a phase whose ordering chain reaches the boundary phase: with A's after-set containing P,
 * a request for A pending at P's own boundary would re-execute P nested inside its completion path.
 * The drain has to route such a request to a follow-up task - so at the moment P's trigger returns, P has executed exactly once,
 * and A (with its chained P) only runs when the queue gets pumped afterwards.
 */
struct FOrderedRequestNestingGuardTest : FReportingPhasesTestBase
{
	using Super = FReportingPhasesTestBase;

	UE::Mass::FPhaseHandle HandleP;
	UE::Mass::FPhaseHandle HandleA;
	int32 CountP = 0;
	int32 CountA = 0;
	int32 CountPAtTriggerReturn = -1;
	bool bRequested = false;
	bool bDriven = false;

	virtual bool PopulatePhasesConfig() override
	{
		return true;
	}

	virtual bool TrySetUp() override
	{
		if (Super::TrySetUp() == false)
		{
			return false;
		}

		UE::Mass::FPhaseCoordinator& Coordinator = PhaseManager->GetPhaseCoordinator();
		UE::Mass::FPhaseDescriptor Descriptor;
		Descriptor.Name = TEXT("TestNestingP");
		HandleP = Coordinator.RegisterPhase(Descriptor);
		Descriptor.Name = TEXT("TestNestingA");
		HandleA = Coordinator.RegisterPhase(Descriptor);
		if (!(HandleP.IsValid() && HandleA.IsValid()))
		{
			return false;
		}
		Coordinator.GetOnPhaseStart(HandleP).AddLambda([this](const float)
			{
				++CountP;
			});
		Coordinator.GetOnPhaseStart(HandleA).AddLambda([this](const float)
			{
				++CountA;
			});
		Coordinator.GetOnPhaseEnd(HandleP).AddLambda([this](const float)
			{
				if (bRequested == false)
				{
					bRequested = true;
					PhaseManager->GetPhaseCoordinator().ExecutePhaseDeferred(HandleA);
				}
			});
		return Coordinator.AddPhaseOrdering(HandleP, UE::Mass::EPhaseOrdering::After, HandleA);
	}

	virtual bool Update() override
	{
		if (bSetUpComplete == false)
		{
			return true;
		}
		if (bDriven == false)
		{
			bDriven = true;
			UE::Mass::FPhaseCoordinator& Coordinator = PhaseManager->GetPhaseCoordinator();
			const FGraphEventRef CompletionEventLocal = FGraphEvent::CreateGraphEvent();
			Coordinator.ExecutePhase(HandleP, DeltaTime, CompletionEventLocal, ENamedThreads::GameThread);
			CountPAtTriggerReturn = CountP;
			CompletionEventLocal->DispatchSubsequents();
			// the routed request executes from a follow-up game-thread task - give it its queue
			FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
		}
		return true;
	}

	virtual void VerifyLatentResults() override
	{
		Super::VerifyLatentResults();
		AITEST_EQUAL_LATENT("At trigger return the phase is expected to have executed exactly once - "
			"the pending request for its chain anchor must not run inside its completion path", CountPAtTriggerReturn, 1);
		AITEST_EQUAL_LATENT("The chain anchor is expected to have executed once, from the follow-up task", CountA, 1);
		AITEST_EQUAL_LATENT("The chained phase is expected to have executed twice in total - "
			"its own drive plus the anchor's after-set", CountP, 2);
	}
};
IMPLEMENT_AI_LATENT_TEST(FOrderedRequestNestingGuardTest, "System.Mass.ProcessingPhases.OrderedRequestNestingGuard");

/**
 * A phase re-requesting itself from its own OnPhaseEnd must not spin the boundary that drained it: each boundary executes only the requests pending
 * when it was reached, so a self-requeueing phase executes at most once per boundary.
 */
struct FCustomPhaseSelfRequeueTest : FReportingPhasesTestBase
{
	using Super = FReportingPhasesTestBase;

	UE::Mass::FPhaseHandle CustomPhaseHandle;
	TArray<int32> ExecutionBoundaryIds;
	int32 BoundaryCounter = 0;
	int32 RemainingRequeues = 3;
	bool bKicked = false;

	virtual bool PopulatePhasesConfig() override
	{
		return true;
	}

	virtual bool TrySetUp() override
	{
		if (Super::TrySetUp() == false)
		{
			return false;
		}
		UMassTestStaticCounterProcessor::StaticCounter = 0;

		UE::Mass::FPhaseCoordinator& Coordinator = PhaseManager->GetPhaseCoordinator();

		UE::Mass::FPhaseDescriptor CustomPhase;
		CustomPhase.Name = TEXT("TestSelfRequeuePhase");
		CustomPhase.SeedProcessors.Add(GetMutableDefault<UMassTestStaticCounterProcessor>());
		CustomPhaseHandle = Coordinator.RegisterPhase(CustomPhase);
		if (CustomPhaseHandle.IsValid() == false)
		{
			return false;
		}

		for (int32 PhaseIndex = 0; PhaseIndex < int32(EMassProcessingPhase::MAX); ++PhaseIndex)
		{
			Coordinator.GetOnPhaseEnd(Coordinator.GetPhaseHandle(PhaseIndex)).AddLambda([this](const float)
				{
					++BoundaryCounter;
				});
		}

		Coordinator.GetOnPhaseEnd(Coordinator.GetPhaseHandle(EMassProcessingPhase::PrePhysics)).AddLambda([this](const float)
			{
				if (bKicked == false)
				{
					bKicked = true;
					PhaseManager->GetPhaseCoordinator().ExecutePhaseDeferred(CustomPhaseHandle);
				}
			});
		Coordinator.GetOnPhaseStart(CustomPhaseHandle).AddLambda([this](const float)
			{
				ExecutionBoundaryIds.Add(BoundaryCounter);
			});
		Coordinator.GetOnPhaseEnd(CustomPhaseHandle).AddLambda([this](const float)
			{
				if (RemainingRequeues-- > 0)
				{
					PhaseManager->GetPhaseCoordinator().ExecutePhaseDeferred(CustomPhaseHandle);
				}
			});

		return true;
	}

	virtual bool Update() override
	{
		if (bSetUpComplete == false)
		{
			return true;
		}
		Super::Update();
		return TickIndex >= 2;
	}

	virtual void VerifyLatentResults() override
	{
		Super::VerifyLatentResults();
		AITEST_EQUAL_LATENT("The self-requeueing phase is expected to have executed the kick plus one per requeue"
			, UMassTestStaticCounterProcessor::StaticCounter, 4);
		AITEST_EQUAL_LATENT("Expecting one recorded boundary id per execution", ExecutionBoundaryIds.Num(), 4);
		bool bBoundariesStrictlyIncreasing = true;
		for (int32 Index = 1; Index < ExecutionBoundaryIds.Num(); ++Index)
		{
			bBoundariesStrictlyIncreasing = bBoundariesStrictlyIncreasing && (ExecutionBoundaryIds[Index - 1] < ExecutionBoundaryIds[Index]);
		}
		AITEST_TRUE_LATENT("Each execution is expected to land at a distinct, later boundary", bBoundariesStrictlyIncreasing);
	}
};
IMPLEMENT_AI_LATENT_TEST(FCustomPhaseSelfRequeueTest, "System.Mass.ProcessingPhases.CustomPhaseSelfRequeue");

/**
 * A deferred request naming the boundary phase itself (here: a tick-driven phase re-requesting itself from its own OnPhaseEnd) cannot execute at that
 * boundary - executing a phase from within its own completion path would re-enter its processing queue -
 * so it executes from a follow-up task once that path unwinds.
 */
struct FCustomPhaseBoundarySelfRequestTest : FReportingPhasesTestBase
{
	using Super = FReportingPhasesTestBase;

	int32 PrePhysicsStartCount = 0;
	bool bKicked = false;

	virtual bool PopulatePhasesConfig() override
	{
		return true;
	}

	virtual bool TrySetUp() override
	{
		if (Super::TrySetUp() == false)
		{
			return false;
		}

		UE::Mass::FPhaseCoordinator& Coordinator = PhaseManager->GetPhaseCoordinator();
		const UE::Mass::FPhaseHandle PrePhysicsHandle = Coordinator.GetPhaseHandle(EMassProcessingPhase::PrePhysics);

		Coordinator.GetOnPhaseStart(PrePhysicsHandle).AddLambda([this](const float)
			{
				++PrePhysicsStartCount;
			});
		Coordinator.GetOnPhaseEnd(PrePhysicsHandle).AddLambda([this](const float)
			{
				if (bKicked == false)
				{
					bKicked = true;
					UE::Mass::FPhaseCoordinator& LocalCoordinator = PhaseManager->GetPhaseCoordinator();
					LocalCoordinator.ExecutePhaseDeferred(LocalCoordinator.GetPhaseHandle(EMassProcessingPhase::PrePhysics));
				}
			});

		return true;
	}

	virtual bool Update() override
	{
		if (bSetUpComplete == false)
		{
			return true;
		}
		Super::Update();
		return TickIndex >= 2;
	}

	virtual void VerifyLatentResults() override
	{
		Super::VerifyLatentResults();
		// one tick-driven execution per tick, plus exactly one deferred execution at the boundary after the kick
		AITEST_EQUAL_LATENT("The self-requested phase is expected to have executed once per tick plus once deferred"
			, PrePhysicsStartCount, TickIndex + 2);
	}
};
IMPLEMENT_AI_LATENT_TEST(FCustomPhaseBoundarySelfRequestTest, "System.Mass.ProcessingPhases.CustomPhaseBoundarySelfRequest");

/**
 * A drained execution nesting a second processing queue's full run - blocking execution, cleanup, and command flush -
 * inside the boundary phase's completion path: both the requested phase and the phase whose boundary drains the request carry processors,
 * so both sides of the nesting are real queue runs.
 * Completing at all is the point -
 * a lock held across either queue's completion fan-out wedges this shape instead of finishing it.
 */
struct FCustomPhaseNonEmptyNestedDrainTest : FReportingPhasesTestBase
{
	using Super = FReportingPhasesTestBase;

	int32 StartPhysicsStartCount = 0;
	bool bKicked = false;

	virtual bool PopulatePhasesConfig() override
	{
		PhasesConfig[int32(EMassProcessingPhase::PrePhysics)].ProcessorCDOs.Add(GetMutableDefault<UMassTestStaticCounterProcessor>());
		PhasesConfig[int32(EMassProcessingPhase::StartPhysics)].ProcessorCDOs.Add(GetMutableDefault<UMassTestStaticCounterProcessor>());
		return true;
	}

	virtual bool TrySetUp() override
	{
		if (Super::TrySetUp() == false)
		{
			return false;
		}

		UE::Mass::FPhaseCoordinator& Coordinator = PhaseManager->GetPhaseCoordinator();

		Coordinator.GetOnPhaseStart(Coordinator.GetPhaseHandle(EMassProcessingPhase::StartPhysics)).AddLambda([this](const float)
			{
				++StartPhysicsStartCount;
			});
		Coordinator.GetOnPhaseEnd(Coordinator.GetPhaseHandle(EMassProcessingPhase::PrePhysics)).AddLambda([this](const float)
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

		return true;
	}

	virtual bool Update() override
	{
		if (bSetUpComplete == false)
		{
			return true;
		}
		Super::Update();
		return TickIndex >= 2;
	}

	virtual void VerifyLatentResults() override
	{
		Super::VerifyLatentResults();
		// one tick-driven execution per tick, plus exactly one nested drained execution after the kick
		AITEST_EQUAL_LATENT("The requested non-empty phase is expected to have executed once per tick plus once from the nested drain"
			, StartPhysicsStartCount, TickIndex + 2);
	}
};
IMPLEMENT_AI_LATENT_TEST(FCustomPhaseNonEmptyNestedDrainTest, "System.Mass.ProcessingPhases.CustomPhaseNonEmptyNestedDrain");

/**
 * ExecutePhase called while another phase is executing must not start a second phase -
 * the coordinator defers it to the executing phase's boundary instead.
 * The call is made from a phase-start delegate,
 * so what this covers is synchronous re-entry rather than the async-tail overlap a non-blocking tick group produces;
 * both reach the gate through the same CurrentPhaseIndex state, and this way round is deterministic.
 */
struct FPhaseOverlapDeferralTest : FReportingPhasesTestBase
{
	using Super = FReportingPhasesTestBase;

	UE::Mass::FPhaseHandle CustomPhaseHandle;
	TArray<FName> Sequence;
	FGraphEventRef DeferredCallEvent;
	bool bEventCompleteRightAfterDeferral = true;
	bool bKicked = false;

	virtual bool PopulatePhasesConfig() override
	{
		return true;
	}

	virtual bool TrySetUp() override
	{
		if (Super::TrySetUp() == false)
		{
			return false;
		}
		UMassTestStaticCounterProcessor::StaticCounter = 0;

		// the gate logs a production Warning for the first deferral it makes, which is this test's PASS path
		GetTestRunner().AddExpectedError(TEXT("is still executing - deferring it"), EAutomationExpectedErrorFlags::Contains, -1);

		UE::Mass::FPhaseCoordinator& Coordinator = PhaseManager->GetPhaseCoordinator();

		UE::Mass::FPhaseDescriptor CustomPhase;
		CustomPhase.Name = TEXT("TestOverlapPhase");
		CustomPhase.SeedProcessors.Add(GetMutableDefault<UMassTestStaticCounterProcessor>());
		CustomPhaseHandle = Coordinator.RegisterPhase(CustomPhase);
		if (CustomPhaseHandle.IsValid() == false)
		{
			return false;
		}

		const UE::Mass::FPhaseHandle PrePhysicsHandle = Coordinator.GetPhaseHandle(EMassProcessingPhase::PrePhysics);

		Coordinator.GetOnPhaseStart(PrePhysicsHandle).AddLambda([this](const float DeltaSeconds)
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
		Coordinator.GetOnPhaseEnd(PrePhysicsHandle).AddLambda([this](const float)
			{
				if (Sequence.Num() == 1)
				{
					Sequence.Add(TEXT("PrePhysicsEnd"));
				}
			});
		Coordinator.GetOnPhaseStart(CustomPhaseHandle).AddLambda([this](const float)
			{
				Sequence.Add(TEXT("CustomStart"));
			});
		Coordinator.GetOnPhaseStart(Coordinator.GetPhaseHandle(EMassProcessingPhase::StartPhysics)).AddLambda([this](const float)
			{
				if (Sequence.Num() == 3)
				{
					Sequence.Add(TEXT("StartPhysicsStart"));
				}
			});

		return true;
	}

	virtual bool Update() override
	{
		if (bSetUpComplete == false)
		{
			return true;
		}
		Super::Update();
		return TickIndex >= 2;
	}

	virtual void VerifyLatentResults() override
	{
		Super::VerifyLatentResults();
		// the deferred phase belongs to the boundary of the phase that displaced it,
		// so it has to land after that phase ended and before the driver's next phase started - not merely "somewhere later"
		const TArray<FName> ExpectedSequence = { TEXT("PrePhysicsStart"), TEXT("PrePhysicsEnd"), TEXT("CustomStart"), TEXT("StartPhysicsStart") };
		AITEST_EQUAL_LATENT("The deferred phase is expected to run at the executing phase's boundary, after it ended and before the next phase started"
			, JoinNames(Sequence), JoinNames(ExpectedSequence));
		AITEST_EQUAL_LATENT("The deferred phase is expected to have executed exactly once - deferring must not drop or duplicate it"
			, UMassTestStaticCounterProcessor::StaticCounter, 1);
		AITEST_FALSE_LATENT("The deferred call's completion event is expected to stay open until the phase actually runs"
			, bEventCompleteRightAfterDeferral);
		AITEST_TRUE_LATENT("The deferred call's completion event is expected to have completed once the phase ran"
			, DeferredCallEvent.IsValid() && DeferredCallEvent->IsComplete());
	}
};
IMPLEMENT_AI_LATENT_TEST(FPhaseOverlapDeferralTest, "System.Mass.ProcessingPhases.PhaseOverlapDeferral");

/**
 * The overlap shape the gate exists for, produced asynchronously: a phase's async tail outliving its own driving task,
 * with the next phase's task already on the game thread.
 * Two phase tasks are dispatched back-to-back with deliberately no prerequisite between them,
 * and the first phase's graph blocks on an event that is released only after the second task's trigger has returned -
 * the overlap is guaranteed, not raced for, so the gate must defer the second phase.
 * Both completion events resolving, in order, is the contract under test;
 * a regression here wedges rather than fails,
 * so the blocking wait carries a timeout backstop and completion is polled with a budget instead of waited on.
 */
struct FAsyncPhaseOverlapDeferralTest : FReportingPhasesTestBase
{
	using Super = FReportingPhasesTestBase;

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

	FGraphEventRef FirstPhaseEvent;
	FGraphEventRef SecondPhaseEvent;
	TArray<FName> Sequence;
	UMassTestProcessor_A* SlowProcessor = nullptr;
	/** Holds the first phase's graph open until the second task's trigger has returned; pool-owned, returned in TearDown. */
	FEvent* ReleaseTailEvent = nullptr;
	int32 StartPhysicsStartCount = 0;
	int32 PumpBudget = 30000;
	bool bDispatched = false;
	bool bDeferralObserved = false;
	/** The async tail needs both; forced on rather than skipped-when-off, so the coverage does not depend on the environment. */
	TGuardConsoleVariable<bool> ForcedProcessingQueue{ TEXT("mass.UseProcessingQueue"), true };
	TGuardConsoleVariable<bool> ForcedFullyParallel{ TEXT("mass.FullyParallel"), true };

	virtual bool PopulatePhasesConfig() override
	{
		return true;
	}

	virtual bool TrySetUp() override
	{
		if (Super::TrySetUp() == false)
		{
			return false;
		}

		UE::Mass::FPhaseCoordinator& Coordinator = PhaseManager->GetPhaseCoordinator();
		const UE::Mass::FPhaseHandle PrePhysicsHandle = Coordinator.GetPhaseHandle(EMassProcessingPhase::PrePhysics);

		// the gate logs a production Warning for the first deferral it makes, which is this test's PASS path
		GetTestRunner().AddExpectedError(TEXT("is still executing - deferring it"), EAutomationExpectedErrorFlags::Contains, -1);

		// a worker-thread-capable payload holds PrePhysics' async tail open until the second task's trigger has
		// returned and released it - the overlap window is deterministic, not a timing bet. The timeout is a
		// wedge backstop only: with a working gate the release always comes first.
		ReleaseTailEvent = FPlatformProcess::GetSynchEventFromPool(/*bIsManualReset=*/true);
		SlowProcessor = NewTestProcessor<UMassTestProcessor_A>(EntityManager);
		SlowProcessor->ExecutionFunction = [Event = ReleaseTailEvent](FMassEntityManager&, FMassExecutionContext&)
			{
				Event->Wait(/*WaitTime=*/10000);
			};
		Coordinator.RegisterDynamicProcessor(*SlowProcessor, PrePhysicsHandle);

		Coordinator.GetOnPhaseEnd(PrePhysicsHandle).AddLambda([this](const float)
			{
				if (Sequence.Num() == 0)
				{
					Sequence.Add(TEXT("PrePhysicsEnd"));
				}
			});
		Coordinator.GetOnPhaseStart(Coordinator.GetPhaseHandle(EMassProcessingPhase::StartPhysics)).AddLambda([this](const float)
			{
				++StartPhysicsStartCount;
				if (Sequence.Num() == 1)
				{
					Sequence.Add(TEXT("StartPhysicsStart"));
				}
			});

		return true;
	}

	virtual void TearDown() override
	{
		if (ReleaseTailEvent)
		{
			ReleaseTailEvent->Trigger();
		}
		Super::TearDown();
		if (ReleaseTailEvent)
		{
			// FirstPhaseEvent completing proves the blocked processor exited its wait; on the wedged path leak
			// the pooled event rather than return one a stranded worker could still be waiting on
			const bool bTasksDone = (FirstPhaseEvent.IsValid() == false || FirstPhaseEvent->IsComplete())
				&& (SecondPhaseEvent.IsValid() == false || SecondPhaseEvent->IsComplete());
			if (bTasksDone)
			{
				FPlatformProcess::ReturnSynchEventToPool(ReleaseTailEvent);
			}
			ReleaseTailEvent = nullptr;
		}
	}

	virtual bool Update() override
	{
		if (bSetUpComplete == false)
		{
			return true;
		}

		if (bDispatched == false)
		{
			bDispatched = true;
			// deliberately no prerequisite between the two -
			// the second task has to arrive while the first phase's tail is still in flight for the gate to engage
			FirstPhaseEvent = TGraphTask<UE::Mass::Testing::FMassTestPhaseTickTask>::CreateTask()
				.ConstructAndDispatchWhenReady(PhaseManager.ToSharedRef(), EMassProcessingPhase::PrePhysics, DeltaTime);
			SecondPhaseEvent = TGraphTask<FRecordingPhaseTickTask>::CreateTask()
				.ConstructAndDispatchWhenReady(PhaseManager.ToSharedRef(), EMassProcessingPhase::StartPhysics, DeltaTime
					, [this]()
					{
						// a deferred call returns without the phase having started; a direct one starts it inline.
						// Only now may the first phase's graph finish - the overlap existed for the whole trigger.
						bDeferralObserved = (StartPhysicsStartCount == 0);
						ReleaseTailEvent->Trigger();
					});
		}

		FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
		if (FirstPhaseEvent->IsComplete() && SecondPhaseEvent->IsComplete())
		{
			return true;
		}
		FPlatformProcess::Sleep(0.001f);
		return --PumpBudget <= 0;
	}

	virtual void VerifyLatentResults() override
	{
		Super::VerifyLatentResults();
		AITEST_TRUE_LATENT("The gate is expected to have deferred the overlapping call - the second phase must not start inside its own trigger"
			, bDeferralObserved);
		AITEST_TRUE_LATENT("The first phase's completion event is expected to resolve", FirstPhaseEvent.IsValid() && FirstPhaseEvent->IsComplete());
		AITEST_TRUE_LATENT("The overlapping second phase's completion event is expected to resolve - deferral must not strand it"
			, SecondPhaseEvent.IsValid() && SecondPhaseEvent->IsComplete());
		const TArray<FName> ExpectedSequence = { TEXT("PrePhysicsEnd"), TEXT("StartPhysicsStart") };
		AITEST_EQUAL_LATENT("The second phase is expected to start only after the first one fully ended"
			, JoinNames(Sequence), JoinNames(ExpectedSequence));
	}
};
IMPLEMENT_AI_LATENT_TEST(FAsyncPhaseOverlapDeferralTest, "System.Mass.ProcessingPhases.AsyncPhaseOverlapDeferral");

/**
 * The follow-up-task path end to end: a phase re-requested through ExecutePhase from its own OnPhaseEnd gets gate-deferred,
 * and the boundary drain cannot run it inside the phase's own completion path -
 * it executes from a follow-up game-thread task after that path unwinds, still within the frame,
 * with the deferred call's completion event resolving only once the extra execution ran.
 */
struct FSamePhaseGateDeferralTest : FReportingPhasesTestBase
{
	using Super = FReportingPhasesTestBase;

	FGraphEventRef GateDeferredEvent;
	int32 PrePhysicsStartCount = 0;
	bool bKicked = false;

	virtual bool PopulatePhasesConfig() override
	{
		return true;
	}

	virtual bool TrySetUp() override
	{
		if (Super::TrySetUp() == false)
		{
			return false;
		}

		// the gate logs a production Warning for the first deferral it makes, which is this test's PASS path
		GetTestRunner().AddExpectedError(TEXT("is still executing - deferring it"), EAutomationExpectedErrorFlags::Contains, -1);

		UE::Mass::FPhaseCoordinator& Coordinator = PhaseManager->GetPhaseCoordinator();
		const UE::Mass::FPhaseHandle PrePhysicsHandle = Coordinator.GetPhaseHandle(EMassProcessingPhase::PrePhysics);

		Coordinator.GetOnPhaseStart(PrePhysicsHandle).AddLambda([this](const float)
			{
				++PrePhysicsStartCount;
			});
		Coordinator.GetOnPhaseEnd(PrePhysicsHandle).AddLambda([this](const float DeltaSeconds)
			{
				if (bKicked)
				{
					return;
				}
				bKicked = true;
				// re-requesting the phase from its own end: the gate defers (the phase is still executing), and the boundary cannot run it inline -
				// the follow-up task has to
				UE::Mass::FPhaseCoordinator& LocalCoordinator = PhaseManager->GetPhaseCoordinator();
				GateDeferredEvent = FGraphEvent::CreateGraphEvent();
				LocalCoordinator.ExecutePhase(LocalCoordinator.GetPhaseHandle(EMassProcessingPhase::PrePhysics)
					, DeltaSeconds, GateDeferredEvent, ENamedThreads::GameThread);
				GateDeferredEvent->DispatchSubsequents();
			});

		return true;
	}

	virtual bool Update() override
	{
		if (bSetUpComplete == false)
		{
			return true;
		}
		Super::Update();
		// give the follow-up task a chance to run between ticks - it lands on the main game-thread queue
		FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
		return TickIndex >= 2;
	}

	virtual void VerifyLatentResults() override
	{
		Super::VerifyLatentResults();
		FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
		AITEST_EQUAL_LATENT("The re-requested phase is expected to have executed once per tick plus once from the follow-up task"
			, PrePhysicsStartCount, TickIndex + 2);
		AITEST_TRUE_LATENT("The deferred call's completion event is expected to have resolved with the follow-up execution"
			, GateDeferredEvent.IsValid() && GateDeferredEvent->IsComplete());
	}
};
IMPLEMENT_AI_LATENT_TEST(FSamePhaseGateDeferralTest, "System.Mass.ProcessingPhases.SamePhaseGateDeferral");

/**
 * The local-queue sibling of the same-phase gate test: a driver that dispatches phases on the game thread's local queue and pumps only that queue
 * (the editor's phase manager does exactly this) has to be able to resolve a same-phase deferral without anyone servicing the main queue -
 * the follow-up task must land on the requesting call's queue, not a hardcoded one.
 * Covers both request kinds: a gate-deferred ExecutePhase carries its own CurrentThread,
 * while a default-argument ExecutePhaseDeferred has to resolve to the queue the coordinator learned from the driver.
 */
struct FLocalQueueSamePhaseDeferralTest : FReportingPhasesTestBase
{
	using Super = FReportingPhasesTestBase;

	FGraphEventRef GateDeferredEvent;
	int32 PrePhysicsStartCount = 0;
	/** Forced on rather than skipped-when-off, so the coverage does not depend on the environment. */
	TGuardConsoleVariable<bool> ForcedProcessingQueue{ TEXT("mass.UseProcessingQueue"), true };
	bool bKicked = false;

	virtual bool PopulatePhasesConfig() override
	{
		return true;
	}

	virtual bool TrySetUp() override
	{
		if (Super::TrySetUp() == false)
		{
			return false;
		}

		// the gate logs a production Warning for the first deferral it makes, which is this test's PASS path
		GetTestRunner().AddExpectedError(TEXT("is still executing - deferring it"), EAutomationExpectedErrorFlags::Contains, -1);

		// the local-queue driver shape: blocking execution, phases dispatched and pumped on GameThread_Local
		PhaseManager->SetBlockMainThreadDuringProcessing(true);

		UE::Mass::FPhaseCoordinator& Coordinator = PhaseManager->GetPhaseCoordinator();
		const UE::Mass::FPhaseHandle PrePhysicsHandle = Coordinator.GetPhaseHandle(EMassProcessingPhase::PrePhysics);

		Coordinator.GetOnPhaseStart(PrePhysicsHandle).AddLambda([this](const float)
			{
				++PrePhysicsStartCount;
			});
		Coordinator.GetOnPhaseEnd(PrePhysicsHandle).AddLambda([this](const float DeltaSeconds)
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

		return true;
	}

	virtual bool Update() override
	{
		if (bSetUpComplete == false)
		{
			return true;
		}

		FGraphEventRef LocalQueueCompletionEvent;
		for (int PhaseIndex = 0; PhaseIndex < (int)EMassProcessingPhase::MAX; ++PhaseIndex)
		{
			const FGraphEventArray Prerequisites = { LocalQueueCompletionEvent };
			LocalQueueCompletionEvent = TGraphTask<UE::Mass::Testing::FMassTestPhaseTickTask>::CreateTask(&Prerequisites)
				.ConstructAndDispatchWhenReady(PhaseManager.ToSharedRef(), EMassProcessingPhase(PhaseIndex), DeltaTime
					, ENamedThreads::GameThread_Local);
		}

		// pumping ONLY the local queue is the point: the deferral this test causes has to resolve without anything servicing the main game-thread
		// queue
		if (LocalQueueCompletionEvent.IsValid())
		{
			FTaskGraphInterface::Get().ProcessUntilTasksComplete({ LocalQueueCompletionEvent }, ENamedThreads::GameThread_Local);
		}
		FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread_Local);

		return true;
	}

	virtual void VerifyLatentResults() override
	{
		Super::VerifyLatentResults();
		AITEST_EQUAL_LATENT("The phase is expected to have executed from the tick plus once per same-phase request kind"
			, PrePhysicsStartCount, 3);
		AITEST_TRUE_LATENT("The deferred call's completion event is expected to have resolved from the local queue alone"
			, GateDeferredEvent.IsValid() && GateDeferredEvent->IsComplete());

		// hygiene: if a regression parked the follow-up on the main queue, run it now rather than leaking it into the next test
		FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
	}
};
IMPLEMENT_AI_LATENT_TEST(FLocalQueueSamePhaseDeferralTest, "System.Mass.ProcessingPhases.LocalQueueSamePhaseDeferral");

/**
 * The driver-queue stamp must learn only from calls that actually execute a phase.
 * Under a local-queue driver,
 * a gate-deferred mid-phase ExecutePhase naming the main queue (the interloper) must not re-point the learned driver queue -
 * a default-argument ExecutePhaseDeferred made in the same phase has to keep resolving to the local queue the driver pumps.
 * With the stamp above the gate the interloper re-points the queue, the fire-and-forget follow-up lands where nothing pumps,
 * and the local-pump execution count falls short - a failure, not a hang, since the wait is on the phase-task chain.
 * The interloper's own follow-up lands on the main queue by explicit request and only runs at the hygiene pump.
 */
struct FLocalQueueDriverStampTest : FReportingPhasesTestBase
{
	using Super = FReportingPhasesTestBase;

	FGraphEventRef InterloperEvent;
	int32 PrePhysicsStartCount = 0;
	int32 CountAfterLocalPump = 0;
	/** Forced on rather than skipped-when-off, so the coverage does not depend on the environment. */
	TGuardConsoleVariable<bool> ForcedProcessingQueue{ TEXT("mass.UseProcessingQueue"), true };
	bool bKicked = false;

	virtual bool PopulatePhasesConfig() override
	{
		return true;
	}

	virtual bool TrySetUp() override
	{
		if (Super::TrySetUp() == false)
		{
			return false;
		}

		PhaseManager->SetBlockMainThreadDuringProcessing(true);

		// the gate logs a production Warning for the first deferral it makes, which is this test's PASS path
		GetTestRunner().AddExpectedError(TEXT("is still executing - deferring it"), EAutomationExpectedErrorFlags::Contains, -1);

		UE::Mass::FPhaseCoordinator& Coordinator = PhaseManager->GetPhaseCoordinator();
		const UE::Mass::FPhaseHandle PrePhysicsHandle = Coordinator.GetPhaseHandle(EMassProcessingPhase::PrePhysics);

		Coordinator.GetOnPhaseStart(PrePhysicsHandle).AddLambda([this](const float)
			{
				++PrePhysicsStartCount;
			});
		Coordinator.GetOnPhaseEnd(PrePhysicsHandle).AddLambda([this](const float DeltaSeconds)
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

		return true;
	}

	virtual bool Update() override
	{
		if (bSetUpComplete == false)
		{
			return true;
		}

		FGraphEventRef LocalQueueCompletionEvent;
		for (int PhaseIndex = 0; PhaseIndex < (int)EMassProcessingPhase::MAX; ++PhaseIndex)
		{
			const FGraphEventArray Prerequisites = { LocalQueueCompletionEvent };
			LocalQueueCompletionEvent = TGraphTask<UE::Mass::Testing::FMassTestPhaseTickTask>::CreateTask(&Prerequisites)
				.ConstructAndDispatchWhenReady(PhaseManager.ToSharedRef(), EMassProcessingPhase(PhaseIndex), DeltaTime
					, ENamedThreads::GameThread_Local);
		}

		if (LocalQueueCompletionEvent.IsValid())
		{
			FTaskGraphInterface::Get().ProcessUntilTasksComplete({ LocalQueueCompletionEvent }, ENamedThreads::GameThread_Local);
		}
		FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread_Local);
		CountAfterLocalPump = PrePhysicsStartCount;

		return true;
	}

	virtual void VerifyLatentResults() override
	{
		Super::VerifyLatentResults();
		// tick execution plus the probe's follow-up; the interloper's follow-up sits on the main queue
		AITEST_EQUAL_LATENT("The default-argument request is expected to have resolved to the driver's local queue despite the interloper"
			, CountAfterLocalPump, 2);

		// hygiene plus completing the picture: the interloper asked for the main queue, so its follow-up runs exactly there
		FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
		AITEST_EQUAL_LATENT("The interloper's follow-up is expected to have run from the main queue", PrePhysicsStartCount, 3);
		AITEST_TRUE_LATENT("The interloper's completion event is expected to have resolved once its queue was pumped"
			, InterloperEvent.IsValid() && InterloperEvent->IsComplete());
	}
};
IMPLEMENT_AI_LATENT_TEST(FLocalQueueDriverStampTest, "System.Mass.ProcessingPhases.LocalQueueDriverStamp");

/**
 * The chain bound: a phase that re-requests itself through ExecutePhase on every one of its own executions may only advance at driver-reached
 * boundaries - requests made during a followed-up or drained execution wait for the next boundary the driver itself reaches.
 * Without that (the follow-up execution escaping the drain guard),
 * each follow-up's own boundary would drain the next request immediately and the whole budget would burn in one chain;
 * the execution-count ceiling is what pins the difference.
 * The request budget also bounds the failure mode, so a regression fails on the count instead of wedging the run.
 * The chained phase carries a processor so its executions run real graphs;
 * under the default configuration (the processing queue and full parallelism enabled) the driver-issued executions additionally carry async tails -
 * the drained and followed-up ones always run to completion inline, and the bound holds on every path.
 */
struct FSamePhaseChainBoundTest : FReportingPhasesTestBase
{
	using Super = FReportingPhasesTestBase;

	TArray<FGraphEventRef> RequestEvents;
	int32 PrePhysicsStartCount = 0;
	int32 RemainingRequests = 100;

	virtual bool PopulatePhasesConfig() override
	{
		PhasesConfig[int32(EMassProcessingPhase::PrePhysics)].ProcessorCDOs.Add(GetMutableDefault<UMassTestStaticCounterProcessor>());
		return true;
	}

	virtual bool TrySetUp() override
	{
		if (Super::TrySetUp() == false)
		{
			return false;
		}

		UE::Mass::FPhaseCoordinator& Coordinator = PhaseManager->GetPhaseCoordinator();
		const UE::Mass::FPhaseHandle PrePhysicsHandle = Coordinator.GetPhaseHandle(EMassProcessingPhase::PrePhysics);

		Coordinator.GetOnPhaseStart(PrePhysicsHandle).AddLambda([this](const float)
			{
				++PrePhysicsStartCount;
			});
		// the gate logs a production Warning for the first deferral it makes, which is this test's PASS path
		GetTestRunner().AddExpectedError(TEXT("is still executing - deferring it"), EAutomationExpectedErrorFlags::Contains, -1);

		Coordinator.GetOnPhaseEnd(PrePhysicsHandle).AddLambda([this](const float DeltaSeconds)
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

		return true;
	}

	virtual bool Update() override
	{
		if (bSetUpComplete == false)
		{
			return true;
		}
		Super::Update();
		FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
		return TickIndex >= 2;
	}

	virtual void VerifyLatentResults() override
	{
		Super::VerifyLatentResults();
		FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);

		// the chain has to advance at all...
		AITEST_TRUE_LATENT("The self-chaining phase is expected to have executed several extra times"
			, PrePhysicsStartCount >= TickIndex + 1 + 3);
		// ...but only by one execution per pending request per driver-reached boundary: three ticks of six boundaries each cannot legitimately reach
		// even half the request budget, while a chain advancing at its own boundaries burns the whole budget within the first tick
		AITEST_TRUE_LATENT("The self-chain is expected to advance only at driver-reached boundaries"
			, PrePhysicsStartCount <= 40);

		bool bAllRequestEventsResolved = RequestEvents.Num() > 0;
		for (const FGraphEventRef& RequestEvent : RequestEvents)
		{
			bAllRequestEventsResolved = bAllRequestEventsResolved && RequestEvent->IsComplete();
		}
		AITEST_TRUE_LATENT("Every chained request's completion event is expected to have resolved", bAllRequestEventsResolved);
	}
};
IMPLEMENT_AI_LATENT_TEST(FSamePhaseChainBoundTest, "System.Mass.ProcessingPhases.SamePhaseChainBound");

/**
 * A blocking execution (the processing queue on with EBlockMainThread::Yes, which is also the shape of every drained or followed-up request)
 * runs the phase to completion inside the ExecutePhase call, and the coordinator promises the caller's completion event covers the phase's work.
 * That promise is only worth anything if the event is resolvable the moment the call returns:
 * a waiter that checks it right after (a chained request's signal, a same-tick test verification) must not need a worker thread to run first.
 * Driven directly from the game thread rather than through the tick-task fixture, so nothing but the call itself can resolve the event.
 */
struct FBlockingExecutionCompletesEventInlineTest : FReportingPhasesTestBase
{
	using Super = FReportingPhasesTestBase;

	TGuardConsoleVariable<bool> ForcedProcessingQueue{ TEXT("mass.UseProcessingQueue"), true };
	TGuardConsoleVariable<bool> ForcedFullyParallel{ TEXT("mass.FullyParallel"), true };

	/** Enough repetitions that a worker winning the sub-microsecond race on most of them still leaves the leak visible. */
	static constexpr int32 NumExecutions = 256;
	int32 NumIncompleteOnReturn = 0;
	int32 PrePhysicsEndCount = 0;

	virtual bool PopulatePhasesConfig() override
	{
		// a processor keeps the execution on the real processing-queue path rather than the empty-phase shortcut
		PhasesConfig[int32(EMassProcessingPhase::PrePhysics)].ProcessorCDOs.Add(GetMutableDefault<UMassTestStaticCounterProcessor>());
		return true;
	}

	virtual bool TrySetUp() override
	{
		if (Super::TrySetUp() == false)
		{
			return false;
		}

		PhaseManager->SetBlockMainThreadDuringProcessing(true);

		UE::Mass::FPhaseCoordinator& Coordinator = PhaseManager->GetPhaseCoordinator();
		Coordinator.GetOnPhaseEnd(Coordinator.GetPhaseHandle(EMassProcessingPhase::PrePhysics)).AddLambda([this](const float)
			{
				++PrePhysicsEndCount;
			});
		return true;
	}

	virtual bool Update() override
	{
		if (bSetUpComplete == false)
		{
			return true;
		}

		UE::Mass::FPhaseCoordinator& Coordinator = PhaseManager->GetPhaseCoordinator();
		const UE::Mass::FPhaseHandle PrePhysicsHandle = Coordinator.GetPhaseHandle(EMassProcessingPhase::PrePhysics);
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
		return true;
	}

	virtual void VerifyLatentResults() override
	{
		Super::VerifyLatentResults();
		AITEST_EQUAL_LATENT("Every blocking execution is expected to have run the phase to completion within the call", PrePhysicsEndCount, NumExecutions);
		AITEST_EQUAL_LATENT("A blocking execution's completion event is expected to be complete when ExecutePhase returns", NumIncompleteOnReturn, 0);
	}
};
IMPLEMENT_AI_LATENT_TEST(FBlockingExecutionCompletesEventInlineTest, "System.Mass.ProcessingPhases.BlockingExecutionCompletesEventInline");

/**
 * ExecutePhaseDeferred is documented callable from any thread;
 * every other call site in this suite is a game-thread phase delegate.
 * This one requests from a worker task, then drives the canonical phases and expects the request to execute at the first boundary.
 */
struct FCustomPhaseWorkerThreadRequestTest : FReportingPhasesTestBase
{
	using Super = FReportingPhasesTestBase;

	UE::Mass::FPhaseHandle CustomPhaseHandle;

	virtual bool PopulatePhasesConfig() override
	{
		return true;
	}

	virtual bool TrySetUp() override
	{
		if (Super::TrySetUp() == false)
		{
			return false;
		}
		UMassTestStaticCounterProcessor::StaticCounter = 0;

		UE::Mass::FPhaseCoordinator& Coordinator = PhaseManager->GetPhaseCoordinator();
		UE::Mass::FPhaseDescriptor CustomPhase;
		CustomPhase.Name = TEXT("TestWorkerRequestedPhase");
		CustomPhase.SeedProcessors.Add(GetMutableDefault<UMassTestStaticCounterProcessor>());
		CustomPhaseHandle = Coordinator.RegisterPhase(CustomPhase);
		return CustomPhaseHandle.IsValid();
	}

	virtual bool Update() override
	{
		if (bSetUpComplete == false)
		{
			return true;
		}
		// the request is made off the game thread and has to be in the queue before the phases run
		const FGraphEventRef RequestEvent = FFunctionGraphTask::CreateAndDispatchWhenReady([this]()
			{
				PhaseManager->GetPhaseCoordinator().ExecutePhaseDeferred(CustomPhaseHandle);
			}, TStatId(), nullptr, ENamedThreads::AnyThread);
		FTaskGraphInterface::Get().WaitUntilTaskCompletes(RequestEvent);

		Super::Update();
		return TickIndex >= 2;
	}

	virtual void VerifyLatentResults() override
	{
		Super::VerifyLatentResults();
		AITEST_EQUAL_LATENT("A worker-thread request is expected to execute at the next boundary, once per request"
			, UMassTestStaticCounterProcessor::StaticCounter, TickIndex + 1);
	}
};
IMPLEMENT_AI_LATENT_TEST(FCustomPhaseWorkerThreadRequestTest, "System.Mass.ProcessingPhases.CustomPhaseWorkerThreadRequest");

/**
 * The name-overrides-enum rule in one place.
 * GetResolvedProcessingPhase maps a declared well-known name to its enum value (regardless of the configured ProcessingPhase) and any other name to MAX.
 * AppendDeclaredProcessors matches on the declared name gated by the auto-register flag, deduplicating against seeds already present.
 */
struct FDeclaredPhaseResolutionTest : FAITestBase
{
	virtual bool InstantTest() override
	{
		UMassTestProcessor_A* Processor = NewObject<UMassTestProcessor_A>(GetTransientPackage());

		AITEST_EQUAL("With no declared name the configured enum is expected to resolve as-is"
			, static_cast<int32>(Processor->GetResolvedProcessingPhase()), static_cast<int32>(EMassProcessingPhase::PrePhysics));

		Processor->SetProcessingPhaseName(TEXT("DuringPhysics"));
		AITEST_EQUAL("A declared well-known name is expected to override the configured enum"
			, static_cast<int32>(Processor->GetResolvedProcessingPhase()), static_cast<int32>(EMassProcessingPhase::DuringPhysics));

		Processor->SetProcessingPhaseName(TEXT("TestOnlyCustomPhase"));
		AITEST_EQUAL("A declared name that is not a well-known phase is expected to resolve to MAX"
			, static_cast<int32>(Processor->GetResolvedProcessingPhase()), static_cast<int32>(EMassProcessingPhase::MAX));

		Processor->SetProcessingPhaseName(TEXT("MAX"));
		AITEST_EQUAL("The MAX sentinel's own entry name is expected to resolve to MAX, not to a phase"
			, static_cast<int32>(Processor->GetResolvedProcessingPhase()), static_cast<int32>(EMassProcessingPhase::MAX));

		Processor->SetProcessingPhaseName(TEXT("TestOnlyCustomPhase"));
		const TArray<TObjectPtr<UMassProcessor>> CandidateCDOs = { Processor, nullptr };

		UE::Mass::FPhaseDescriptor Descriptor;
		Descriptor.Name = TEXT("TestOnlyCustomPhase");
		UE::Mass::Settings::AppendDeclaredProcessors(CandidateCDOs, Descriptor);
		AITEST_EQUAL("A non-auto-registering processor is expected to be left out of declared membership"
			, Descriptor.SeedProcessors.Num(), 0);

		Processor->SetAutoRegisterForTests(true);
		UE::Mass::Settings::AppendDeclaredProcessors(CandidateCDOs, Descriptor);
		AITEST_EQUAL("An auto-registering processor declaring the descriptor's name is expected to get appended"
			, Descriptor.SeedProcessors.Num(), 1);

		UE::Mass::Settings::AppendDeclaredProcessors(CandidateCDOs, Descriptor);
		AITEST_EQUAL("Re-resolving against the same candidates is expected to not duplicate the seed"
			, Descriptor.SeedProcessors.Num(), 1);

		UE::Mass::FPhaseDescriptor OtherDescriptor;
		OtherDescriptor.Name = TEXT("SomeOtherPhase");
		UE::Mass::Settings::AppendDeclaredProcessors(CandidateCDOs, OtherDescriptor);
		AITEST_EQUAL("A descriptor whose name nothing declares is expected to stay seedless"
			, OtherDescriptor.SeedProcessors.Num(), 0);

		return true;
	}
};
IMPLEMENT_AI_INSTANT_TEST(FDeclaredPhaseResolutionTest, "System.Mass.ProcessingPhases.DeclaredPhaseResolution");

/**
 * Declarative membership end to end: a CDO declaring a phase name (via the settings' processor list) joins the phase at
 * RegisterDeclaredPhase without being named in the descriptor, and a later Initialize re-resolves the membership - after
 * the declaration is withdrawn, the re-resolved phase runs empty, matching the settings-change cadence base phases get.
 */
struct FDeclaredMembershipRegistrationTest : FReportingPhasesTestBase
{
	using Super = FReportingPhasesTestBase;

	static constexpr const TCHAR* DeclaredPhaseName = TEXT("TestDeclaredCounterPhase");

	UE::Mass::FPhaseHandle DeclaredPhaseHandle;
	bool bHandleSurvivedReinitialize = false;
	bool bAddedCounterCDOToSettings = false;
	int32 CounterAfterFirstFrame = -1;

	virtual bool PopulatePhasesConfig() override
	{
		return true;
	}

	virtual bool TrySetUp() override
	{
		if (Super::TrySetUp() == false)
		{
			return false;
		}
		UMassTestStaticCounterProcessor::StaticCounter = 0;

		// route the counter CDO through the settings' processor list, the same table production processors are swept into;
		// SetShouldAutoRegisterWithGlobalList would persist the flag to DefaultMass.ini in editor builds
		UMassTestStaticCounterProcessor* CounterCDO = GetMutableDefault<UMassTestStaticCounterProcessor>();
		CounterCDO->SetProcessingPhaseName(DeclaredPhaseName);
		CounterCDO->SetAutoRegisterForTests(true);
		TArray<TObjectPtr<UMassProcessor>>& SettingsCDOs = GetMutableDefault<UMassEntitySettings>()->ProcessorCDOs;
		bAddedCounterCDOToSettings = (SettingsCDOs.Contains(CounterCDO) == false);
		SettingsCDOs.AddUnique(CounterCDO);

		UE::Mass::FPhaseDescriptor Descriptor;
		Descriptor.Name = DeclaredPhaseName;
		DeclaredPhaseHandle = PhaseManager->RegisterDeclaredPhase(Descriptor);
		return true;
	}

	virtual void TearDown() override
	{
		UMassTestStaticCounterProcessor* CounterCDO = GetMutableDefault<UMassTestStaticCounterProcessor>();
		CounterCDO->SetProcessingPhaseName(FName());
		CounterCDO->SetAutoRegisterForTests(false);
		if (bAddedCounterCDOToSettings)
		{
			GetMutableDefault<UMassEntitySettings>()->ProcessorCDOs.Remove(CounterCDO);
		}
		Super::TearDown();
	}

	virtual bool Update() override
	{
		if (bSetUpComplete == false)
		{
			return true;
		}
		if (TickIndex == 0)
		{
			// between executions (the base Update just waited out the previous frame): withdraw the declaration
			// and reinitialize - the re-resolution has to leave the phase registered but seedless
			if (CompletionEvent.IsValid())
			{
				CompletionEvent->Wait();
			}
			CounterAfterFirstFrame = UMassTestStaticCounterProcessor::StaticCounter;
			GetMutableDefault<UMassTestStaticCounterProcessor>()->SetAutoRegisterForTests(false);
			PhaseManager->Initialize(*World, PhasesConfig);
			bHandleSurvivedReinitialize = (PhaseManager->GetPhaseCoordinator().FindPhaseByName(DeclaredPhaseName) == DeclaredPhaseHandle);
		}
		Super::Update();
		if (DeclaredPhaseHandle.IsValid())
		{
			const FGraphEventArray Prerequisites = { CompletionEvent };
			CompletionEvent = TGraphTask<FCustomPhaseTickTask>::CreateTask(&Prerequisites)
				.ConstructAndDispatchWhenReady(PhaseManager.ToSharedRef(), DeclaredPhaseHandle, DeltaTime);
		}
		return TickIndex >= 2;
	}

	virtual void VerifyLatentResults() override
	{
		Super::VerifyLatentResults();
		AITEST_TRUE_LATENT("Registering a declared phase is expected to succeed", DeclaredPhaseHandle.IsValid());
		AITEST_EQUAL_LATENT("The declared CDO is expected to have run with the phase's first frame despite not being named in the descriptor"
			, CounterAfterFirstFrame, 1);
		AITEST_TRUE_LATENT("The declared phase's handle is expected to survive reinitialization", bHandleSurvivedReinitialize);
		AITEST_EQUAL_LATENT("After the declaration got withdrawn and the manager reinitialized, the phase is expected to have run empty"
			, UMassTestStaticCounterProcessor::StaticCounter, 1);
	}
};
IMPLEMENT_AI_LATENT_TEST(FDeclaredMembershipRegistrationTest, "System.Mass.ProcessingPhases.DeclaredMembershipRegistration");

/**
 * The manager's dynamic path applies the name-overrides-enum rule: a processor declaring a registered custom phase's name
 * lands there and not in its configured (class-default) ProcessingPhase, and a declaration nothing registered is a
 * diagnosed no-op rather than a silent fallback to the enum.
 */
struct FDeclaredDynamicProcessorRoutingTest : FReportingPhasesTestBase
{
	using Super = FReportingPhasesTestBase;

	UE::Mass::FPhaseHandle CustomPhaseHandle;
	TStrongObjectPtr<UMassTestProcessor_A> DeclaredProcessor;
	TStrongObjectPtr<UMassTestProcessor_B> UnresolvableProcessor;
	bool bDeclaredRegisterAccepted = false;
	bool bUnresolvableRegisterRejected = false;
	int32 DeclaredRunCount = 0;

	virtual bool PopulatePhasesConfig() override
	{
		return true;
	}

	virtual bool TrySetUp() override
	{
		if (Super::TrySetUp() == false)
		{
			return false;
		}

		UE::Mass::FPhaseDescriptor Descriptor;
		Descriptor.Name = TEXT("TestDeclaredRoutingPhase");
		CustomPhaseHandle = PhaseManager->GetPhaseCoordinator().RegisterPhase(Descriptor);

		DeclaredProcessor = TStrongObjectPtr<UMassTestProcessor_A>(NewObject<UMassTestProcessor_A>(GetTransientPackage()));
		DeclaredProcessor->ExecutionFunction = [this](FMassEntityManager&, FMassExecutionContext&)
		{
			++DeclaredRunCount;
		};
		// ProcessingPhase stays at its class default (PrePhysics) on purpose - the declared name has to win
		DeclaredProcessor->SetProcessingPhaseName(Descriptor.Name);
		bDeclaredRegisterAccepted = PhaseManager->RegisterDynamicProcessor(*DeclaredProcessor);

		GetTestRunner().AddExpectedError(TEXT("which is not registered"), EAutomationExpectedErrorFlags::Contains, -1);
		GetTestRunner().AddExpectedError(TEXT("has no registration with this manager"), EAutomationExpectedErrorFlags::Contains, -1);

		UnresolvableProcessor = TStrongObjectPtr<UMassTestProcessor_B>(NewObject<UMassTestProcessor_B>(GetTransientPackage()));
		UnresolvableProcessor->ExecutionFunction = [this](FMassEntityManager&, FMassExecutionContext&)
		{
			++DeclaredRunCount;
		};
		UnresolvableProcessor->SetProcessingPhaseName(TEXT("TestLateRegisteredPhase"));
		bUnresolvableRegisterRejected = (PhaseManager->RegisterDynamicProcessor(*UnresolvableProcessor) == false);

		return true;
	}

	virtual bool Update() override
	{
		if (bSetUpComplete == false)
		{
			return true;
		}
		if (TickIndex == 1)
		{
			// between frames, the two unregister asymmetries: the declared processor's name is changed to something unregistered
			// before its unregister (the record carries the removal), the rejected processor's name is registered before its
			// unregister (no record, so a warning-logged no-op rather than a forward into the coordinator's checkf)
			if (CompletionEvent.IsValid())
			{
				CompletionEvent->Wait();
			}
			DeclaredProcessor->SetProcessingPhaseName(TEXT("TestRenamedAwayPhase"));
			PhaseManager->UnregisterDynamicProcessor(*DeclaredProcessor);

			UE::Mass::FPhaseDescriptor LateDescriptor;
			LateDescriptor.Name = TEXT("TestLateRegisteredPhase");
			PhaseManager->GetPhaseCoordinator().RegisterPhase(LateDescriptor);
			PhaseManager->UnregisterDynamicProcessor(*UnresolvableProcessor);
		}
		Super::Update();
		// canonical phases run every frame; the custom phase on frames 1 and 2 - a processor misrouted to
		// PrePhysics would overshoot the expected count, and one surviving its unregister would too
		if (TickIndex >= 1 && CustomPhaseHandle.IsValid())
		{
			const FGraphEventArray Prerequisites = { CompletionEvent };
			CompletionEvent = TGraphTask<FCustomPhaseTickTask>::CreateTask(&Prerequisites)
				.ConstructAndDispatchWhenReady(PhaseManager.ToSharedRef(), CustomPhaseHandle, DeltaTime);
		}
		return TickIndex >= 2;
	}

	virtual void VerifyLatentResults() override
	{
		Super::VerifyLatentResults();
		AITEST_TRUE_LATENT("Registering the routing test's custom phase is expected to succeed", CustomPhaseHandle.IsValid());
		AITEST_TRUE_LATENT("Registering the name-declaring processor is expected to report acceptance", bDeclaredRegisterAccepted);
		AITEST_TRUE_LATENT("Registering a processor declaring an unregistered phase is expected to report rejection", bUnresolvableRegisterRejected);
		AITEST_EQUAL_LATENT("The name-declaring processor is expected to have run with the custom phase only - once, not once per canonical frame"
			, DeclaredRunCount, 1);
	}
};
IMPLEMENT_AI_LATENT_TEST(FDeclaredDynamicProcessorRoutingTest, "System.Mass.ProcessingPhases.DeclaredDynamicProcessorRouting");

/**
 * SetPhaseSeedProcessors replaces an appended phase's seeds wholesale between executions: a seedless phase picks up a seed
 * and runs it, a subsequent replacement with an empty set silences it again, and the primitive rejects base phases and
 * invalid handles.
 */
struct FSetPhaseSeedProcessorsTest : FReportingPhasesTestBase
{
	using Super = FReportingPhasesTestBase;

	UE::Mass::FPhaseHandle CustomPhaseHandle;
	bool bBasePhaseRejected = false;
	bool bInvalidHandleRejected = false;
	int32 CounterAfterSeedlessFrame = -1;
	int32 CounterAfterSeededFrame = -1;

	virtual bool PopulatePhasesConfig() override
	{
		return true;
	}

	virtual bool TrySetUp() override
	{
		if (Super::TrySetUp() == false)
		{
			return false;
		}
		UMassTestStaticCounterProcessor::StaticCounter = 0;

		UE::Mass::FPhaseCoordinator& Coordinator = PhaseManager->GetPhaseCoordinator();
		UE::Mass::FPhaseDescriptor Descriptor;
		Descriptor.Name = TEXT("TestSeedSwapPhase");
		CustomPhaseHandle = Coordinator.RegisterPhase(Descriptor);

		BeginTestableEnsureScope();
		GetTestRunner().AddExpectedError(TEXT("base phases get their seeds from Initialize"), EAutomationExpectedErrorFlags::Contains, -1);
		GetTestRunner().AddExpectedError(TEXT("called with an invalid phase handle"), EAutomationExpectedErrorFlags::Contains, -1);

		bBasePhaseRejected = (Coordinator.SetPhaseSeedProcessors(Coordinator.GetPhaseHandle(EMassProcessingPhase::PrePhysics), {}) == false);
		bInvalidHandleRejected = (Coordinator.SetPhaseSeedProcessors(UE::Mass::FPhaseHandle(), {}) == false);
		return true;
	}

	virtual bool Update() override
	{
		if (bSetUpComplete == false)
		{
			return true;
		}
		// the base Update waits out the previous frame before dispatching the next, so this runs between executions
		if (CompletionEvent.IsValid())
		{
			CompletionEvent->Wait();
		}
		UE::Mass::FPhaseCoordinator& Coordinator = PhaseManager->GetPhaseCoordinator();
		if (TickIndex == 0)
		{
			CounterAfterSeedlessFrame = UMassTestStaticCounterProcessor::StaticCounter;
			UMassProcessor* CounterCDO = GetMutableDefault<UMassTestStaticCounterProcessor>();
			Coordinator.SetPhaseSeedProcessors(CustomPhaseHandle, MakeArrayView(&CounterCDO, 1));
		}
		else if (TickIndex == 1)
		{
			CounterAfterSeededFrame = UMassTestStaticCounterProcessor::StaticCounter;
			Coordinator.SetPhaseSeedProcessors(CustomPhaseHandle, {});
		}
		Super::Update();
		if (CustomPhaseHandle.IsValid())
		{
			const FGraphEventArray Prerequisites = { CompletionEvent };
			CompletionEvent = TGraphTask<FCustomPhaseTickTask>::CreateTask(&Prerequisites)
				.ConstructAndDispatchWhenReady(PhaseManager.ToSharedRef(), CustomPhaseHandle, DeltaTime);
		}
		return TickIndex >= 2;
	}

	virtual void VerifyLatentResults() override
	{
		Super::VerifyLatentResults();
		AITEST_TRUE_LATENT("Registering the seed-swap test's custom phase is expected to succeed", CustomPhaseHandle.IsValid());
		AITEST_TRUE_LATENT("Replacing a base phase's seeds is expected to get rejected", bBasePhaseRejected);
		AITEST_TRUE_LATENT("Replacing seeds through an invalid handle is expected to get rejected", bInvalidHandleRejected);
		AITEST_EQUAL_LATENT("The phase is expected to have run its first frame seedless", CounterAfterSeedlessFrame, 0);
		AITEST_EQUAL_LATENT("The replacement seed is expected to have run with the following frame", CounterAfterSeededFrame, 1);
		AITEST_EQUAL_LATENT("Replacing the seeds with an empty set is expected to silence the phase again"
			, UMassTestStaticCounterProcessor::StaticCounter, 1);
	}
};
IMPLEMENT_AI_LATENT_TEST(FSetPhaseSeedProcessorsTest, "System.Mass.ProcessingPhases.SetPhaseSeedProcessors");

/**
 * The dynamic-processor path applies the same per-world execution-flags filter the seed path gets: a processor whose flags
 * exclude the test world's execution mode never joins the graph (logged, not asserted), and unregistering it afterwards is
 * a quiet no-op instead of the not-found checkf.
 */
struct FDynamicProcessorExecutionFlagsFilterTest : FReportingPhasesTestBase
{
	using Super = FReportingPhasesTestBase;

	TStrongObjectPtr<UMassTestProcessor_A> ServerOnlyProcessor;
	int32 RunCount = 0;

	virtual bool PopulatePhasesConfig() override
	{
		return true;
	}

	virtual bool TrySetUp() override
	{
		if (Super::TrySetUp() == false)
		{
			return false;
		}

		ServerOnlyProcessor = TStrongObjectPtr<UMassTestProcessor_A>(NewObject<UMassTestProcessor_A>(GetTransientPackage()));
		ServerOnlyProcessor->ExecutionFunction = [this](FMassEntityManager&, FMassExecutionContext&)
		{
			++RunCount;
		};
		// the test worlds run standalone, so server-only flags exclude this world's execution mode
		ServerOnlyProcessor->SetExecutionFlags(EProcessorExecutionFlags::Server);

		UE::Mass::FPhaseCoordinator& Coordinator = PhaseManager->GetPhaseCoordinator();
		Coordinator.RegisterDynamicProcessor(*ServerOnlyProcessor, Coordinator.GetPhaseHandle(EMassProcessingPhase::PrePhysics));
		return true;
	}

	virtual bool Update() override
	{
		if (bSetUpComplete == false)
		{
			return true;
		}
		if (TickIndex == 0)
		{
			// the filtered registration was applied with the previous frame's first phase; the unregister queued here
			// takes the quiet-no-op path when the next frame drains it
			if (CompletionEvent.IsValid())
			{
				CompletionEvent->Wait();
			}
			UE::Mass::FPhaseCoordinator& Coordinator = PhaseManager->GetPhaseCoordinator();
			Coordinator.UnregisterDynamicProcessor(*ServerOnlyProcessor, Coordinator.GetPhaseHandle(EMassProcessingPhase::PrePhysics));
		}
		Super::Update();
		return TickIndex >= 2;
	}

	virtual void VerifyLatentResults() override
	{
		Super::VerifyLatentResults();
		AITEST_EQUAL_LATENT("A dynamic processor whose execution flags exclude this world is expected to never run", RunCount, 0);
		// the run count alone cannot distinguish the registration-time filter from the graph build's own
		// flag gate - staying uninitialized is what only the former delivers
		AITEST_FALSE_LATENT("The filtered processor is expected to have been left uninitialized, not just unscheduled"
			, ServerOnlyProcessor->IsInitialized());
	}
};
IMPLEMENT_AI_LATENT_TEST(FDynamicProcessorExecutionFlagsFilterTest, "System.Mass.ProcessingPhases.DynamicProcessorExecutionFlagsFilter");

/**
 * Concurrency groups, formation and execution: RegisterPhaseGroup merges appended phases into one executable
 * slot - executing the group's handle runs every member's processors and broadcasts every member's events in
 * member order at the group's start and boundary - while each formation rule rejects with an invalid handle,
 * grouped members refuse ordering edges and standalone execution, and a deferred request naming a member
 * discards quietly.
 */
struct FPhaseGroupFormationAndExecutionTest : FReportingPhasesTestBase
{
	using Super = FReportingPhasesTestBase;

	/** Pinned so the event-order assertion covers the feature's own path (queue + OnParallelExecutionDone), whatever the ambient CVar state. */
	TGuardConsoleVariable<bool> ForcedProcessingQueue{ TEXT("mass.UseProcessingQueue"), true };
	TGuardConsoleVariable<bool> ForcedFullyParallel{ TEXT("mass.FullyParallel"), true };

	UE::Mass::FPhaseHandle MemberA;
	UE::Mass::FPhaseHandle MemberB;
	UE::Mass::FPhaseHandle GroupHandle;
	UE::Mass::FPhaseHandle LonePhase;
	TStrongObjectPtr<UMassTestProcessor_A> ProcessorA;
	TStrongObjectPtr<UMassTestProcessor_B> ProcessorB;
	int32 RunCountA = 0;
	int32 RunCountB = 0;
	TArray<FName> FirstExecutionEvents;
	bool bGroupHandleIsGroup = false;
	bool bBasePhaseMemberRejected = false;
	bool bSingleThreadedMemberRejected = false;
	bool bContractualFlushMemberRejected = false;
	bool bCustomHostMemberRejected = false;
	bool bOwningGroupQueryable = false;
	bool bEdgeCarryingMemberRejected = false;
	bool bEdgeSubjectMemberRejected = false;
	bool bGroupedSubjectOrderingRejected = false;
	bool bDuplicateMemberRejected = false;
	bool bDoubleMembershipRejected = false;
	bool bNestedGroupRejected = false;
	bool bSeedClassCollisionRejected = false;
	bool bGroupedOrderingRejected = false;
	int32 QuietDiscardsBefore = 0;
	int32 QuietDiscardsAfter = 0;

	virtual bool PopulatePhasesConfig() override
	{
		// canonical phases run empty - only the group under test hosts processors
		return true;
	}

	virtual bool TrySetUp() override
	{
		if (Super::TrySetUp() == false)
		{
			return false;
		}
		UE::Mass::FPhaseCoordinator& Coordinator = PhaseManager->GetPhaseCoordinator();

		ProcessorA = TStrongObjectPtr<UMassTestProcessor_A>(NewObject<UMassTestProcessor_A>(GetTransientPackage()));
		ProcessorA->ExecutionFunction = [this](FMassEntityManager&, FMassExecutionContext&) { ++RunCountA; };
		ProcessorB = TStrongObjectPtr<UMassTestProcessor_B>(NewObject<UMassTestProcessor_B>(GetTransientPackage()));
		ProcessorB->ExecutionFunction = [this](FMassEntityManager&, FMassExecutionContext&) { ++RunCountB; };

		// the counting processors register as dynamics: seeds get runtime-copied at graph build, and a copy
		// does not carry the test's ExecutionFunction
		UE::Mass::FPhaseDescriptor DescriptorA;
		DescriptorA.Name = TEXT("TestGroupMemberA");
		MemberA = Coordinator.RegisterPhase(DescriptorA);
		Coordinator.RegisterDynamicProcessor(*ProcessorA, MemberA);

		UE::Mass::FPhaseDescriptor DescriptorB;
		DescriptorB.Name = TEXT("TestGroupMemberB");
		MemberB = Coordinator.RegisterPhase(DescriptorB);
		Coordinator.RegisterDynamicProcessor(*ProcessorB, MemberB);

		UE::Mass::FPhaseDescriptor LoneDescriptor;
		LoneDescriptor.Name = TEXT("TestGroupLonePhase");
		LonePhase = Coordinator.RegisterPhase(LoneDescriptor);

		UE::Mass::FPhaseDescriptor SingleThreadedDescriptor;
		SingleThreadedDescriptor.Name = TEXT("TestGroupSingleThreaded");
		SingleThreadedDescriptor.bRunInParallelMode = false;
		const UE::Mass::FPhaseHandle SingleThreadedPhase = Coordinator.RegisterPhase(SingleThreadedDescriptor);

		UE::Mass::FPhaseDescriptor ContractualFlushDescriptor;
		ContractualFlushDescriptor.Name = TEXT("TestGroupContractualFlush");
		ContractualFlushDescriptor.bBoundaryFlushIsContractual = true;
		const UE::Mass::FPhaseHandle ContractualFlushPhase = Coordinator.RegisterPhase(ContractualFlushDescriptor);

		UE::Mass::FPhaseDescriptor CustomHostDescriptor;
		CustomHostDescriptor.Name = TEXT("TestGroupCustomHost");
		CustomHostDescriptor.GroupClass = UMassCompositeProcessor::StaticClass();
		const UE::Mass::FPhaseHandle CustomHostPhase = Coordinator.RegisterPhase(CustomHostDescriptor);

		// two phases seeding the same exact class, for the cross-member collision rule; never executed
		UE::Mass::FPhaseDescriptor CollidingDescriptor;
		CollidingDescriptor.Name = TEXT("TestGroupSeedCollision");
		CollidingDescriptor.SeedProcessors.Add(NewObject<UMassTestProcessor_C>(GetTransientPackage()));
		const UE::Mass::FPhaseHandle CollidingPhase = Coordinator.RegisterPhase(CollidingDescriptor);
		UE::Mass::FPhaseDescriptor SecondCollidingDescriptor;
		SecondCollidingDescriptor.Name = TEXT("TestGroupSeedCollisionPeer");
		SecondCollidingDescriptor.SeedProcessors.Add(NewObject<UMassTestProcessor_C>(GetTransientPackage()));
		const UE::Mass::FPhaseHandle SecondCollidingPhase = Coordinator.RegisterPhase(SecondCollidingDescriptor);

		Coordinator.GetOnPhaseStart(MemberA).AddLambda([this](const float) { FirstExecutionEvents.Add(TEXT("A_start")); });
		Coordinator.GetOnPhaseStart(MemberB).AddLambda([this](const float) { FirstExecutionEvents.Add(TEXT("B_start")); });
		Coordinator.GetOnPhaseEnd(MemberA).AddLambda([this](const float) { FirstExecutionEvents.Add(TEXT("A_end")); });
		Coordinator.GetOnPhaseEnd(MemberB).AddLambda([this](const float) { FirstExecutionEvents.Add(TEXT("B_end")); });

		BeginTestableEnsureScope();
		// Occurrences 0 = "seen at least once": each expectation verifies its rejection actually fired, rather
		// than merely suppressing the message
		GetTestRunner().AddExpectedError(TEXT("base phases cannot join groups"), EAutomationExpectedErrorFlags::Contains, 0);
		GetTestRunner().AddExpectedError(TEXT("is registered single-threaded"), EAutomationExpectedErrorFlags::Contains, 0);
		GetTestRunner().AddExpectedError(TEXT("declares its boundary flush contractual"), EAutomationExpectedErrorFlags::Contains, 0);
		GetTestRunner().AddExpectedError(TEXT("registered a custom host class"), EAutomationExpectedErrorFlags::Contains, 0);
		GetTestRunner().AddExpectedError(TEXT("carries ordering edges"), EAutomationExpectedErrorFlags::Contains, 0);
		GetTestRunner().AddExpectedError(TEXT("duplicate member handle"), EAutomationExpectedErrorFlags::Contains, 0);
		GetTestRunner().AddExpectedError(TEXT("already belongs to a group"), EAutomationExpectedErrorFlags::Contains, 0);
		GetTestRunner().AddExpectedError(TEXT("groups cannot nest"), EAutomationExpectedErrorFlags::Contains, 0);
		GetTestRunner().AddExpectedError(TEXT("appears in two members"), EAutomationExpectedErrorFlags::Contains, 0);
		GetTestRunner().AddExpectedError(TEXT("grouped phases carry no ordering edges"), EAutomationExpectedErrorFlags::Contains, 0);
		GetTestRunner().AddExpectedError(TEXT("belongs to a group and executes only through it"), EAutomationExpectedErrorFlags::Contains, 0);

		const UE::Mass::FPhaseHandle BasePhase = Coordinator.GetPhaseHandle(EMassProcessingPhase::PrePhysics);
		bBasePhaseMemberRejected = (Coordinator.RegisterPhaseGroup({ BasePhase }, TEXT("TestGroupOfBase")).IsValid() == false);
		bSingleThreadedMemberRejected =
			(Coordinator.RegisterPhaseGroup({ SingleThreadedPhase }, TEXT("TestGroupOfSingleThreaded")).IsValid() == false);
		bContractualFlushMemberRejected =
			(Coordinator.RegisterPhaseGroup({ ContractualFlushPhase }, TEXT("TestGroupOfContractual")).IsValid() == false);
		bCustomHostMemberRejected =
			(Coordinator.RegisterPhaseGroup({ CustomHostPhase }, TEXT("TestGroupOfCustomHosts")).IsValid() == false);
		bDuplicateMemberRejected =
			(Coordinator.RegisterPhaseGroup({ MemberA, MemberA }, TEXT("TestGroupOfDuplicates")).IsValid() == false);
		bSeedClassCollisionRejected =
			(Coordinator.RegisterPhaseGroup({ CollidingPhase, SecondCollidingPhase }, TEXT("TestGroupOfCollisions")).IsValid() == false);

		// an edge in either direction blocks membership; removed after each check so the real formation succeeds.
		// MemberA anchors an edge (caught by its own edge lists), MemberB subjects one (caught by the
		// reverse scan over the other slots' lists)
		Coordinator.AddPhaseOrdering(LonePhase, UE::Mass::EPhaseOrdering::After, MemberA);
		bEdgeCarryingMemberRejected = (Coordinator.RegisterPhaseGroup({ MemberA }, TEXT("TestGroupOfAnchors")).IsValid() == false);
		Coordinator.RemovePhaseOrdering(LonePhase, UE::Mass::EPhaseOrdering::After, MemberA);
		Coordinator.AddPhaseOrdering(MemberB, UE::Mass::EPhaseOrdering::After, LonePhase);
		bEdgeSubjectMemberRejected = (Coordinator.RegisterPhaseGroup({ MemberB }, TEXT("TestGroupOfSubjects")).IsValid() == false);
		Coordinator.RemovePhaseOrdering(MemberB, UE::Mass::EPhaseOrdering::After, LonePhase);

		GroupHandle = Coordinator.RegisterPhaseGroup({ MemberA, MemberB }, TEXT("TestGroup"));
		bGroupHandleIsGroup = Coordinator.IsGroupHandle(GroupHandle);
		if (GroupHandle.IsValid())
		{
			// the group's own event leads the members' at both boundaries: starts precede the graph, ends follow the flush
			Coordinator.GetOnPhaseStart(GroupHandle).AddLambda([this](const float) { FirstExecutionEvents.Add(TEXT("Group_start")); });
			Coordinator.GetOnPhaseEnd(GroupHandle).AddLambda([this](const float) { FirstExecutionEvents.Add(TEXT("Group_end")); });
		}

		bOwningGroupQueryable = (Coordinator.GetOwningGroup(MemberA) == GroupHandle)
			&& (Coordinator.GetOwningGroup(LonePhase).IsValid() == false)
			&& (Coordinator.GetOwningGroup(GroupHandle).IsValid() == false);
		bDoubleMembershipRejected = (Coordinator.RegisterPhaseGroup({ MemberA }, TEXT("TestSecondGroup")).IsValid() == false);
		bNestedGroupRejected = (Coordinator.RegisterPhaseGroup({ GroupHandle }, TEXT("TestGroupOfGroups")).IsValid() == false);
		bGroupedOrderingRejected = (Coordinator.AddPhaseOrdering(LonePhase, UE::Mass::EPhaseOrdering::After, MemberA) == false);
		bGroupedSubjectOrderingRejected = (Coordinator.AddPhaseOrdering(MemberA, UE::Mass::EPhaseOrdering::After, LonePhase) == false);

#if WITH_MASSENTITY_DEBUG
		QuietDiscardsBefore = Coordinator.DebugGetNumQuietRequestDiscards();
#endif
		// discards quietly at the next boundary; the standalone rejection below is the loud, direct-call variant
		Coordinator.ExecutePhaseDeferred(MemberA);
		return true;
	}

	virtual bool Update() override
	{
		if (bSetUpComplete == false)
		{
			return true;
		}
		Super::Update();
		if (GroupHandle.IsValid())
		{
			const FGraphEventArray Prerequisites = { CompletionEvent };
			CompletionEvent = TGraphTask<FCustomPhaseTickTask>::CreateTask(&Prerequisites)
				.ConstructAndDispatchWhenReady(PhaseManager.ToSharedRef(), GroupHandle, DeltaTime);
		}
		if (TickIndex == 1)
		{
			if (CompletionEvent.IsValid())
			{
				CompletionEvent->Wait();
			}
			UE::Mass::FPhaseCoordinator& Coordinator = PhaseManager->GetPhaseCoordinator();
			// the loud rejection: a member executes only through its group
			const FGraphEventRef MemberEvent = FGraphEvent::CreateGraphEvent();
			Coordinator.ExecutePhase(MemberA, DeltaTime, MemberEvent, ENamedThreads::GameThread);
			MemberEvent->DispatchSubsequents();
#if WITH_MASSENTITY_DEBUG
			QuietDiscardsAfter = Coordinator.DebugGetNumQuietRequestDiscards();
#endif
		}
		return TickIndex >= 2;
	}

	virtual void VerifyLatentResults() override
	{
		Super::VerifyLatentResults();
		AITEST_TRUE_LATENT("Forming a group of two appended phases is expected to succeed", GroupHandle.IsValid());
		AITEST_TRUE_LATENT("The formation's handle is expected to name a group", bGroupHandleIsGroup);
		AITEST_TRUE_LATENT("A base phase is expected to get rejected as a member", bBasePhaseMemberRejected);
		AITEST_TRUE_LATENT("A single-threaded phase is expected to get rejected as a member", bSingleThreadedMemberRejected);
		AITEST_TRUE_LATENT("A phase declaring its boundary flush contractual is expected to get rejected as a member"
			, bContractualFlushMemberRejected);
		AITEST_TRUE_LATENT("A phase registered with a custom host class is expected to get rejected as a member", bCustomHostMemberRejected);
		AITEST_TRUE_LATENT("GetOwningGroup is expected to answer the member direction and nothing else", bOwningGroupQueryable);
		AITEST_TRUE_LATENT("A phase carrying ordering edges is expected to get rejected as a member", bEdgeCarryingMemberRejected);
		AITEST_TRUE_LATENT("A phase subjecting an ordering edge is expected to get rejected as a member", bEdgeSubjectMemberRejected);
		AITEST_TRUE_LATENT("A duplicated member handle is expected to get rejected", bDuplicateMemberRejected);
		AITEST_TRUE_LATENT("A phase already in a group is expected to get rejected by a second formation", bDoubleMembershipRejected);
		AITEST_TRUE_LATENT("A group is expected to get rejected as a member of another group", bNestedGroupRejected);
		AITEST_TRUE_LATENT("Members seeding the same exact processor class are expected to get rejected", bSeedClassCollisionRejected);
		AITEST_TRUE_LATENT("An ordering edge with a grouped anchor is expected to get rejected", bGroupedOrderingRejected);
		AITEST_TRUE_LATENT("An ordering edge with a grouped subject is expected to get rejected", bGroupedSubjectOrderingRejected);
		AITEST_EQUAL_LATENT("Member A's processor is expected to have run once per group execution", RunCountA, 3);
		AITEST_EQUAL_LATENT("Member B's processor is expected to have run once per group execution", RunCountB, 3);
		AITEST_EQUAL_LATENT("Each of the three group executions is expected to broadcast the group's and both members' events"
			, FirstExecutionEvents.Num(), 18);
		if (FirstExecutionEvents.Num() >= 6)
		{
			const FString FirstSix = JoinNames(TConstArrayView<FName>(FirstExecutionEvents.GetData(), 6));
			AITEST_EQUAL_LATENT("Member events are expected in member order, the group's own event leading at both boundaries"
				, FirstSix, FString(TEXT("Group_start, A_start, B_start, Group_end, A_end, B_end")));
		}
#if WITH_MASSENTITY_DEBUG
		AITEST_EQUAL_LATENT("A deferred request naming a grouped member is expected to discard quietly"
			, QuietDiscardsAfter, QuietDiscardsBefore + 1);
#endif
	}
};
IMPLEMENT_AI_LATENT_TEST(FPhaseGroupFormationAndExecutionTest, "System.Mass.ProcessingPhases.PhaseGroupFormationAndExecution");

/**
 * Concurrency groups, membership lifecycle: a dynamic processor registered with a member executes through the
 * group's graph; a member removed from the group returns to standalone execution with a fresh graph while the
 * group keeps running the rest; AddPhaseToGroup routes the rejoined member back through the group's graph;
 * dissolving the group tombstones its slot and frees every member.
 */
struct FPhaseGroupMembershipLifecycleTest : FReportingPhasesTestBase
{
	using Super = FReportingPhasesTestBase;

	/** Pinned for the same reason as the formation test: the covered execution branch must not depend on ambient CVar state. */
	TGuardConsoleVariable<bool> ForcedProcessingQueue{ TEXT("mass.UseProcessingQueue"), true };
	TGuardConsoleVariable<bool> ForcedFullyParallel{ TEXT("mass.FullyParallel"), true };

	UE::Mass::FPhaseHandle MemberA;
	UE::Mass::FPhaseHandle MemberB;
	UE::Mass::FPhaseHandle GroupHandle;
	TStrongObjectPtr<UMassTestProcessor_A> ProcessorA;
	TStrongObjectPtr<UMassTestProcessor_B> ProcessorB;
	TStrongObjectPtr<UMassTestProcessor_C> DynamicProcessor;
	int32 RunCountA = 0;
	int32 RunCountB = 0;
	int32 DynamicRunCount = 0;
	int32 RunCountBWhenRemoved = 0;
	int32 RunCountBAtRejoin = 0;
	bool bMemberRemoved = false;
	bool bMemberRejoined = false;
	bool bDoubleJoinRejected = false;
	bool bGroupDissolved = false;
	bool bGroupHandleDeadAfterDissolve = false;
	bool bMemberListReflectsRejoin = false;
	bool bFreedMemberAcceptsOrdering = false;

	virtual bool PopulatePhasesConfig() override
	{
		return true;
	}

	virtual bool TrySetUp() override
	{
		if (Super::TrySetUp() == false)
		{
			return false;
		}
		UE::Mass::FPhaseCoordinator& Coordinator = PhaseManager->GetPhaseCoordinator();

		ProcessorA = TStrongObjectPtr<UMassTestProcessor_A>(NewObject<UMassTestProcessor_A>(GetTransientPackage()));
		ProcessorA->ExecutionFunction = [this](FMassEntityManager&, FMassExecutionContext&) { ++RunCountA; };
		ProcessorB = TStrongObjectPtr<UMassTestProcessor_B>(NewObject<UMassTestProcessor_B>(GetTransientPackage()));
		ProcessorB->ExecutionFunction = [this](FMassEntityManager&, FMassExecutionContext&) { ++RunCountB; };

		// dynamics rather than seeds: a seed's runtime copy would not carry the test's ExecutionFunction
		UE::Mass::FPhaseDescriptor DescriptorA;
		DescriptorA.Name = TEXT("TestLifecycleMemberA");
		MemberA = Coordinator.RegisterPhase(DescriptorA);
		Coordinator.RegisterDynamicProcessor(*ProcessorA, MemberA);

		UE::Mass::FPhaseDescriptor DescriptorB;
		DescriptorB.Name = TEXT("TestLifecycleMemberB");
		MemberB = Coordinator.RegisterPhase(DescriptorB);
		Coordinator.RegisterDynamicProcessor(*ProcessorB, MemberB);

		GroupHandle = Coordinator.RegisterPhaseGroup({ MemberA, MemberB }, TEXT("TestLifecycleGroup"));
		UMassTestStaticCounterProcessor::StaticCounter = 0;

		BeginTestableEnsureScope();
		// Occurrences 0 = "seen at least once": the expectation verifies the double-join rejection actually fired
		GetTestRunner().AddExpectedError(TEXT("already belongs to a group"), EAutomationExpectedErrorFlags::Contains, 0);

		// registered with the member, has to execute through the group's graph
		DynamicProcessor = TStrongObjectPtr<UMassTestProcessor_C>(NewObject<UMassTestProcessor_C>(GetTransientPackage()));
		DynamicProcessor->ExecutionFunction = [this](FMassEntityManager&, FMassExecutionContext&) { ++DynamicRunCount; };
		Coordinator.RegisterDynamicProcessor(*DynamicProcessor, MemberA);
		return true;
	}

	virtual bool Update() override
	{
		if (bSetUpComplete == false)
		{
			return true;
		}
		Super::Update();
		UE::Mass::FPhaseCoordinator& Coordinator = PhaseManager->GetPhaseCoordinator();
		if (TickIndex == 1)
		{
			if (CompletionEvent.IsValid())
			{
				CompletionEvent->Wait();
			}
			bMemberRemoved = Coordinator.RemovePhaseFromGroup(GroupHandle, MemberB);
			RunCountBWhenRemoved = RunCountB;
			// replacing a grouped member's seeds has to reach the group's graph - the one that executes them
			Coordinator.SetPhaseSeedProcessors(MemberA, { NewObject<UMassTestStaticCounterProcessor>(GetTransientPackage()) });
		}
		if (TickIndex == 2)
		{
			if (CompletionEvent.IsValid())
			{
				CompletionEvent->Wait();
			}
			RunCountBAtRejoin = RunCountB;
			bMemberRejoined = Coordinator.AddPhaseToGroup(GroupHandle, MemberB);
			bDoubleJoinRejected = (Coordinator.AddPhaseToGroup(GroupHandle, MemberA) == false);
		}
		if (GroupHandle.IsValid() && Coordinator.IsGroupHandle(GroupHandle))
		{
			const FGraphEventArray Prerequisites = { CompletionEvent };
			CompletionEvent = TGraphTask<FCustomPhaseTickTask>::CreateTask(&Prerequisites)
				.ConstructAndDispatchWhenReady(PhaseManager.ToSharedRef(), GroupHandle, DeltaTime);
		}
		// the freed member drives itself only on the removal frame - it rejoins the group the frame after
		if (TickIndex == 1 && bMemberRemoved)
		{
			const FGraphEventArray Prerequisites = { CompletionEvent };
			CompletionEvent = TGraphTask<FCustomPhaseTickTask>::CreateTask(&Prerequisites)
				.ConstructAndDispatchWhenReady(PhaseManager.ToSharedRef(), MemberB, DeltaTime);
		}
		if (TickIndex == 3)
		{
			if (CompletionEvent.IsValid())
			{
				CompletionEvent->Wait();
			}
#if WITH_MASSENTITY_DEBUG
			// pre-dissolve evidence the accessor can actually fail on: both members are back after B's rejoin
			bMemberListReflectsRejoin = (Coordinator.DebugGetGroupMemberIndices(GroupHandle).Num() == 2);
#else
			bMemberListReflectsRejoin = true;
#endif
			bGroupDissolved = Coordinator.UnregisterPhaseGroup(GroupHandle);
			bGroupHandleDeadAfterDissolve = (Coordinator.IsValidHandle(GroupHandle) == false);
			// the only direct evidence a member was freed rather than merely unreachable; removed at once so
			// the post-dissolve standalone dispatches below stay unchained
			bFreedMemberAcceptsOrdering = Coordinator.AddPhaseOrdering(MemberB, UE::Mass::EPhaseOrdering::After, MemberA);
			Coordinator.RemovePhaseOrdering(MemberB, UE::Mass::EPhaseOrdering::After, MemberA);
			// both members standalone again - one more execution each
			for (const UE::Mass::FPhaseHandle Handle : { MemberA, MemberB })
			{
				const FGraphEventArray Prerequisites = { CompletionEvent };
				CompletionEvent = TGraphTask<FCustomPhaseTickTask>::CreateTask(&Prerequisites)
					.ConstructAndDispatchWhenReady(PhaseManager.ToSharedRef(), Handle, DeltaTime);
			}
		}
		return TickIndex >= 4;
	}

	virtual void VerifyLatentResults() override
	{
		Super::VerifyLatentResults();
		AITEST_TRUE_LATENT("Forming the lifecycle group is expected to succeed", GroupHandle.IsValid());
		AITEST_TRUE_LATENT("Removing a member from the group is expected to succeed", bMemberRemoved);
		AITEST_TRUE_LATENT("Rejoining the removed member via AddPhaseToGroup is expected to succeed", bMemberRejoined);
		AITEST_TRUE_LATENT("AddPhaseToGroup is expected to reject a phase that is already a member", bDoubleJoinRejected);
		AITEST_TRUE_LATENT("Dissolving the group is expected to succeed", bGroupDissolved);
		AITEST_TRUE_LATENT("The dissolved group's handle is expected to fail validation", bGroupHandleDeadAfterDissolve);
		AITEST_TRUE_LATENT("The group is expected to report both members again ahead of the dissolve", bMemberListReflectsRejoin);
		AITEST_TRUE_LATENT("A freed member is expected to accept ordering edges again", bFreedMemberAcceptsOrdering);
		// tick 0 runs the group with A and B; tick 1 removes B then runs the group (A only, replaced seed) plus
		// B standalone; tick 2 rejoins B and runs the group with both; tick 3 runs the group with both once more,
		// then dissolves and runs both members standalone
		AITEST_EQUAL_LATENT("Member A's processor is expected to have run every tick - through the group, then standalone", RunCountA, 5);
		AITEST_EQUAL_LATENT("Member B's processor is expected to have run every tick - grouped, standalone, regrouped, standalone", RunCountB, 5);
		AITEST_EQUAL_LATENT("Member B is expected to have run through the group before its removal", RunCountBWhenRemoved, 1);
		// B's post-rejoin executions have no standalone dispatch to come from - a grouped member's direct execution
		// is rejected - so the increments past this count are evidence the rejoined member ran through the group
		AITEST_EQUAL_LATENT("Member B is expected to have run twice by the time it rejoins", RunCountBAtRejoin, 2);
		AITEST_EQUAL_LATENT("The member-registered dynamic processor is expected to have run with every group and post-group member execution"
			, DynamicRunCount, 5);
		AITEST_EQUAL_LATENT("A grouped member's replaced seed is expected to execute through the group, then standalone after the dissolve"
			, UMassTestStaticCounterProcessor::StaticCounter, 4);
	}
};
IMPLEMENT_AI_LATENT_TEST(FPhaseGroupMembershipLifecycleTest, "System.Mass.ProcessingPhases.PhaseGroupMembershipLifecycle");

} // FMassProcessingPhasesTest

UE_ENABLE_OPTIMIZATION_SHIP

#undef LOCTEXT_NAMESPACE

