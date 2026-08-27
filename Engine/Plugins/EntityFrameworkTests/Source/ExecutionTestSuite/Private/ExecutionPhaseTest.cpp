// Copyright Epic Games, Inc. All Rights Reserved.

#include "ExecutionPhase.h"
#include "ExecutionManagerTestUtils.h"
#include "EntityTestUtils.h"
#include "Misc/AutomationTest.h"
#include "Templates/NonNullPointer.h"
#include "VerseExecutionTestSuite.h"
#include "Utils/ContentScopeRepository.h"

#define LOCTEXT_NAMESPACE "ExecutionManagerTest"


//----------------------------------------------------------------------//
// Core Entity tests
//----------------------------------------------------------------------//
namespace FExecutionPhaseTest
{
	BEGIN_DEFINE_SPEC(FExecutionPhaseTestFixture, "ExecutionPhase", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
		FExecutionManager* ExecutionManager;
		UExecTestObject* Obj;
		UExecTestObject* Obj2;
		FExecutionPhase* Engine;
		FExecutionPhase* EngineBegin;
		FExecutionPhase* EngineGameplay;
		FExecutionPhase* EngineAnim;
		FExecutionPhase* EngineBeforePhysic;
		FExecutionPhase* EnginePhysic;
		FExecutionPhase* EngineAfterPhysic;
		FExecutionPhase* EngineEnd;
		bool bOperationSucceeded ;
		uint32 ExecutionOrder ;
		TObjectPtr<UContentScopeRepository> ContentScopeRepository = nullptr;
		// Failure-path safety net: phases registered here are destroyed by AfterEach before the
		// manager is deleted, even when an ENTITY_TEST early-return skips a test's tail
		TArray<FExecutionPhase*> ScratchPhases;

		template<typename PhaseType>
		PhaseType* TrackPhase(PhaseType* Phase)
		{
			ScratchPhases.Add(Phase);
			return Phase;
		}

		// For tests that must destroy a tracked phase mid-body (e.g. a link-owning phase before
		// its anchor nodes unregister); removes it from the safety net to avoid a double destroy
		template<typename PhaseType>
		void DestroyTrackedPhase(PhaseType*& Phase)
		{
			ScratchPhases.Remove(Phase);
			FExecutionPhase::Destroy(Phase);
		}
	END_DEFINE_SPEC(FExecutionPhaseTestFixture)

	void FExecutionPhaseTestFixture::Define()
	{
		BeforeEach([this]()
			{
				ExecutionManager = new FExecutionManager();
				check(ExecutionManager);
				UExecutionSubsystem::Get()->Override(*ExecutionManager);

				ContentScopeRepository = NewObject<UContentScopeRepository>(UExecutionSubsystem::Get());
				ContentScopeRepository->Init();

				bOperationSucceeded = false;
				Obj = NewObject<UExecTestObject>();
				Obj2 = NewObject<UExecTestObject>();
				Engine = nullptr;
				EngineBegin = nullptr;
				EngineGameplay = nullptr;
				EngineAnim = nullptr;
				EngineBeforePhysic = nullptr;
				EnginePhysic = nullptr;
				EngineAfterPhysic = nullptr;
				EngineEnd = nullptr;
				bOperationSucceeded = false;
				ExecutionOrder = 1;
				ScratchPhases.Reset();
				verse::test_phase_user::ResetCounter();
			});

		Describe("PhaseManagement", [this]()
			{
				It("CreationAndDestruction", [this]()
					{
						FExecutionPhaseDependencies Deps;
						Engine = FExecutionPhase::Create(FName("Engine"), Deps, true);

						ENTITY_TEST_NOT_NULL("PhaseMustBeCreated", Engine);

						Deps.Reset();
						Deps.OuterPhase = Engine;
						EngineBegin = FExecutionPhase::Create(FName("EngineBegin"), Deps, false);

						ENTITY_TEST_NOT_NULL("PhaseMustBeCreated", EngineBegin);

						Deps.Reset();
						Deps.OuterPhase = Engine;
						Deps.RunAfterPhases.Add(EngineBegin);
						EngineEnd = FExecutionPhase::Create(FName("EngineEnd"), Deps, false);

						ENTITY_TEST_NOT_NULL("PhaseMustBeCreated", EngineEnd);

						FExecutionPhase::Destroy(EngineEnd);
						FExecutionPhase::Destroy(EngineBegin);
						FExecutionPhase::Destroy(Engine);

						Engine = nullptr;
						EngineBegin = nullptr;
						EngineEnd = nullptr;
					});
			});

		Describe("PhaseExecution", [this]()
			{
				BeforeEach([this]()
					{
						FExecutionPhaseDependencies Deps;
						Engine = FExecutionPhase::Create(FName("Engine"), Deps, true);

						Deps.Reset();
						Deps.OuterPhase = Engine;
						EngineBegin = FExecutionPhase::Create(FName("EngineBegin"), Deps, false);

						Deps.Reset();
						Deps.OuterPhase = Engine;
						Deps.RunAfterPhases.Add(EngineBegin);
						EngineEnd = FExecutionPhase::Create(FName("EngineEnd"), Deps, false);

						Deps.Reset();
						Deps.OuterPhase = Engine;
						Deps.RunBeforePhases.Add(EngineEnd);
						Deps.RunAfterPhases.Add(EngineBegin);
						EnginePhysic = FExecutionPhase::Create(FName("Physic"), Deps, false);

						Deps.Reset();
						Deps.OuterPhase = Engine;
						Deps.RunBeforePhases.Add(EnginePhysic);
						Deps.RunAfterPhases.Add(EngineBegin);
						EngineGameplay= FExecutionPhase::Create(FName("Gameplay"), Deps, false);

					});

				It("Simple", [this]()
					{
						bool bExecuted = false;

						FUpdateConnector Connector = Engine->RegisterFunction([&bExecuted](float DT)
						{
							bExecuted = true;
						});

						FExecutionManager::Get().Execute();
						FExecutionManager::Get().Unregister(Connector);

						ENTITY_TEST_TRUE("FunctionMustBeExecuted", bExecuted);
					});


				It("EmbeddedPhases", [this]()
					{
						uint32 BeginEngineOrder = 0;
						uint32 GameplayOrder = 0;

						FUpdateConnector Connector1  = EngineBegin->RegisterFunction([&](float DT)
							{
								BeginEngineOrder = ExecutionOrder++;
							});

						FUpdateConnector Connector2  = EngineGameplay->RegisterFunction([&](float DT)
							{
								GameplayOrder = ExecutionOrder++;
							});

						FExecutionManager::Get().Execute();

						ENTITY_TEST_EQUAL("ExpectedBeingEngine to run 1st", BeginEngineOrder, 1);
						ENTITY_TEST_EQUAL("GameplayOrder to run 2nd", GameplayOrder, 2);

						ExecutionManager->Unregister(Connector1);
						ExecutionManager->Unregister(Connector2);
					});

				It("VersePhase", [this]()
				{
					verse::test_phase_user* User = NewObject<verse::test_phase_user>();
					verse::execution_listenable* Phase = NewObject<verse::execution_listenable>();

					UContentScopeRepository::FScopeGuard ScopeGuard(ContentScopeRepository.Get(), User);

					Phase->SetPhase(EngineGameplay);
					User->Init(verse::FExecutionContext::GetActiveContext(), Phase);

					ExecutionManager->Execute();

					ENTITY_TEST_EQUAL("Expect User->ExecuteCounter to be 1", User->ExecuteCounter.Get(), 1LL);
					ENTITY_TEST_EQUAL("Expect User->EventCounter to be 1", User->EventCounter.Get(), 1LL);
					ENTITY_TEST_NEARLYEQUAL("Expect User->ExecuteTime to be 0.0", User->ExecuteTime.Get(), 0.0);
					ENTITY_TEST_NEARLYEQUAL("Expect User->EventTime to be 0.0", User->EventTime.Get(), 0.0);

					ExecutionManager->Execute(1.0f);

					ENTITY_TEST_EQUAL("Expect User->ExecuteCounter to be 2", User->ExecuteCounter.Get(), 2LL);
					ENTITY_TEST_EQUAL("Expect User->EventCounter to be 2", User->EventCounter.Get(), 2LL);
					ENTITY_TEST_NEARLYEQUAL("Expect User->ExecuteTime to be 1.0", User->ExecuteTime.Get(), 1.0);
					ENTITY_TEST_NEARLYEQUAL("Expect User->EventTime to be 1.0", User->EventTime.Get(), 1.0);

					verse::test_phase_user* User2 = NewObject<verse::test_phase_user>();
					User2->Init(verse::FExecutionContext::GetActiveContext(), Phase);

					ExecutionManager->Execute(0.0f);
					ENTITY_TEST_EQUAL("Expect User->ExecuteCounter to be 3", User->ExecuteCounter.Get(), 3LL);
					ENTITY_TEST_EQUAL("Expect User->EventCounter to be 3", User->EventCounter.Get(), 3LL);
					ENTITY_TEST_EQUAL("Expect User2->ExecuteCounter to be 4", User2->ExecuteCounter.Get(), 4LL);
					ENTITY_TEST_EQUAL("Expect User2->EventCounter to be 4", User2->EventCounter.Get(), 4LL);

					User2->OrderBefore(verse::FExecutionContext::GetActiveContext(), User);

					ExecutionManager->Execute(0.0f);
					ENTITY_TEST_EQUAL("Expect User2->ExecuteCounter to be 5", User2->ExecuteCounter.Get(), 5LL);
					ENTITY_TEST_EQUAL("Expect User2->EventCounter to be 6", User2->EventCounter.Get(), 6LL); // Unable to order events
					ENTITY_TEST_EQUAL("Expect User->ExecuteCounter to be 6", User->ExecuteCounter.Get(), 6LL);
					ENTITY_TEST_EQUAL("Expect User->EventCounter to be 5", User->EventCounter.Get(), 5LL);  // Unable to order events

					//User2->OrderAfter(verse::FExecutionContext::GetActiveContext(), User);

					//ExecutionManager->Execute(0.0f);
					//ENTITY_TEST_EQUAL("Expect User->ExecuteCounter to be 7", User->ExecuteCounter.Get(), 7);
					//ENTITY_TEST_EQUAL("Expect User2->ExecuteCounter to be 8", User2->ExecuteCounter.Get(), 8);

					User->Cancel(verse::FExecutionContext::GetActiveContext());
					User2->Cancel(verse::FExecutionContext::GetActiveContext());
				});

				It("VersePhaseUninitializedSubscription", [this]()
				{
						TNonNullPtr<verse::test_phase_user> User = NewObject<verse::test_phase_user>();
						TNonNullPtr<verse::execution_listenable> Phase = NewObject<verse::execution_listenable>();

						UContentScopeRepository::FScopeGuard ScopeGuard(ContentScopeRepository.Get(), User);

						Phase->SetPhase(EngineGameplay);
						User->Init(verse::FExecutionContext::GetActiveContext(), Phase);

						User->Cancel(verse::FExecutionContext::GetActiveContext());
				});

				// Can't really do this
				/*It("VerseDefaultSubscribables", [this]()
				{
					UExecutionSubsystem::Get()->Reset();
					TNonNullPtr<verse::test_phase_user> User = NewObject<verse::test_phase_user>();

					UContentScopeRepository::FScopeGuard ScopeGuard(ContentScopeRepository.Get(), User);

					User->Init2(verse::FExecutionContext::GetActiveContext());

					UExecutionSubsystem::Get()->GetManager().Execute();

					ENTITY_TEST_EQUAL("Expect User->Counter2 to be 1", User->Counter2.Get(), 1);
				});*/

			});


		Describe("ContinuablePhases", [this]()
			{
				It("SuspendAndContinue", [this]()
					{
						// The window of a continuable phase only runs when the phase is continued
						uint32 WindowOrder = 0;

						FExecutionPhaseDependencies Deps;
						FContinuableExecutionPhase* Phase = TrackPhase(FContinuableExecutionPhase::Create(FName("ContinuablePhase"), Deps, false));

						FUpdateConnector Window = Phase->RegisterFunction([&](float DT)
							{
								WindowOrder = ExecutionOrder++;
							});

						ExecutionManager->Execute();

						ENTITY_TEST_EQUAL("Window content should not run before the phase is continued", WindowOrder, 0);
						ENTITY_TEST_TRUE("Expecting the suspended phase to be continuable", Phase->CanBeContinued());

						Phase->Continue(0.0f);

						ENTITY_TEST_EQUAL("Expecting the window content to run on continue", WindowOrder, 1);

						ExecutionManager->Unregister(Window);
					});

				It("ChainedContinuablePhases", [this]()
					{
						// A continuable phase chained after a regular phase suspends the shared graph at its entry
						uint32 FirstWindowOrder = 0;
						uint32 SecondWindowOrder = 0;

						FExecutionPhaseDependencies Deps;
						FExecutionPhase* FirstPhase = TrackPhase(FExecutionPhase::Create(FName("FirstPhase"), Deps, false));

						Deps.RunAfterPhases.Add(FirstPhase);
						FContinuableExecutionPhase* SecondPhase = TrackPhase(FContinuableExecutionPhase::Create(FName("SecondPhase"), Deps, false));

						FUpdateConnector FirstWindow = FirstPhase->RegisterFunction([&](float DT)
							{
								FirstWindowOrder = ExecutionOrder++;
							});

						FUpdateConnector SecondWindow = SecondPhase->RegisterFunction([&](float DT)
							{
								SecondWindowOrder = ExecutionOrder++;
							});

						ExecutionManager->Execute();

						ENTITY_TEST_EQUAL("Expecting the first phase window to run 1st", FirstWindowOrder, 1);
						ENTITY_TEST_EQUAL("Second phase window should not run before the phase is continued", SecondWindowOrder, 0);

						SecondPhase->Continue(0.0f);

						ENTITY_TEST_EQUAL("Expecting the second phase window to run on continue", SecondWindowOrder, 2);

						ExecutionManager->Unregister(FirstWindow);
						ExecutionManager->Unregister(SecondWindow);
					});

				It("StandAlonePhase", [this]()
					{
						// A stand alone phase lives in its own graph and can be continued at any time
						uint32 WindowRuns = 0;

						FStandAloneExecutionPhase* Phase = TrackPhase(FStandAloneExecutionPhase::Create(FName("StandAlonePhase"), false));

						FUpdateConnector Window = Phase->RegisterFunction([&](float DT)
							{
								WindowRuns++;
							});

						ExecutionManager->Execute();

						ENTITY_TEST_EQUAL("Window content should not run before the phase is continued", WindowRuns, 0);

						Phase->Continue(0.0f);
						ENTITY_TEST_EQUAL("Expecting the window content to run on continue", WindowRuns, 1);

						ENTITY_TEST_TRUE("Expecting the stand alone phase to be continuable at any time", Phase->CanBeContinued());
						Phase->Continue(0.0f);
						ENTITY_TEST_EQUAL("Expecting the window content to run again on demand", WindowRuns, 2);

						ExecutionManager->Unregister(Window);
					});

				It("ReEnterCompletedChainFromHead", [this]()
					{
						// Worlds ticked outside of (or multiple times per) BeginFrame/EndFrame re-enter
						// the completed chain from its stand alone head, then continue the chain in order
						uint32 HeadWindowRuns = 0;
						uint32 SecondWindowRuns = 0;

						FStandAloneExecutionPhase* HeadPhase = TrackPhase(FStandAloneExecutionPhase::Create(FName("ChainHeadPhase"), false));

						FExecutionPhaseDependencies Deps;
						Deps.RunAfterPhases.Add(HeadPhase);
						FContinuableExecutionPhase* SecondPhase = TrackPhase(FContinuableExecutionPhase::Create(FName("ChainSecondPhase"), Deps, false));

						FUpdateConnector HeadWindow = HeadPhase->RegisterFunction([&](float DT)
							{
								HeadWindowRuns++;
							});

						FUpdateConnector SecondWindow = SecondPhase->RegisterFunction([&](float DT)
							{
								SecondWindowRuns++;
							});

						// 1st tick is the normal suspended flow
						ExecutionManager->Execute();
						HeadPhase->Continue(0.0f);
						SecondPhase->Continue(0.0f);

						ENTITY_TEST_EQUAL("Expecting the head window to have run once", HeadWindowRuns, 1);
						ENTITY_TEST_EQUAL("Expecting the second window to have run once", SecondWindowRuns, 1);

						// 2nd tick without an Execute in between: the chain has completed, the stand
						// alone head re-enters it from the top and the chain continues in order
						HeadPhase->Continue(0.0f);
						SecondPhase->Continue(0.0f);

						ENTITY_TEST_EQUAL("Expecting the head window to have run again", HeadWindowRuns, 2);
						ENTITY_TEST_EQUAL("Expecting the second window to have run again", SecondWindowRuns, 2);

						ExecutionManager->Unregister(HeadWindow);
						ExecutionManager->Unregister(SecondWindow);
					});

				It("LinkedStandAlonePhase", [this]()
					{
						// A graph link runs the stand alone phase inline when the hosting graph reaches it
						uint32 HostOrder = 0;
						uint32 WindowOrder = 0;

						FUpdateConnector Host = ExecutionManager->RegisterFunction([&](float DT)
							{
								HostOrder = ExecutionOrder++;
							}, FUpdateDependencies());

						FStandAloneExecutionPhase* Phase = TrackPhase(FStandAloneExecutionPhase::Create(FName("LinkedPhase"), false));

						FUpdateConnector Window = Phase->RegisterFunction([&](float DT)
							{
								WindowOrder = ExecutionOrder++;
							});

						FUpdateDependencies LinkDeps;
						LinkDeps.RunAfter.Add(Host);
						Phase->Schedule(FName("LinkedPhaseLink"), LinkDeps);

						ExecutionManager->Execute();

						ENTITY_TEST_EQUAL("Expecting the host function to run 1st", HostOrder, 1);
						ENTITY_TEST_EQUAL("Expecting the linked stand alone window to run 2nd", WindowOrder, 2);

						// The linked phase can still be continued on demand
						Phase->Continue(0.0f);
						ENTITY_TEST_EQUAL("Expecting the window to run again on demand", WindowOrder, 3);

						ExecutionManager->Unregister(Window);
						// The phase owns the link anchored to Host: destroy it (links first) before
						// unregistering Host, or the link would lose its anchor while scheduled
						DestroyTrackedPhase(Phase);
						ExecutionManager->Unregister(Host);
					});

				It("EntryLink", [this]()
					{
						// An entry link runs the stand alone phase at the entry of the host phase's window,
						// before content registered afterwards
						uint32 LinkedOrder = 0;
						uint32 HostWindowOrder = 0;

						// The host goes first: the safety net destroys in reverse creation order, and
						// the link-owning phase must be destroyed before the host it anchors to
						FExecutionPhaseDependencies Deps;
						FContinuableExecutionPhase* Host = TrackPhase(FContinuableExecutionPhase::Create(FName("EntryLinkHost"), Deps, false));

						FStandAloneExecutionPhase* LinkedPhase = TrackPhase(FStandAloneExecutionPhase::Create(FName("EntryLinkedPhase"), false));

						FUpdateConnector LinkedWindow = LinkedPhase->RegisterFunction([&](float DT)
							{
								LinkedOrder = ExecutionOrder++;
							});

						LinkedPhase->ScheduleAtEntryOf(*Host);

						// Registered after the entry link, runs after it
						FUpdateConnector HostWindow = Host->RegisterFunction([&](float DT)
							{
								HostWindowOrder = ExecutionOrder++;
							});

						ExecutionManager->Execute();

						ENTITY_TEST_EQUAL("Nothing should run before the host phase is continued", LinkedOrder, 0);
						ENTITY_TEST_EQUAL("Nothing should run before the host phase is continued", HostWindowOrder, 0);

						Host->Continue(0.0f);

						ENTITY_TEST_EQUAL("Expecting the linked stand alone window to run 1st", LinkedOrder, 1);
						ENTITY_TEST_EQUAL("Expecting the host window content to run 2nd", HostWindowOrder, 2);

						ExecutionManager->Unregister(LinkedWindow);
						ExecutionManager->Unregister(HostWindow);
					});
			});

		Describe("Registrar", [this]()
			{
				It("RegistersIntoAPhaseThroughTheInterface", [this]()
					{
						FExecutionPhaseDependencies Deps;
						FExecutionPhase* Phase = TrackPhase(FExecutionPhase::Create(FName("RegistrarPhase"), Deps, true));

						IExecutionRegistrar& Registrar = *Phase;
						FUpdateConnector Connector = Registrar.RegisterObject(Obj, &UExecTestObject::Update, FUpdateDependencies());

						ExecutionManager->Execute();
						ExecutionManager->Unregister(Connector);

						ENTITY_TEST_TRUE("Expecting the object to run with the phase window", Obj->bHasRun);
					});

				It("RegistersIntoTheGlobalManagerThroughTheInterface", [this]()
					{
						// The global-manager target the phase-or-global resolvers fall back to without a world
						IExecutionRegistrar& Registrar = *ExecutionManager;
						FUpdateConnector Connector = Registrar.RegisterObject(Obj, &UExecTestObject::Update, FUpdateDependencies());

						ExecutionManager->Execute();
						ExecutionManager->Unregister(Connector);

						ENTITY_TEST_TRUE("Expecting the object to run floating in the manager", Obj->bHasRun);
					});

				It("RegistersNamedFunctionsOnBothPaths", [this]()
					{
						FExecutionPhaseDependencies Deps;
						FExecutionPhase* Phase = TrackPhase(FExecutionPhase::Create(FName("RegistrarPhase"), Deps, true));

						uint32 RunCount = 0;
						const auto CountRun = [&RunCount](float DT) { ++RunCount; };

						IExecutionRegistrar& PhaseRegistrar = *Phase;
						FUpdateConnector PhaseConnector = PhaseRegistrar.RegisterFunction(FName("RegistrarPhaseFn"), CountRun);

						IExecutionRegistrar& GlobalRegistrar = *ExecutionManager;
						FUpdateConnector GlobalConnector = GlobalRegistrar.RegisterFunction(FName("RegistrarGlobalFn"), CountRun);

						ExecutionManager->Execute();
						ExecutionManager->Unregister(PhaseConnector);
						ExecutionManager->Unregister(GlobalConnector);

						ENTITY_TEST_EQUAL("Expecting both the phase and global functions to run once", RunCount, 2);
					});
			});

		AfterEach([this]()
			{
				// Destroy in reverse creation order so dependents go before their dependencies
				for (int32 i = ScratchPhases.Num() - 1; i >= 0; --i)
				{
					FExecutionPhase::Destroy(ScratchPhases[i]);
				}
				ScratchPhases.Reset();

				if (Engine)
				{
					FExecutionPhase::Destroy(Engine);
				}
				if (EngineBegin)
				{
					FExecutionPhase::Destroy(EngineBegin);
				}
				if (EngineGameplay)
				{
					FExecutionPhase::Destroy(EngineGameplay);
				}
				if (EngineAnim)
				{
					FExecutionPhase::Destroy(EngineAnim);
				}
				if (EngineBeforePhysic)
				{
					FExecutionPhase::Destroy(EngineBeforePhysic);
				}
				if (EnginePhysic)
				{
					FExecutionPhase::Destroy(EnginePhysic);
				}
				if (EngineAfterPhysic)
				{
					FExecutionPhase::Destroy(EngineAfterPhysic);
				}
				if (EngineEnd)
				{
					FExecutionPhase::Destroy(EngineEnd);
				}

				UExecutionSubsystem::Get()->Reset();
				delete ExecutionManager;
				Obj = nullptr;
				Obj2 = nullptr;

				ContentScopeRepository->Shutdown();
				ContentScopeRepository = nullptr;
			});

		// Tests to add:
		//	Invalid phase creation
		//  Invalid node setup?
		//  Post manual creation extern node linkup validation?
	}

} // FExecutionManagerTest

#undef LOCTEXT_NAMESPACE
