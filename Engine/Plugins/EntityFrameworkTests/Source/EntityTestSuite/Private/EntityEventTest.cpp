// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityEventTest.h"
#include "Component.h"
#include "Utils/ContentScopeRepository.h"
#include "Entity.h"
#include "EntityTestUtils.h"
#include "EntityReplicationTestClasses.h"
#include "EntityVerseEngineSubsystem.h"
#include "ExecutionEngine.h"
#include "LevelEntity.h"
#include "Misc/AutomationTest.h"
#include "ReplicationEntityComponent.h"
#include "SceneGraphUtil.h"
#include "SimulationEntity.h"
#include "Tests/NetTestHelpers.h"
#include "VerseContentScope.h"
#include "VerseEvent.h"
#include "VerseExecution.h"
#include "VerseInteropTypes.h"

#include "EntityTestSuite.test_contentscope_events_component.gen.ipp"
#include "EntityTestSuite.test_contentscope_execution_component.gen.ipp"

namespace verse
{
	TEST_CONTENTSCOPE_EVENTS_COMPONENT_IMPL()
	TEST_CONTENTSCOPE_EXECUTION_COMPONENT_IMPL()
}

#if WITH_EDITOR
#if WITH_AUTOMATION_WORKER

namespace FEntityTest
{
	BEGIN_DEFINE_SPEC(FEntityEventTest, "SceneGraph.Entity.Event", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	FEntityTestHelpers::FEntityTestContext* TestingContext;
	verse::simulation_entity* RootSimulationEntity = nullptr;
	END_DEFINE_SPEC(FEntityEventTest)

	void FEntityEventTest::Define()
	{
		BeforeEach([this]()
		{
			UE::SceneGraphUtil::SetIsTestingRuntimeFlow(true);
			UE::SceneGraphUtil::SetIsEnforcingOneComponentOfAType(true);

			TestingContext = new FEntityTestHelpers::FEntityTestContext();
			RootSimulationEntity = ASimulationEntity::GetRootSimulationEntity(TestingContext->TestWorld);
		});

		AfterEach([this]()
		{
			if (TestingContext)
			{
				delete TestingContext;
				TestingContext = nullptr;
			}

			RootSimulationEntity = nullptr;

			UE::SceneGraphUtil::SetIsTestingRuntimeFlow(false);
			UE::SceneGraphUtil::RestoreIsEnforcingOneComponentOfATypeDefaults();
		});

		Describe("ContentScopeEventTests", [this]()
		{
			It("Correctly unsubscribes on scope termination", [this]()
			{
				verse::entity* TestingEntity = NewObject<verse::entity>();
				check(TestingEntity);
				verse::test_contentscope_events_component* EventTestComponent = TestingEntity->GetOrCreateComponentByType<verse::test_contentscope_events_component>();
				check(EventTestComponent);
				verse::subscribable_event_intrnl* KeyframeEvent = Cast<verse::subscribable_event_intrnl>(EventTestComponent->KeyframeReachedEvent.Get().GetObject().Get());
				RootSimulationEntity->AddEntities({ TestingEntity });
							
				verse::simulation_entity* RootSim = ASimulationEntity::GetRootSimulationEntity(TestingContext->TestWorld);
				ENTITY_TEST_NOT_NULL(TEXT("Root simulation entity exists"), RootSim);
				ENTITY_TEST_TRUE(TEXT("Before the simulation starts, no subscriptions should be registered"), KeyframeEvent->GetSubscriptionCount() == 0);

				ASimulationEntity* SimEntityActor = ASimulationEntity::GetSimulationEntityActor(TestingContext->TestWorld);
				ENTITY_TEST_NOT_NULL(TEXT("Simulation entity actor exists"), SimEntityActor);
				SimEntityActor->DispatchBeginPlay();
				ENTITY_TEST_TRUE(TEXT("After the simulation starts, subscriptions should be registered"), KeyframeEvent->GetSubscriptionCount() != 0);

				if(RootSim != RootSimulationEntity)
				{
					RootSimulationEntity->RemoveFromParent();
				}
				else
				{
					TestingContext->TestWorld->DestroyActor(SimEntityActor, /*bNetForce*/true);
				}

				ENTITY_TEST_TRUE(TEXT("After the lifetime scope has been detached, the subscriptions should have been reset."), KeyframeEvent->GetSubscriptionCount() == 0);
			});
		});

		Describe("ContentScopeExecutionTests", [this]()
		{
			It("Correctly unsubscribes on scope termination", [this]()
			{
				verse::entity* TestingEntity = NewObject<verse::entity>();
				check(TestingEntity);
				verse::test_contentscope_execution_component* EventTestComponent = TestingEntity->GetOrCreateComponentByType<verse::test_contentscope_execution_component>();
				check(EventTestComponent);
				RootSimulationEntity->AddEntities({ TestingEntity });

				const UWorldExecutionSubsystem* ExecSubSystem = UWorld::GetSubsystem<UWorldExecutionSubsystem>(TestingContext->TestWorld);
				checkf(ExecSubSystem, TEXT("Expecting the world to have an execution subsystem"));
				verse::tick_events* TickEvents = ExecSubSystem->GetTickEvents();

				verse::simulation_entity* RootSim = ASimulationEntity::GetRootSimulationEntity(TestingContext->TestWorld);
				ENTITY_TEST_NOT_NULL(TEXT("Root simulation entity exists"), RootSim);
				ENTITY_TEST_TRUE(TEXT("Before the simulation starts, no subscriptions should be registered"), TickEvents->PrePhysics->GetNumSubscriptions() == 0);

				ASimulationEntity* SimEntityActor = ASimulationEntity::GetSimulationEntityActor(TestingContext->TestWorld);
				ENTITY_TEST_NOT_NULL(TEXT("Simulation entity actor exists"), SimEntityActor);
				SimEntityActor->DispatchBeginPlay();
				ENTITY_TEST_TRUE(TEXT("After the simulation starts, subscriptions should be registered"), TickEvents->PrePhysics->GetNumSubscriptions() != 0);

				if(RootSim != RootSimulationEntity)
				{
					RootSimulationEntity->RemoveFromParent();
				}
				else
				{
					TestingContext->TestWorld->DestroyActor(SimEntityActor, /*bNetForce*/true);
				}

				ENTITY_TEST_TRUE(TEXT("After the lifetime scope has been detached, the subscriptions should have been reset."), TickEvents->PrePhysics->GetNumSubscriptions() == 0);
			});
		});
	}

} // end namespace FEntityTest


#endif //WITH_AUTOMATION_WORKER
#endif //WITH_EDITOR
