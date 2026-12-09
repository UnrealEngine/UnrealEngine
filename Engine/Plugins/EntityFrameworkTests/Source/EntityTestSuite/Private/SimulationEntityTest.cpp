// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityTestUtils.h"
#include "EngineUtils.h"
#include "Misc/AutomationTest.h"
#include "SimulationEntity.h"
#include "Misc/Optional.h"
#include "Templates/NonNullPointer.h"

#include "Entity.gen.h"

#define LOCTEXT_NAMESPACE "SimulationEntityTest"

#if WITH_AUTOMATION_WORKER

//----------------------------------------------------------------------//
// Simulation entity tests
//----------------------------------------------------------------------//
namespace FSimulationEntityTest
{
	BEGIN_DEFINE_SPEC(FSimulationEntityTestFixture, "SceneGraph.Entity.SimulationEntity", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
		FEntityTestHelpers::FEntityTestContext* TestContext;
		verse::entity* Root = nullptr;
		verse::entity* A = nullptr;
		verse::entity* AA = nullptr;
		verse::entity* B = nullptr;
		verse::entity* BB = nullptr;
	END_DEFINE_SPEC(FSimulationEntityTestFixture)

	void FSimulationEntityTestFixture::Define()
	{
		BeforeEach([this]()
		{
			UE::SceneGraphUtil::SetIsTestingRuntimeFlow(true);
			UE::SceneGraphUtil::SetIsEnforcingOneComponentOfAType(true);

			TestContext = new FEntityTestHelpers::FEntityTestContext();
			Root = NewObject<verse::entity>(TestContext->TestWorld);
			check(Root);
			A = NewObject<verse::entity>(TestContext->TestWorld);
			check(A);
			AA = NewObject<verse::entity>(TestContext->TestWorld);
			check(AA);
			B = NewObject<verse::entity>(TestContext->TestWorld);
			check(B);
			BB = NewObject<verse::entity>(TestContext->TestWorld);
			check(BB);

			Root->AddEntities({ A });
			Root->AddEntities({ B });

			A->AddEntities({ AA });
			B->AddEntities({ BB });
		});

		AfterEach([this]()
		{
			FEntityTestHelpers::RemoveTedsEntityData(Root);

			FEntityAutomationAccess::Shutdown(Root, TestContext->TestWorld);

			delete TestContext;
			TestContext = nullptr;

			Root = nullptr;
			A = nullptr;
			AA = nullptr;
			B = nullptr;
			BB = nullptr;

			UE::SceneGraphUtil::SetIsTestingRuntimeFlow(false);
			UE::SceneGraphUtil::RestoreIsEnforcingOneComponentOfATypeDefaults();
		});

		Describe("GetSimulationEntity", [this]()
		{
			It("Correctly creates and initializes a simulation entity from an empty world", [this]()
			{
				verse::simulation_entity* SimulationEntity = ASimulationEntity::GetRootSimulationEntity(TestContext->TestWorld);
				ENTITY_TEST_TRUE(TEXT("Found no SimulationEntity when expecting to"), SimulationEntity != nullptr);
			});

			It("Get the simulation entity back from the simulation entity itself, via the verse extension method", [this]()
			{
				TOptional<TNonNullPtr<verse::entity>> FoundSimulationEntity;

				verse::simulation_entity* SimulationEntity = ASimulationEntity::GetRootSimulationEntity(TestContext->TestWorld);
	
				FoundSimulationEntity = verse::SceneGraph::operator_U_2eGetSimulationEntity_U(SimulationEntity);
				ENTITY_TEST_TRUE(TEXT("Found no SimulationEntity when expecting to"), FoundSimulationEntity.IsSet());
				ENTITY_TEST_EQUAL(TEXT("Found a different SimulationEntity when expecting not to"), TOptional<TNonNullPtr<verse::entity>>(SimulationEntity), FoundSimulationEntity);
			});

			It("Get the simulation entity back from the simulation entity itself, via the static method on ASimulationEntity::GetSimulationEntity", [this]()
			{
				verse::simulation_entity* FoundSimulationEntity = nullptr;

				verse::simulation_entity* SimulationEntity = ASimulationEntity::GetRootSimulationEntity(TestContext->TestWorld);

				FoundSimulationEntity = ASimulationEntity::GetSimulationEntity(SimulationEntity);
				ENTITY_TEST_TRUE(TEXT("Found no SimulationEntity when expecting to"), FoundSimulationEntity != nullptr);
				ENTITY_TEST_EQUAL(TEXT("Found a different SimulationEntity when expecting not to"), SimulationEntity, FoundSimulationEntity);
			});

			It("Do not get the simulation entity back from the simulation entity itself, via the static method on ASimulationEntity::GetOuterSimulationEntity", [this]()
			{
				verse::simulation_entity* FoundSimulationEntity = nullptr;

				verse::simulation_entity* SimulationEntity = ASimulationEntity::GetRootSimulationEntity(TestContext->TestWorld);

				FoundSimulationEntity = ASimulationEntity::GetOuterSimulationEntity(SimulationEntity);
				ENTITY_TEST_NOT_EQUAL(TEXT("Found the same different when expecting not to"), SimulationEntity, FoundSimulationEntity);
			});

			It("Get no simulation entity back from an entity that as not yet been added to the simulation entity", [this]()
			{
				TOptional<TNonNullPtr<verse::entity>> FoundSimulationEntity;

				FoundSimulationEntity = verse::SceneGraph::operator_U_2eGetSimulationEntity_U(Root);
				ENTITY_TEST_FALSE(TEXT("Found a SimulationEntity when expecting not to"), FoundSimulationEntity.IsSet());

				FoundSimulationEntity = verse::SceneGraph::operator_U_2eGetSimulationEntity_U(A);
				ENTITY_TEST_FALSE(TEXT("Found a SimulationEntity when expecting not to"), FoundSimulationEntity.IsSet());

				FoundSimulationEntity = verse::SceneGraph::operator_U_2eGetSimulationEntity_U(AA);
				ENTITY_TEST_FALSE(TEXT("Found a SimulationEntity when expecting not to"), FoundSimulationEntity.IsSet());

				FoundSimulationEntity = verse::SceneGraph::operator_U_2eGetSimulationEntity_U(B);
				ENTITY_TEST_FALSE(TEXT("Found a SimulationEntity when expecting not to"), FoundSimulationEntity.IsSet());

				FoundSimulationEntity = verse::SceneGraph::operator_U_2eGetSimulationEntity_U(BB);
				ENTITY_TEST_FALSE(TEXT("Found a SimulationEntity when expecting not to"), FoundSimulationEntity.IsSet());
			});

			It("Get the same simulation entity back from an entity and all its children when it has been added to the simulation entity", [this]()
			{
				ASimulationEntity::GetRootSimulationEntity(TestContext->TestWorld)->AddEntities({ Root });

				TOptional<TNonNullPtr<verse::entity>> FoundSimulationEntity;
				TOptional<TNonNullPtr<verse::entity>> PreviouslyFoundSimulationEntity;

				FoundSimulationEntity = verse::SceneGraph::operator_U_2eGetSimulationEntity_U(Root);
				PreviouslyFoundSimulationEntity = FoundSimulationEntity;
				ENTITY_TEST_TRUE(TEXT("Found no SimulationEntity when expecting to"), FoundSimulationEntity.IsSet());

				FoundSimulationEntity = verse::SceneGraph::operator_U_2eGetSimulationEntity_U(A);
				ENTITY_TEST_EQUAL(TEXT("Foud a different SimulationEntity when expecting not to"), PreviouslyFoundSimulationEntity, FoundSimulationEntity);
				PreviouslyFoundSimulationEntity = FoundSimulationEntity;
				ENTITY_TEST_TRUE(TEXT("Found no SimulationEntity when expecting to"), FoundSimulationEntity.IsSet());

				FoundSimulationEntity = verse::SceneGraph::operator_U_2eGetSimulationEntity_U(AA);
				ENTITY_TEST_EQUAL(TEXT("Foud a different SimulationEntity when expecting not to"), PreviouslyFoundSimulationEntity, FoundSimulationEntity);
				PreviouslyFoundSimulationEntity = FoundSimulationEntity;
				ENTITY_TEST_TRUE(TEXT("Found no SimulationEntity when expecting to"), FoundSimulationEntity.IsSet());

				FoundSimulationEntity = verse::SceneGraph::operator_U_2eGetSimulationEntity_U(B);
				ENTITY_TEST_EQUAL(TEXT("Foud a different SimulationEntity when expecting not to"), PreviouslyFoundSimulationEntity, FoundSimulationEntity);
				PreviouslyFoundSimulationEntity = FoundSimulationEntity;
				ENTITY_TEST_TRUE(TEXT("Found no SimulationEntity when expecting to"), FoundSimulationEntity.IsSet());

				FoundSimulationEntity = verse::SceneGraph::operator_U_2eGetSimulationEntity_U(BB);
				ENTITY_TEST_EQUAL(TEXT("Foud a different SimulationEntity when expecting not to"), PreviouslyFoundSimulationEntity, FoundSimulationEntity);
				ENTITY_TEST_TRUE(TEXT("Found no SimulationEntity when expecting to"), FoundSimulationEntity.IsSet());
			});
		});

		Describe("IsInScene", [this]()
		{
			It("fails before the entity is added", [this]()
			{
				ENTITY_TEST_FALSE(TEXT("An entity under no simulation entity is not in the scene"), verse::SceneGraph::operator_U_2eIsInScene_U(Root).IsSet());
				ENTITY_TEST_FALSE(TEXT("Nor is an entity under it"), verse::SceneGraph::operator_U_2eIsInScene_U(AA).IsSet());
			});

			It("succeeds in the scene", [this]()
			{
				ASimulationEntity::GetRootSimulationEntity(TestContext->TestWorld)->AddEntities({ Root });

				ENTITY_TEST_TRUE(TEXT("An entity added under the simulation entity is in the scene"), verse::SceneGraph::operator_U_2eIsInScene_U(Root).IsSet());
				ENTITY_TEST_TRUE(TEXT("So is an entity under it"), verse::SceneGraph::operator_U_2eIsInScene_U(AA).IsSet());
			});

			It("fails after removal", [this]()
			{
				ASimulationEntity::GetRootSimulationEntity(TestContext->TestWorld)->AddEntities({ Root });
				Root->RemoveFromParent();

				ENTITY_TEST_FALSE(TEXT("An entity removed from its parent is not in the scene"), verse::SceneGraph::operator_U_2eIsInScene_U(Root).IsSet());
				ENTITY_TEST_FALSE(TEXT("Nor is an entity under it"), verse::SceneGraph::operator_U_2eIsInScene_U(AA).IsSet());
			});
		});

		Describe("SimulationEntityComponents", [this]()
		{
			It("Is possible to add and remove a component to and from the simulation entity", [this]()
			{
				verse::simulation_entity* SimulationEntity = ASimulationEntity::GetRootSimulationEntity(TestContext->TestWorld);

				ENTITY_TEST_FALSE(TEXT("The simulation entity should not have a test component before we added one."), SimulationEntity->HasComponentOfType<verse::test_component>());

				verse::test_component* AddedComponent = SimulationEntity->CreateComponentNative<verse::test_component>();

				ENTITY_TEST_TRUE(TEXT("The simulation entity should have a test component after we added one."), SimulationEntity->HasComponentOfType<verse::test_component>());

				SimulationEntity->RemoveComponent(AddedComponent);
				ENTITY_TEST_FALSE(TEXT("The simulation entity should no longer have a test component after we removed it again."), SimulationEntity->HasComponentOfType<verse::test_component>());
			});

			It("Is possible to get a component from the simulation entity", [this]()
			{
				verse::simulation_entity* SimulationEntity = ASimulationEntity::GetRootSimulationEntity(TestContext->TestWorld);
				verse::test_component* TestComponent = NewObject<verse::test_component>(SimulationEntity);
				SimulationEntity->AddComponents(TArray<TNonNullPtr<verse::component>> { TestComponent });
				SimulationEntity->AddEntities({ Root });

				TOptional<TNonNullPtr<verse::entity>> FoundSimulationEntity = verse::SceneGraph::operator_U_2eGetSimulationEntity_U(Root);
				verse::test_component* FoundTestComponent = FoundSimulationEntity.GetValue()->GetComponentByType<verse::test_component>();
				ENTITY_TEST_TRUE(TEXT("You should be able to get the test component from the found simulation entity."), FoundTestComponent != nullptr);
			});
		});
	}


} // FSimulationEntityTest

#endif // WITH_AUTOMATION_WORKER

#undef LOCTEXT_NAMESPACE
