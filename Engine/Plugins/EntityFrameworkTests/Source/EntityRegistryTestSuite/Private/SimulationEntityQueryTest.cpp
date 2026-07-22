// Copyright Epic Games, Inc. All Rights Reserved.

#include "Component.h"
#include "Entity.h"
#include "EntityRegistryTestUtil.h"
#include "EntityRegistryUtil.h"
#include "EntityTestUtils.h"
#include "Misc/AutomationTest.h"
#include "SimulationEntity.h"
#include "Templates/NonNullSubclassOf.h"
#include "VerseContentScope.h"

#include "Entity.gen.h"
#include "EntityRegistry.gen.h"

#define LOCTEXT_NAMESPACE "SimulationEntityQueryTest"

#if WITH_AUTOMATION_WORKER

//----------------------------------------------------------------------//
// Query tests with a simlation_entity as starting entity for the type queries, the test suite tests that:
// - the query functions are returning correct results with respect to descendant traversal down into hierarchis with multiple simulation_entities.
// - the query functions are returning correct results with respect to ancestor traversal up into hierarchis with multiple simulation_entities.
// - the query functions don't return duplicates.
//----------------------------------------------------------------------//
namespace FSimulationEntityQueryTest
{
	/*
	 
	BEGIN_DEFINE_SPEC(FTestFixture, "TestSuiteName", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
	END_DEFINE_SPEC(FTestFixture)

	void FTestFixture::Define()
	{
		BeforeEach([this]()
		{
		});

		Describe("Test special things", [this]()
		{
			BeforeEach([this]()
			{
			});

			It("Descriptive string", [this]()
			{
			});

			AfterEach([this]()
			{
			});
		});

		AfterEach([this]()
		{
		});
	}
	*/

	BEGIN_DEFINE_SPEC(FSimulationEntityQueryFixture, "SceneGraph.Entity.Query.Scene.SimulationEntity", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
		DECLARE_ENTITY_REGISTRY_TEST_VARIABLES();
		verse::simulation_entity* SimulationEntity = nullptr;
		verse::simulation_entity* OtherSimulationEntity = nullptr;
	
	END_DEFINE_SPEC(FSimulationEntityQueryFixture)

	void FSimulationEntityQueryFixture::Define()
	{
		BeforeEach([this]()
		{
			UE::SceneGraphUtil::SetIsTestingRuntimeFlow(true);
			UE::SceneGraphUtil::SetIsEnforcingOneComponentOfAType(true);

			INITIALIZE_ENTITY_REGISTRY_TEST_VARIABLES();
			
			SimulationEntity = ASimulationEntity::GetRootSimulationEntity(World);
			SimulationEntity->AddEntities({ Root });

			OtherSimulationEntity = FEntityAutomationAccess::CreateEntity<verse::simulation_entity>(AAA);
			OtherSimulationEntity->AddEntities({ OtherRoot });
		});

		AfterEach([this]()
		{
			OtherRoot->RemoveFromParent();
			OtherSimulationEntity = nullptr;

			Root->RemoveFromParent();
			SimulationEntity = nullptr;

			UNINITIALIZE_ENTITY_REGISTRY_TEST_VARIABLES();

			UE::SceneGraphUtil::SetIsTestingRuntimeFlow(false);
			UE::SceneGraphUtil::RestoreIsEnforcingOneComponentOfATypeDefaults();
		});

		Describe("GetSimulationEntity", [this]()
		{
			It("Ensure the right simulation entity is gotten for each entity in the entity tree", [this]()
			{
				TOptional<TNonNullPtr<verse::entity>> FoundSimulationEntity;

				FoundSimulationEntity = verse::SceneGraph::operator_U_2eGetSimulationEntity_U(SimulationEntity);
				ENTITY_TEST_TRUE(TEXT("Found no SimulationEntity when expecting to"), FoundSimulationEntity.IsSet());
				ENTITY_TEST_TRUE(TEXT("Found a different SimulationEntity when expecting not to"), SimulationEntity == (*FoundSimulationEntity).Get());

				FoundSimulationEntity = verse::SceneGraph::operator_U_2eGetSimulationEntity_U(Root);
				ENTITY_TEST_TRUE(TEXT("Found no SimulationEntity when expecting to"), FoundSimulationEntity.IsSet());
				ENTITY_TEST_TRUE(TEXT("Found a different SimulationEntity when expecting not to"), SimulationEntity == (*FoundSimulationEntity).Get());

				FoundSimulationEntity = verse::SceneGraph::operator_U_2eGetSimulationEntity_U(A);
				ENTITY_TEST_TRUE(TEXT("Found no SimulationEntity when expecting to"), FoundSimulationEntity.IsSet());
				ENTITY_TEST_TRUE(TEXT("Found a different SimulationEntity when expecting not to"), SimulationEntity == (*FoundSimulationEntity).Get());

				FoundSimulationEntity = verse::SceneGraph::operator_U_2eGetSimulationEntity_U(AA);
				ENTITY_TEST_TRUE(TEXT("Found no SimulationEntity when expecting to"), FoundSimulationEntity.IsSet());
				ENTITY_TEST_TRUE(TEXT("Found a different SimulationEntity when expecting not to"), SimulationEntity == (*FoundSimulationEntity).Get());

				FoundSimulationEntity = verse::SceneGraph::operator_U_2eGetSimulationEntity_U(AAA);
				ENTITY_TEST_TRUE(TEXT("Found no SimulationEntity when expecting to"), FoundSimulationEntity.IsSet());
				ENTITY_TEST_TRUE(TEXT("Found a different SimulationEntity when expecting not to"), SimulationEntity == (*FoundSimulationEntity).Get());

				FoundSimulationEntity = verse::SceneGraph::operator_U_2eGetSimulationEntity_U(B);
				ENTITY_TEST_TRUE(TEXT("Found no SimulationEntity when expecting to"), FoundSimulationEntity.IsSet());
				ENTITY_TEST_TRUE(TEXT("Found a different SimulationEntity when expecting not to"), SimulationEntity == (*FoundSimulationEntity).Get());

				FoundSimulationEntity = verse::SceneGraph::operator_U_2eGetSimulationEntity_U(BB);
				ENTITY_TEST_TRUE(TEXT("Found no SimulationEntity when expecting to"), FoundSimulationEntity.IsSet());
				ENTITY_TEST_TRUE(TEXT("Found a different SimulationEntity when expecting not to"), SimulationEntity == (*FoundSimulationEntity).Get());

				FoundSimulationEntity = verse::SceneGraph::operator_U_2eGetSimulationEntity_U(BBB);
				ENTITY_TEST_TRUE(TEXT("Found no SimulationEntity when expecting to"), FoundSimulationEntity.IsSet());
				ENTITY_TEST_TRUE(TEXT("Found a different SimulationEntity when expecting not to"), SimulationEntity == (*FoundSimulationEntity).Get());


				FoundSimulationEntity = verse::SceneGraph::operator_U_2eGetSimulationEntity_U(OtherSimulationEntity);
				ENTITY_TEST_TRUE(TEXT("Found no SimulationEntity when expecting to"), FoundSimulationEntity.IsSet());
				ENTITY_TEST_TRUE(TEXT("Found a different SimulationEntity when expecting not to"), OtherSimulationEntity == (*FoundSimulationEntity).Get());

				FoundSimulationEntity = verse::SceneGraph::operator_U_2eGetSimulationEntity_U(OtherRoot);
				ENTITY_TEST_TRUE(TEXT("Found no SimulationEntity when expecting to"), FoundSimulationEntity.IsSet());
				ENTITY_TEST_TRUE(TEXT("Found a different SimulationEntity when expecting not to"), OtherSimulationEntity == (*FoundSimulationEntity).Get());

				FoundSimulationEntity = verse::SceneGraph::operator_U_2eGetSimulationEntity_U(D);
				ENTITY_TEST_TRUE(TEXT("Found no SimulationEntity when expecting to"), FoundSimulationEntity.IsSet());
				ENTITY_TEST_TRUE(TEXT("Found a different SimulationEntity when expecting not to"), OtherSimulationEntity == (*FoundSimulationEntity).Get());

				FoundSimulationEntity = verse::SceneGraph::operator_U_2eGetSimulationEntity_U(DD);
				ENTITY_TEST_TRUE(TEXT("Found no SimulationEntity when expecting to"), FoundSimulationEntity.IsSet());
				ENTITY_TEST_TRUE(TEXT("Found a different SimulationEntity when expecting not to"), OtherSimulationEntity == (*FoundSimulationEntity).Get());

				FoundSimulationEntity = verse::SceneGraph::operator_U_2eGetSimulationEntity_U(DDD);
				ENTITY_TEST_TRUE(TEXT("Found no SimulationEntity when expecting to"), FoundSimulationEntity.IsSet());
				ENTITY_TEST_TRUE(TEXT("Found a different SimulationEntity when expecting not to"), OtherSimulationEntity == (*FoundSimulationEntity).Get());

				FoundSimulationEntity = verse::SceneGraph::operator_U_2eGetSimulationEntity_U(E);
				ENTITY_TEST_TRUE(TEXT("Found no SimulationEntity when expecting to"), FoundSimulationEntity.IsSet());
				ENTITY_TEST_TRUE(TEXT("Found a different SimulationEntity when expecting not to"), OtherSimulationEntity == (*FoundSimulationEntity).Get());

				FoundSimulationEntity = verse::SceneGraph::operator_U_2eGetSimulationEntity_U(EE);
				ENTITY_TEST_TRUE(TEXT("Found no SimulationEntity when expecting to"), FoundSimulationEntity.IsSet());
				ENTITY_TEST_TRUE(TEXT("Found a different SimulationEntity when expecting not to"), OtherSimulationEntity == (*FoundSimulationEntity).Get());

				FoundSimulationEntity = verse::SceneGraph::operator_U_2eGetSimulationEntity_U(EEE);
				ENTITY_TEST_TRUE(TEXT("Found no SimulationEntity when expecting to"), FoundSimulationEntity.IsSet());
				ENTITY_TEST_TRUE(TEXT("Found a different SimulationEntity when expecting not to"), OtherSimulationEntity == (*FoundSimulationEntity).Get());

			});
		});

		Describe("SimulationEntity_FindEntities", [this]()
		{
			It("Finds all entities", [this]()
			{
				const TSet<TNonNullPtr<verse::entity>> Expected = { SimulationEntity, Root, A, AA, AAA, B, BB, BBB, OtherSimulationEntity, OtherRoot, D, DD, DDD, E, EE, EEE };
				const TArray<TNonNullPtr<verse::entity>> Found = verse::SceneGraph::operator_U_2eFindDescendantEntities_U(SimulationEntity, verse::entity::StaticClass());
				const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect elements found in search"), Found.Num(), Expected.Num());
			});

			It("Finds all entities of derived type", [this]()
			{
				const TSet<TNonNullPtr<verse::entity>> Expected = { AA, BB, DD, EE };
				const TArray<TNonNullPtr<verse::entity>> Found = verse::SceneGraph::operator_U_2eFindDescendantEntities_U(SimulationEntity, verse::entity_registry_test_entity::StaticClass());
				const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect elements found in search"), Found.Num(), Expected.Num());
			});

			It("Finds no entities of unused type", [this]()
			{
				const TSet<TNonNullPtr<verse::entity>> Expected;
				const TArray<TNonNullPtr<verse::entity>> Found = verse::SceneGraph::operator_U_2eFindDescendantEntities_U(SimulationEntity, verse::entity_registry_not_used_test_entity::StaticClass());
				const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

				ENTITY_TEST_EQUAL(TEXT("Incorrect elements found in search"), Found.Num(), 0);
			});
		});

		Describe("SimulationEntity_FindEntitiesWithComponent", [this]()
		{
			BeforeEach([this]()
			{
				FEntityAutomationAccess::CreateComponent<verse::entity_registry_test_component>(A);
				FEntityAutomationAccess::CreateComponent<verse::entity_registry_test_component>(AA);
				FEntityAutomationAccess::CreateComponent<verse::entity_registry_other_test_component>(AA);
				FEntityAutomationAccess::CreateComponent<verse::entity_registry_test_component>(B);
				FEntityAutomationAccess::CreateComponent<verse::entity_registry_test_component>(BB);
				FEntityAutomationAccess::CreateComponent<verse::entity_registry_other_test_component>(BB);

				FEntityAutomationAccess::CreateComponent<verse::entity_registry_test_component>(D);
				FEntityAutomationAccess::CreateComponent<verse::entity_registry_test_component>(DD);
				FEntityAutomationAccess::CreateComponent<verse::entity_registry_other_test_component>(DD);
				FEntityAutomationAccess::CreateComponent<verse::entity_registry_test_component>(E);
				FEntityAutomationAccess::CreateComponent<verse::entity_registry_test_component>(EE);
				FEntityAutomationAccess::CreateComponent<verse::entity_registry_other_test_component>(EE);
			});

			It("Finds all entities with component of base type", [this]()
			{
				const TSet<TNonNullPtr<verse::entity>> Expected = { SimulationEntity, A, AA, B, BB, OtherSimulationEntity, D, DD, E, EE };
				const TArray<TNonNullPtr<verse::entity>> Found = verse::SceneGraph::operator_U_2eFindDescendantEntitiesWithComponent_U(SimulationEntity, verse::component::StaticClass());
				const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect elements found in search"), Found.Num(), Expected.Num());
			});

			It("Finds all entities with component of type", [this]()
			{
				const TSet<TNonNullPtr<verse::entity>> Expected = { A, AA, B, BB, D, DD, E, EE };
				const TArray<TNonNullPtr<verse::entity>> Found = verse::SceneGraph::operator_U_2eFindDescendantEntitiesWithComponent_U(SimulationEntity, verse::entity_registry_test_component::StaticClass());
				const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect elements found in search"), Found.Num(), Expected.Num());
			});

			It("Finds all entities with component of other type", [this]()
			{
				const TSet<TNonNullPtr<verse::entity>> Expected = { AA, BB, DD, EE };
				const TArray<TNonNullPtr<verse::entity>> Found = verse::SceneGraph::operator_U_2eFindDescendantEntitiesWithComponent_U(SimulationEntity, verse::entity_registry_other_test_component::StaticClass());
				const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect elements found in search"), Found.Num(), Expected.Num());
			});
		});

		Describe("SimulationEntity_FindComponents", [this]()
		{
			BeforeEach([this]()
			{
				FEntityAutomationAccess::CreateComponent<verse::entity_registry_test_component>(AA);
				FEntityAutomationAccess::CreateComponent<verse::entity_registry_other_test_component>(AA);
				FEntityAutomationAccess::CreateComponent<verse::entity_registry_test_component>(BB);

				FEntityAutomationAccess::CreateComponent<verse::entity_registry_test_component>(DD);
				FEntityAutomationAccess::CreateComponent<verse::entity_registry_test_component>(EE);
			});

			It("Finds all components", [this]()
			{
				const TSet<TNonNullPtr<verse::component>> Expected = { AA->GetComponentByType<verse::entity_registry_test_component>(), AA->GetComponentByType<verse::entity_registry_other_test_component>(), BB->GetComponentByType<verse::entity_registry_test_component>(), DD->GetComponentByType<verse::entity_registry_test_component>(), EE->GetComponentByType<verse::entity_registry_test_component>() };
				const TArray<TNonNullPtr<verse::component>> Found = verse::SceneGraph::operator_U_2eFindDescendantComponents_U(SimulationEntity, verse::component::StaticClass());
				const TSet<TNonNullPtr<verse::component>> FoundSet(Found);

				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect elements found in search"), Found.Num(), Expected.Num());
			});

			It("Finds all components of type", [this]()
			{
				const TSet<TNonNullPtr<verse::component>> Expected = { AA->GetComponentByType<verse::entity_registry_test_component>(), BB->GetComponentByType<verse::entity_registry_test_component>(), DD->GetComponentByType<verse::entity_registry_test_component>(), EE->GetComponentByType<verse::entity_registry_test_component>() };
				const TArray<TNonNullPtr<verse::component>> Found = verse::SceneGraph::operator_U_2eFindDescendantComponents_U(SimulationEntity, verse::entity_registry_test_component::StaticClass());
				const TSet<TNonNullPtr<verse::component>> FoundSet(Found);

				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect elements found in search"), Found.Num(), Expected.Num());
			});

			It("Finds no components for unused component type", [this]()
			{
				const TSet<TNonNullPtr<verse::component>> Expected;
				const TArray<TNonNullPtr<verse::component>> Found = verse::SceneGraph::operator_U_2eFindDescendantComponents_U(SimulationEntity, verse::entity_registry_unused_test_component::StaticClass());
				const TSet<TNonNullPtr<verse::component>> FoundSet(Found);

				ENTITY_TEST_EQUAL(TEXT("Incorrect elements found in search"), Found.Num(), 0);
			});
		});

		Describe("OtherSimulationEntity_FindEntities", [this]()
		{
			It("Finds all entities", [this]()
			{
				const TSet<TNonNullPtr<verse::entity>> Expected = { OtherSimulationEntity, OtherRoot, D, DD, DDD, E, EE, EEE };
				const TArray<TNonNullPtr<verse::entity>> Found = verse::SceneGraph::operator_U_2eFindDescendantEntities_U(OtherSimulationEntity, verse::entity::StaticClass());
				const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect elements found in search"), Found.Num(), Expected.Num());
			});

			It("Finds all entities of derived type", [this]()
			{
				const TSet<TNonNullPtr<verse::entity>> Expected = { DD, EE };
				const TArray<TNonNullPtr<verse::entity>> Found = verse::SceneGraph::operator_U_2eFindDescendantEntities_U(OtherSimulationEntity, verse::entity_registry_test_entity::StaticClass());
				const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect elements found in search"), Found.Num(), Expected.Num());
			});

			It("Finds no entities of unused type", [this]()
			{
				const TSet<TNonNullPtr<verse::entity>> Expected;
				const TArray<TNonNullPtr<verse::entity>> Found = verse::SceneGraph::operator_U_2eFindDescendantEntities_U(OtherSimulationEntity, verse::entity_registry_not_used_test_entity::StaticClass());
				const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

				ENTITY_TEST_EQUAL(TEXT("Incorrect elements found in search"), Found.Num(), 0);
			});
		});

		Describe("OtherSimulationEntity_FindEntitiesWithComponent", [this]()
		{
			BeforeEach([this]()
			{
				FEntityAutomationAccess::CreateComponent<verse::entity_registry_test_component>(D);
				FEntityAutomationAccess::CreateComponent<verse::entity_registry_test_component>(DD);
				FEntityAutomationAccess::CreateComponent<verse::entity_registry_other_test_component>(DD);
				FEntityAutomationAccess::CreateComponent<verse::entity_registry_test_component>(E);
				FEntityAutomationAccess::CreateComponent<verse::entity_registry_test_component>(EE);
				FEntityAutomationAccess::CreateComponent<verse::entity_registry_other_test_component>(EE);
			});

			It("Finds all entities with component of base type", [this]()
			{
				const TSet<TNonNullPtr<verse::entity>> Expected = { D, DD, E, EE };
				const TArray<TNonNullPtr<verse::entity>> Found = verse::SceneGraph::operator_U_2eFindDescendantEntitiesWithComponent_U(OtherSimulationEntity, verse::component::StaticClass());
				const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect elements found in search"), Found.Num(), Expected.Num());
			});

			It("Finds all entities with component of type", [this]()
			{
				const TSet<TNonNullPtr<verse::entity>> Expected = { D, DD, E, EE };
				const TArray<TNonNullPtr<verse::entity>> Found = verse::SceneGraph::operator_U_2eFindDescendantEntitiesWithComponent_U(OtherSimulationEntity, verse::entity_registry_test_component::StaticClass());
				const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect elements found in search"), Found.Num(), Expected.Num());
			});

			It("Finds all entities with component of other type", [this]()
			{
				const TSet<TNonNullPtr<verse::entity>> Expected = { DD, EE };
				const TArray<TNonNullPtr<verse::entity>> Found = verse::SceneGraph::operator_U_2eFindDescendantEntitiesWithComponent_U(OtherSimulationEntity, verse::entity_registry_other_test_component::StaticClass());
				const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect elements found in search"), Found.Num(), Expected.Num());
			});
		});

		Describe("OtherSimulationEntity_FindComponents", [this]()
		{
			BeforeEach([this]()
			{
				FEntityAutomationAccess::CreateComponent<verse::entity_registry_test_component>(DD);
				FEntityAutomationAccess::CreateComponent<verse::entity_registry_other_test_component>(DD);
				FEntityAutomationAccess::CreateComponent<verse::entity_registry_test_component>(EE);
			});

			It("Finds all components", [this]()
			{
				const TSet<TNonNullPtr<verse::component>> Expected = { DD->GetComponentByType<verse::entity_registry_test_component>(), DD->GetComponentByType<verse::entity_registry_other_test_component>(), EE->GetComponentByType<verse::entity_registry_test_component>() };
				const TArray<TNonNullPtr<verse::component>> Found = verse::SceneGraph::operator_U_2eFindDescendantComponents_U(OtherSimulationEntity, verse::component::StaticClass());
				const TSet<TNonNullPtr<verse::component>> FoundSet(Found);

				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect elements found in search"), Found.Num(), Expected.Num());
			});

			It("Finds all components of type", [this]()
			{
				const TSet<TNonNullPtr<verse::component>> Expected = { DD->GetComponentByType<verse::entity_registry_test_component>(), EE->GetComponentByType<verse::entity_registry_test_component>() };
				const TArray<TNonNullPtr<verse::component>> Found = verse::SceneGraph::operator_U_2eFindDescendantComponents_U(OtherSimulationEntity, verse::entity_registry_test_component::StaticClass());
				const TSet<TNonNullPtr<verse::component>> FoundSet(Found);

				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect elements found in search"), Found.Num(), Expected.Num());
			});

			It("Finds no components for unused component type", [this]()
			{
				const TSet<TNonNullPtr<verse::component>> Expected;
				const TArray<TNonNullPtr<verse::component>> Found = verse::SceneGraph::operator_U_2eFindDescendantComponents_U(OtherSimulationEntity, verse::entity_registry_unused_test_component::StaticClass());
				const TSet<TNonNullPtr<verse::component>> FoundSet(Found);

				ENTITY_TEST_EQUAL(TEXT("Incorrect elements found in search"), Found.Num(), 0);
			});
		});
	}

} // FSimulationEntityQueryTest

#endif // WITH_AUTOMATION_WORKER

#undef LOCTEXT_NAMESPACE
