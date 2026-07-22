// Copyright Epic Games, Inc. All Rights Reserved.

#include "Component.h"
#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Entity.h"
#include "EntityRegistryTestUtil.h"
#include "EntityTestUtils.h"
#include "MeshEntityComponent.h"
#include "Misc/AutomationTest.h"
#include "SimulationEntity.h"
#include "Templates/NonNullSubclassOf.h"
#include "VerseContentScope.h"
#include "VerseTuple.h"

#include "EntityRegistry.gen.h"

#define LOCTEXT_NAMESPACE "EntityQueryTest"

#if WITH_AUTOMATION_WORKER

//----------------------------------------------------------------------//
// Query tests with a variation of entities as starting entity for the type queries, the test suite tests that:
// - the query functions are returning correct results with respect to descendant traversal down into hierarchis with multiple simulation_entities.
// - the query functions are returning correct results with respect to ancestor traversal up into hierarchis with multiple simulation_entities.
// - the query functions don't return duplicates.
//----------------------------------------------------------------------//
namespace FEntityQueryTest
{
	BEGIN_DEFINE_SPEC(FEntityQueryTestFixture, "SceneGraph.Entity.Query.EntitySubtree", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
		DECLARE_ENTITY_REGISTRY_TEST_VARIABLES();
		verse::simulation_entity* SimulationEntity = nullptr;
		verse::simulation_entity* OtherSimulationEntity = nullptr;
	END_DEFINE_SPEC(FEntityQueryTestFixture)

	void FEntityQueryTestFixture::Define()
	{
		BeforeEach([this]()
		{
			UE::SceneGraphUtil::SetIsTestingRuntimeFlow(true);
			UE::SceneGraphUtil::SetIsEnforcingOneComponentOfAType(true);

			INITIALIZE_ENTITY_REGISTRY_TEST_VARIABLES();

			SimulationEntity = ASimulationEntity::GetRootSimulationEntity(World);
			check(SimulationEntity);
			SimulationEntity->AddEntities({ Root });

			OtherSimulationEntity = FEntityAutomationAccess::CreateEntity<verse::simulation_entity>(AAA);
			check(OtherSimulationEntity);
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

		Describe("FindEntities", [this]()
		{
			It("Finds all descendant entities of base type starting from root", [this]()
			{
				const TSet<TNonNullPtr<verse::entity>> Expected = { Root, A, AA, AAA, B, BB, BBB, OtherSimulationEntity, OtherRoot, D, DD, DDD, E, EE, EEE };
				const TArray<TNonNullPtr<verse::entity>> Found = verse::SceneGraph::operator_U_2eFindDescendantEntities_U(Root, verse::entity::StaticClass());
				const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
			});

			It("Finds all descendant entities of derived type starting from root", [this]()
			{
				const TSet<TNonNullPtr<verse::entity>> Expected = { AA, BB, DD, EE };
				const TArray<TNonNullPtr<verse::entity>> Found = verse::SceneGraph::operator_U_2eFindDescendantEntities_U(Root, verse::entity_registry_test_entity::StaticClass());
				const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
			});

			It("Finds all descendant entities of derived type starting from middle entity", [this]()
			{
				const TSet<TNonNullPtr<verse::entity>> Expected = { AA, DD, EE };
				const TArray<TNonNullPtr<verse::entity>> Found = verse::SceneGraph::operator_U_2eFindDescendantEntities_U(A, verse::entity_registry_test_entity::StaticClass());
				const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
			});

			It("Finds no entities when there are no type matches from root", [this]()
			{
				const TSet<TNonNullPtr<verse::entity>> Expected;
				const TArray<TNonNullPtr<verse::entity>> Found = verse::SceneGraph::operator_U_2eFindDescendantEntities_U(Root, verse::entity_registry_not_used_test_entity::StaticClass());
				const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
			});

			It("Finds no entities when there are no type matches from leaf", [this]()
			{
				const TSet<TNonNullPtr<verse::entity>> Expected;
				const TArray<TNonNullPtr<verse::entity>> Found = verse::SceneGraph::operator_U_2eFindDescendantEntities_U(AAA, verse::entity_registry_not_used_test_entity::StaticClass());
				const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
			});
		});

		Describe("FindEntitiesWithComponent", [this]()
		{
			BeforeEach([this]()
			{
				FEntityAutomationAccess::CreateComponent<verse::entity_registry_test_component>(Root);
				FEntityAutomationAccess::CreateComponent<verse::entity_registry_test_component>(AA);
				FEntityAutomationAccess::CreateComponent<verse::entity_registry_test_component>(BB);

				FEntityAutomationAccess::CreateComponent<verse::entity_registry_test_component>(OtherRoot);
				FEntityAutomationAccess::CreateComponent<verse::entity_registry_test_component>(DD);
				FEntityAutomationAccess::CreateComponent<verse::entity_registry_test_component>(EE);
			});

			It("Finds all descendant entities with a component from root", [this]()
			{
				const TSet<TNonNullPtr<verse::entity>> Expected = { Root, AA, BB, OtherRoot, DD, EE };
				const TArray<TNonNullPtr<verse::entity>> Found = verse::SceneGraph::operator_U_2eFindDescendantEntitiesWithComponent_U(Root, verse::entity_registry_test_component::StaticClass());
				const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
			});

			It("Finds all descendant entities with any component from root", [this]()
			{
				const TSet<TNonNullPtr<verse::entity>> Expected = { Root, AA, BB, OtherRoot, DD, EE };
				const TArray<TNonNullPtr<verse::entity>> Found = verse::SceneGraph::operator_U_2eFindDescendantEntitiesWithComponent_U(Root, verse::component::StaticClass());
				const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
			});

			It("Finds all descendant entities with a component from middle", [this]()
			{
				const TSet<TNonNullPtr<verse::entity>> Expected = { AA, OtherRoot, DD, EE };
				const TSet<TNonNullPtr<verse::entity>> NotExpected = { BB };
				const TArray<TNonNullPtr<verse::entity>> Found = verse::SceneGraph::operator_U_2eFindDescendantEntitiesWithComponent_U(A, verse::entity_registry_test_component::StaticClass());
				const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
				ENTITY_TEST_TRUE(TEXT("Returned collection contained some of the not expected result"), FoundSet.Intersect(NotExpected).IsEmpty());
			});

			It("Finds all descendant entities with any component from middle", [this]()
			{
				const TSet<TNonNullPtr<verse::entity>> Expected = { AA, OtherRoot, DD, EE };
				const TSet<TNonNullPtr<verse::entity>> NotExpected = { BB };
				const TArray<TNonNullPtr<verse::entity>> Found = verse::SceneGraph::operator_U_2eFindDescendantEntitiesWithComponent_U(A, verse::component::StaticClass());
				const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
				ENTITY_TEST_TRUE(TEXT("Returned collection contained some of the not expected result"), FoundSet.Intersect(NotExpected).IsEmpty());
			});

			It("Includes starting entity in search", [this]()
			{
				const TSet<TNonNullPtr<verse::entity>> Expected = { AA, OtherRoot, DD, EE };
				const TSet<TNonNullPtr<verse::entity>> NotExpected = { BB };
				const TArray<TNonNullPtr<verse::entity>> Found = verse::SceneGraph::operator_U_2eFindDescendantEntitiesWithComponent_U(AA, verse::entity_registry_test_component::StaticClass());
				const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
				ENTITY_TEST_TRUE(TEXT("Returned collection contained some of the not expected result"), FoundSet.Intersect(NotExpected).IsEmpty());
			});

			It("Includes starting entity in search when matching any component", [this]()
			{
				const TSet<TNonNullPtr<verse::entity>> Expected = { AA, OtherRoot, DD, EE };
				const TSet<TNonNullPtr<verse::entity>> NotExpected = { BB };
				const TArray<TNonNullPtr<verse::entity>> Found = verse::SceneGraph::operator_U_2eFindDescendantEntitiesWithComponent_U(AA, verse::component::StaticClass());
				const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
				ENTITY_TEST_TRUE(TEXT("Returned collection contained some of the not expected result"), FoundSet.Intersect(NotExpected).IsEmpty());
			});

			It("Returns an empty array if no matches are found", [this]()
			{
				const TSet<TNonNullPtr<verse::entity>> Expected;
				const TArray<TNonNullPtr<verse::entity>> Found = verse::SceneGraph::operator_U_2eFindDescendantEntitiesWithComponent_U(Root, verse::entity_registry_unused_test_component::StaticClass());

				ENTITY_TEST_EQUAL(TEXT("Incorrect elements found in search"), Found.Num(), 0);
			});
		});

		Describe("FindComponents", [this]()
		{
			BeforeEach([this]()
			{
				FEntityAutomationAccess::CreateComponent<verse::entity_registry_test_component>(AA);
				FEntityAutomationAccess::CreateComponent<verse::entity_registry_other_test_component>(AA);
				FEntityAutomationAccess::CreateComponent<verse::entity_registry_test_component>(BB);

				FEntityAutomationAccess::CreateComponent<verse::entity_registry_test_component>(DD);
				FEntityAutomationAccess::CreateComponent<verse::entity_registry_test_component>(EE);
			});

			It("Finds all descendant components", [this]()
			{
				const TSet<TNonNullPtr<verse::component>> Expected = { AA->GetComponentByType<verse::entity_registry_test_component>(), AA->GetComponentByType<verse::entity_registry_other_test_component>(), BB->GetComponentByType<verse::entity_registry_test_component>(), DD->GetComponentByType<verse::entity_registry_test_component>(), EE->GetComponentByType<verse::entity_registry_test_component>() };
				const TArray<TNonNullPtr<verse::component>> Found = verse::SceneGraph::operator_U_2eFindDescendantComponents_U(Root, verse::component::StaticClass());
				const TSet<TNonNullPtr<verse::component>> FoundSet(Found);

				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
			});

			It("Finds all descendant components of a certain type", [this]()
			{
				const TSet<TNonNullPtr<verse::component>> Expected = { AA->GetComponentByType<verse::entity_registry_test_component>(), BB->GetComponentByType<verse::entity_registry_test_component>(), DD->GetComponentByType<verse::entity_registry_test_component>(), EE->GetComponentByType<verse::entity_registry_test_component>() };
				const TArray<TNonNullPtr<verse::component>> Found = verse::SceneGraph::operator_U_2eFindDescendantComponents_U(Root, verse::entity_registry_test_component::StaticClass());
				const TSet<TNonNullPtr<verse::component>> FoundSet(Found);

				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
			});

			It("Finds all descendant components of a certain type from middle", [this]()
			{
				const TSet<TNonNullPtr<verse::component>> Expected = { AA->GetComponentByType<verse::entity_registry_test_component>(), DD->GetComponentByType<verse::entity_registry_test_component>(), EE->GetComponentByType<verse::entity_registry_test_component>() };
				const TSet<TNonNullPtr<verse::component>> NotExpected = { BB->GetComponentByType<verse::entity_registry_test_component>() };
				const TArray<TNonNullPtr<verse::component>> Found = verse::SceneGraph::operator_U_2eFindDescendantComponents_U(A, verse::entity_registry_test_component::StaticClass());
				const TSet<TNonNullPtr<verse::component>> FoundSet(Found);

				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
				ENTITY_TEST_TRUE(TEXT("Returned collection contained some of the not expected result"), FoundSet.Intersect(NotExpected).IsEmpty());
			});

			It("Finds all descendant components of a certain type from other middle", [this]()
			{
				const TSet<TNonNullPtr<verse::component>> Expected = { AA->GetComponentByType<verse::entity_registry_test_component>(), DD->GetComponentByType<verse::entity_registry_test_component>(), EE->GetComponentByType<verse::entity_registry_test_component>() };
				const TSet<TNonNullPtr<verse::component>> NotExpected = { BB->GetComponentByType<verse::entity_registry_test_component>() };
				const TArray<TNonNullPtr<verse::component>> Found = verse::SceneGraph::operator_U_2eFindDescendantComponents_U(AA, verse::entity_registry_test_component::StaticClass());
				const TSet<TNonNullPtr<verse::component>> FoundSet(Found);

				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
				ENTITY_TEST_TRUE(TEXT("Returned collection contained some of the not expected result"), FoundSet.Intersect(NotExpected).IsEmpty());
			});

			It("Returns an empty array if no matches are found", [this]()
			{
				const TSet<TNonNullPtr<verse::component>> Expected;
				const TArray<TNonNullPtr<verse::component>> Found = verse::SceneGraph::operator_U_2eFindDescendantComponents_U(Root, verse::entity_registry_unused_test_component::StaticClass());

				ENTITY_TEST_EQUAL(TEXT("Incorrect elements found in search"), Found.Num(), 0);
			});
		});

		Describe("FindAncestorEntities", [this]()
		{
			It("Finds all descendant entities of base type starting from leaf", [this]()
			{
				const TSet<TNonNullPtr<verse::entity>> Expected = { Root, A, AA, };
				const TArray<TNonNullPtr<verse::entity>> Found = verse::SceneGraph::operator_U_2eFindAncestorEntities_U(AAA, verse::entity::StaticClass());
				const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
			});

			It("Finds all descendant entities of derived type starting from leaf", [this]()
			{
				const TSet<TNonNullPtr<verse::entity>> Expected = { AA };
				const TArray<TNonNullPtr<verse::entity>> Found = verse::SceneGraph::operator_U_2eFindAncestorEntities_U(AAA, verse::entity_registry_test_entity::StaticClass());
				const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
			});

			It("Finds no entities when there are no type matches from leaf", [this]()
			{
				const TSet<TNonNullPtr<verse::entity>> Expected;
				const TArray<TNonNullPtr<verse::entity>> Found = verse::SceneGraph::operator_U_2eFindAncestorEntities_U(AAA, verse::entity_registry_not_used_test_entity::StaticClass());
				const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
			});
		});

		Describe("FindAncestorEntitiesWithComponent", [this]()
		{
			BeforeEach([this]()
			{
				FEntityAutomationAccess::CreateComponent<verse::entity_registry_test_component>(AA);
				FEntityAutomationAccess::CreateComponent<verse::entity_registry_test_component>(AAA);
			});

			It("Finds all ancestor entities with components of a certain type", [this]()
			{
				const TSet<TNonNullPtr<verse::entity>> Expected = { AA };
				const TArray<TNonNullPtr<verse::entity>> Found = verse::SceneGraph::operator_U_2eFindAncestorEntitiesWithComponent_U(AAA, verse::entity_registry_test_component::StaticClass());
				const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
			});

			It("Finds all ancestor entities with any component", [this]()
			{
				const TSet<TNonNullPtr<verse::entity>> Expected = { AA };
				const TArray<TNonNullPtr<verse::entity>> Found = verse::SceneGraph::operator_U_2eFindAncestorEntitiesWithComponent_U(AAA, verse::component::StaticClass());
				const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
			});

			It("Returns an empty array if no matches are found", [this]()
			{
				const TSet<TNonNullPtr<verse::entity>> Expected;
				const TArray<TNonNullPtr<verse::entity>> Found = verse::SceneGraph::operator_U_2eFindAncestorEntitiesWithComponent_U(AAA, verse::entity_registry_unused_test_component::StaticClass());
				const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

				ENTITY_TEST_EQUAL(TEXT("Incorrect elements found in search"), Found.Num(), 0);
			});
		});

		Describe("FindAncestorComponents", [this]()
		{
			BeforeEach([this]()
			{
				FEntityAutomationAccess::CreateComponent<verse::entity_registry_test_component>(AA);
				FEntityAutomationAccess::CreateComponent<verse::entity_registry_other_test_component>(AA);
				FEntityAutomationAccess::CreateComponent<verse::entity_registry_test_component>(AAA);
			});

			It("Finds all ancestor components", [this]()
			{
				const TSet<TNonNullPtr<verse::component>> Expected = { AA->GetComponentByType<verse::entity_registry_test_component>(), AA->GetComponentByType<verse::entity_registry_other_test_component>() };
				const TArray<TNonNullPtr<verse::component>> Found = verse::SceneGraph::operator_U_2eFindAncestorComponents_U(AAA, verse::component::StaticClass());
				const TSet<TNonNullPtr<verse::component>> FoundSet(Found);

				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
			});

			It("Finds all ancestor components of a certain type", [this]()
			{
				const TSet<TNonNullPtr<verse::component>> Expected = { AA->GetComponentByType<verse::entity_registry_test_component>() };
				const TArray<TNonNullPtr<verse::component>> Found = verse::SceneGraph::operator_U_2eFindAncestorComponents_U(AAA, verse::entity_registry_test_component::StaticClass());
				const TSet<TNonNullPtr<verse::component>> FoundSet(Found);

				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
			});

			It("Returns an empty array if no matches are found", [this]()
			{
				const TSet<TNonNullPtr<verse::component>> Expected;
				const TArray<TNonNullPtr<verse::component>> Found = verse::SceneGraph::operator_U_2eFindAncestorComponents_U(AAA, verse::entity_registry_unused_test_component::StaticClass());

				ENTITY_TEST_EQUAL(TEXT("Incorrect elements found in search"), Found.Num(), 0);
			});
		});

		Describe("FindEntities for other entity subtree", [this]()
		{
			It("Finds all descendant entities of base type starting from root", [this]()
			{
				const TSet<TNonNullPtr<verse::entity>> Expected = { OtherRoot, D, DD, DDD, E, EE, EEE };
				const TArray<TNonNullPtr<verse::entity>> Found = verse::SceneGraph::operator_U_2eFindDescendantEntities_U(OtherRoot, verse::entity::StaticClass());
				const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
			});

			It("Finds all descendant entities of derived type starting from root", [this]()
			{
				const TSet<TNonNullPtr<verse::entity>> Expected = { DD, EE };
				const TArray<TNonNullPtr<verse::entity>> Found = verse::SceneGraph::operator_U_2eFindDescendantEntities_U(OtherRoot, verse::entity_registry_test_entity::StaticClass());
				const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
			});

			It("Finds all descendant entities of derived type starting from middle entity", [this]()
			{
				const TSet<TNonNullPtr<verse::entity>> Expected = { DD };
				const TArray<TNonNullPtr<verse::entity>> Found = verse::SceneGraph::operator_U_2eFindDescendantEntities_U(D, verse::entity_registry_test_entity::StaticClass());
				const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
			});

			It("Finds no entities when there are no type matches from root", [this]()
			{
				const TSet<TNonNullPtr<verse::entity>> Expected;
				const TArray<TNonNullPtr<verse::entity>> Found = verse::SceneGraph::operator_U_2eFindDescendantEntities_U(OtherRoot, verse::entity_registry_not_used_test_entity::StaticClass());
				const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
			});

			It("Finds no entities when there are no type matches from leaf", [this]()
			{
				const TSet<TNonNullPtr<verse::entity>> Expected;
				const TArray<TNonNullPtr<verse::entity>> Found = verse::SceneGraph::operator_U_2eFindDescendantEntities_U(DDD, verse::entity_registry_not_used_test_entity::StaticClass());
				const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
			});
		});

		Describe("FindEntitiesWithComponent for other entity subtree", [this]()
		{
			BeforeEach([this]()
			{
				FEntityAutomationAccess::CreateComponent<verse::entity_registry_test_component>(Root);
				FEntityAutomationAccess::CreateComponent<verse::entity_registry_test_component>(AA);
				FEntityAutomationAccess::CreateComponent<verse::entity_registry_test_component>(BB);

				FEntityAutomationAccess::CreateComponent<verse::entity_registry_test_component>(OtherRoot);
				FEntityAutomationAccess::CreateComponent<verse::entity_registry_test_component>(DD);
				FEntityAutomationAccess::CreateComponent<verse::entity_registry_test_component>(EE);
			});

			It("Finds all descendant entities with a component from root", [this]()
			{
				const TSet<TNonNullPtr<verse::entity>> Expected = { OtherRoot, DD, EE };
				const TArray<TNonNullPtr<verse::entity>> Found = verse::SceneGraph::operator_U_2eFindDescendantEntitiesWithComponent_U(OtherRoot, verse::entity_registry_test_component::StaticClass());
				const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
			});

			It("Finds all descendant entities with any component from root", [this]()
			{
				const TSet<TNonNullPtr<verse::entity>> Expected = { OtherRoot, DD, EE };
				const TArray<TNonNullPtr<verse::entity>> Found = verse::SceneGraph::operator_U_2eFindDescendantEntitiesWithComponent_U(OtherRoot, verse::component::StaticClass());
				const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
			});

			It("Finds all descendant entities with a component from middle", [this]()
			{
				const TSet<TNonNullPtr<verse::entity>> Expected = { DD };
				const TSet<TNonNullPtr<verse::entity>> NotExpected = { EE };
				const TArray<TNonNullPtr<verse::entity>> Found = verse::SceneGraph::operator_U_2eFindDescendantEntitiesWithComponent_U(D, verse::entity_registry_test_component::StaticClass());
				const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
				ENTITY_TEST_TRUE(TEXT("Returned collection contained some of the not expected result"), FoundSet.Intersect(NotExpected).IsEmpty());
			});

			It("Finds all descendant entities with any component from middle", [this]()
			{
				const TSet<TNonNullPtr<verse::entity>> Expected = { DD };
				const TSet<TNonNullPtr<verse::entity>> NotExpected = { EE };
				const TArray<TNonNullPtr<verse::entity>> Found = verse::SceneGraph::operator_U_2eFindDescendantEntitiesWithComponent_U(D, verse::component::StaticClass());
				const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
				ENTITY_TEST_TRUE(TEXT("Returned collection contained some of the not expected result"), FoundSet.Intersect(NotExpected).IsEmpty());
			});

			It("Includes starting entity in search", [this]()
			{
				const TSet<TNonNullPtr<verse::entity>> Expected = { DD };
				const TSet<TNonNullPtr<verse::entity>> NotExpected = { EE };
				const TArray<TNonNullPtr<verse::entity>> Found = verse::SceneGraph::operator_U_2eFindDescendantEntitiesWithComponent_U(DD, verse::entity_registry_test_component::StaticClass());
				const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
				ENTITY_TEST_TRUE(TEXT("Returned collection contained some of the not expected result"), FoundSet.Intersect(NotExpected).IsEmpty());
			});

			It("Includes starting entity in search when matching any component", [this]()
			{
				const TSet<TNonNullPtr<verse::entity>> Expected = { DD };
				const TSet<TNonNullPtr<verse::entity>> NotExpected = { EE };
				const TArray<TNonNullPtr<verse::entity>> Found = verse::SceneGraph::operator_U_2eFindDescendantEntitiesWithComponent_U(DD, verse::component::StaticClass());
				const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
				ENTITY_TEST_TRUE(TEXT("Returned collection contained some of the not expected result"), FoundSet.Intersect(NotExpected).IsEmpty());
			});

			It("Returns an empty array if no matches are found", [this]()
			{
				const TSet<TNonNullPtr<verse::entity>> Expected;
				const TArray<TNonNullPtr<verse::entity>> Found = verse::SceneGraph::operator_U_2eFindDescendantEntitiesWithComponent_U(OtherRoot, verse::entity_registry_unused_test_component::StaticClass());

				ENTITY_TEST_EQUAL(TEXT("Incorrect elements found in search"), Found.Num(), 0);
			});
		});

		Describe("FindComponents for other entity subtree", [this]()
		{
			BeforeEach([this]()
			{
				FEntityAutomationAccess::CreateComponent<verse::entity_registry_test_component>(AA);
				FEntityAutomationAccess::CreateComponent<verse::entity_registry_test_component>(BB);

				FEntityAutomationAccess::CreateComponent<verse::entity_registry_test_component>(DD);
				FEntityAutomationAccess::CreateComponent<verse::entity_registry_other_test_component>(DD);
				FEntityAutomationAccess::CreateComponent<verse::entity_registry_test_component>(EE);
			});

			It("Finds all descendant components", [this]()
			{
				const TSet<TNonNullPtr<verse::component>> Expected = { DD->GetComponentByType<verse::entity_registry_test_component>(), DD->GetComponentByType<verse::entity_registry_other_test_component>(), EE->GetComponentByType<verse::entity_registry_test_component>() };
				const TArray<TNonNullPtr<verse::component>> Found = verse::SceneGraph::operator_U_2eFindDescendantComponents_U(OtherRoot, verse::component::StaticClass());
				const TSet<TNonNullPtr<verse::component>> FoundSet(Found);

				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
			});

			It("Finds all descendant components of a certain type", [this]()
			{
				const TSet<TNonNullPtr<verse::component>> Expected = { DD->GetComponentByType<verse::entity_registry_test_component>(), EE->GetComponentByType<verse::entity_registry_test_component>() };
				const TArray<TNonNullPtr<verse::component>> Found = verse::SceneGraph::operator_U_2eFindDescendantComponents_U(OtherRoot, verse::entity_registry_test_component::StaticClass());
				const TSet<TNonNullPtr<verse::component>> FoundSet(Found);

				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
			});

			It("Finds all descendant components of a certain type from middle", [this]()
			{
				const TSet<TNonNullPtr<verse::component>> Expected = { DD->GetComponentByType<verse::entity_registry_test_component>() };
				const TSet<TNonNullPtr<verse::component>> NotExpected = { EE->GetComponentByType<verse::entity_registry_test_component>() };
				const TArray<TNonNullPtr<verse::component>> Found = verse::SceneGraph::operator_U_2eFindDescendantComponents_U(D, verse::entity_registry_test_component::StaticClass());
				const TSet<TNonNullPtr<verse::component>> FoundSet(Found);

				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
				ENTITY_TEST_TRUE(TEXT("Returned collection contained some of the not expected result"), FoundSet.Intersect(NotExpected).IsEmpty());
			});

			It("Finds all descendant components of a certain type from other middle", [this]()
			{
				const TSet<TNonNullPtr<verse::component>> Expected = { DD->GetComponentByType<verse::entity_registry_test_component>() };
				const TSet<TNonNullPtr<verse::component>> NotExpected = { EE->GetComponentByType<verse::entity_registry_test_component>() };
				const TArray<TNonNullPtr<verse::component>> Found = verse::SceneGraph::operator_U_2eFindDescendantComponents_U(DD, verse::entity_registry_test_component::StaticClass());
				const TSet<TNonNullPtr<verse::component>> FoundSet(Found);

				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
				ENTITY_TEST_TRUE(TEXT("Returned collection contained some of the not expected result"), FoundSet.Intersect(NotExpected).IsEmpty());
			});

			It("Returns an empty array if no matches are found", [this]()
			{
				const TSet<TNonNullPtr<verse::component>> Expected;
				const TArray<TNonNullPtr<verse::component>> Found = verse::SceneGraph::operator_U_2eFindDescendantComponents_U(OtherRoot, verse::entity_registry_unused_test_component::StaticClass());

				ENTITY_TEST_EQUAL(TEXT("Incorrect elements found in search"), Found.Num(), 0);
			});
		});

		Describe("FindAncestorEntities for other entity subtree", [this]()
		{
			It("Finds all descendant entities of base type starting from leaf", [this]()
			{
				const TSet<TNonNullPtr<verse::entity>> Expected = { OtherSimulationEntity, OtherRoot, D, DD, };
				const TSet<TNonNullPtr<verse::entity>> NotExpected = { SimulationEntity, Root, A, AA, AAA, B, BB, BBB, E, EE, EEE };
				const TArray<TNonNullPtr<verse::entity>> Found = verse::SceneGraph::operator_U_2eFindAncestorEntities_U(DDD, verse::entity::StaticClass());
				const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
				ENTITY_TEST_TRUE(TEXT("Returned collection contained some of the not expected result"), FoundSet.Intersect(NotExpected).IsEmpty());
			});

			It("Finds all descendant entities of derived type starting from leaf", [this]()
			{
				const TSet<TNonNullPtr<verse::entity>> Expected = { DD };
				const TSet<TNonNullPtr<verse::entity>> NotExpected = { Root, A, AA, AAA, B, BB, BBB, OtherSimulationEntity, OtherRoot, D, DDD, E, EE, EEE };
				const TArray<TNonNullPtr<verse::entity>> Found = verse::SceneGraph::operator_U_2eFindAncestorEntities_U(DDD, verse::entity_registry_test_entity::StaticClass());
				const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
			});

			It("Finds no entities when there are no type matches from leaf", [this]()
			{
				const TSet<TNonNullPtr<verse::entity>> Expected;
				const TArray<TNonNullPtr<verse::entity>> Found = verse::SceneGraph::operator_U_2eFindAncestorEntities_U(DDD, verse::entity_registry_not_used_test_entity::StaticClass());
				
				ENTITY_TEST_EQUAL(TEXT("Incorrect elements found in search"), Found.Num(), 0);
			});
		});

		Describe("FindAncestorEntitiesWithComponent for other entity subtree", [this]()
		{
			BeforeEach([this]()
			{
				FEntityAutomationAccess::CreateComponent<verse::entity_registry_test_component>(AA);
				FEntityAutomationAccess::CreateComponent<verse::entity_registry_test_component>(AAA);

				FEntityAutomationAccess::CreateComponent<verse::entity_registry_test_component>(DD);
				FEntityAutomationAccess::CreateComponent<verse::entity_registry_test_component>(DDD);
			});

			It("Finds all ancestor entities with components of a certain type", [this]()
			{
				const TSet<TNonNullPtr<verse::entity>> Expected = { DD };
				const TSet<TNonNullPtr<verse::entity>> NotExpected = { AA, AAA };
				const TArray<TNonNullPtr<verse::entity>> Found = verse::SceneGraph::operator_U_2eFindAncestorEntitiesWithComponent_U(DDD, verse::entity_registry_test_component::StaticClass());
				const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
				ENTITY_TEST_TRUE(TEXT("Returned collection contained some of the not expected result"), FoundSet.Intersect(NotExpected).IsEmpty());
			});

			It("Finds all ancestor entities with any component", [this]()
			{
				const TSet<TNonNullPtr<verse::entity>> Expected = { DD };
				const TSet<TNonNullPtr<verse::entity>> NotExpected = { AA, AAA };
				const TArray<TNonNullPtr<verse::entity>> Found = verse::SceneGraph::operator_U_2eFindAncestorEntitiesWithComponent_U(DDD, verse::component::StaticClass());
				const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
				ENTITY_TEST_TRUE(TEXT("Returned collection contained some of the not expected result"), FoundSet.Intersect(NotExpected).IsEmpty());
			});

			It("Returns an empty array if no matches are found", [this]()
			{
				const TSet<TNonNullPtr<verse::entity>> Expected;
				const TArray<TNonNullPtr<verse::entity>> Found = verse::SceneGraph::operator_U_2eFindAncestorEntitiesWithComponent_U(DDD, verse::entity_registry_unused_test_component::StaticClass());

				ENTITY_TEST_EQUAL(TEXT("Incorrect elements found in search"), Found.Num(), 0);
			});
		});

		Describe("FindAncestorComponents for other entity subtree", [this]()
		{
			BeforeEach([this]()
			{
				FEntityAutomationAccess::CreateComponent<verse::entity_registry_test_component>(AA);
				FEntityAutomationAccess::CreateComponent<verse::entity_registry_test_component>(AAA);

				FEntityAutomationAccess::CreateComponent<verse::entity_registry_test_component>(DD);
				FEntityAutomationAccess::CreateComponent<verse::entity_registry_other_test_component>(DD);
				FEntityAutomationAccess::CreateComponent<verse::entity_registry_test_component>(DDD);
			});

			It("Finds all ancestor components", [this]()
			{
				const TSet<TNonNullPtr<verse::component>> Expected = { DD->GetComponentByType<verse::entity_registry_test_component>(), DD->GetComponentByType<verse::entity_registry_other_test_component>() };
				const TSet<TNonNullPtr<verse::component>> NotExpected = { AA->GetComponentByType<verse::entity_registry_test_component>(), AAA->GetComponentByType<verse::entity_registry_test_component>() };
				const TArray<TNonNullPtr<verse::component>> Found = verse::SceneGraph::operator_U_2eFindAncestorComponents_U(DDD, verse::component::StaticClass());
				const TSet<TNonNullPtr<verse::component>> FoundSet(Found);

				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
				ENTITY_TEST_TRUE(TEXT("Returned collection contained some of the not expected result"), FoundSet.Intersect(NotExpected).IsEmpty());
			});

			It("Finds all ancestor components of a certain type", [this]()
			{
				const TSet<TNonNullPtr<verse::component>> Expected = { DD->GetComponentByType<verse::entity_registry_test_component>() };
				const TSet<TNonNullPtr<verse::component>> NotExpected = { AA->GetComponentByType<verse::entity_registry_test_component>(), AAA->GetComponentByType<verse::entity_registry_test_component>() };
				const TArray<TNonNullPtr<verse::component>> Found = verse::SceneGraph::operator_U_2eFindAncestorComponents_U(DDD, verse::entity_registry_test_component::StaticClass());
				const TSet<TNonNullPtr<verse::component>> FoundSet(Found);

				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
				ENTITY_TEST_TRUE(TEXT("Returned collection contained some of the not expected result"), FoundSet.Intersect(NotExpected).IsEmpty());
			});

			It("Returns an empty array if no matches are found", [this]()
			{
				const TSet<TNonNullPtr<verse::component>> Expected;
				const TArray<TNonNullPtr<verse::component>> Found = verse::SceneGraph::operator_U_2eFindAncestorComponents_U(DDD, verse::entity_registry_unused_test_component::StaticClass());

				ENTITY_TEST_EQUAL(TEXT("Incorrect elements found in search"), Found.Num(), 0);
			});
		});
	}

} // FEntityQueryTest

#endif // WITH_AUTOMATION_WORKER

#undef LOCTEXT_NAMESPACE
