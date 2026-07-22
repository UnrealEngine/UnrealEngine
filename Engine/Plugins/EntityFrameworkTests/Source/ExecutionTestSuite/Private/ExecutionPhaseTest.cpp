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


		AfterEach([this]()
			{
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
