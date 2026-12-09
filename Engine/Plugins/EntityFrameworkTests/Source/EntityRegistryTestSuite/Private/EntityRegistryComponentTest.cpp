// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Component.h"
#include "Entity.h"
#include "EntityRegistryComponent.h"
#include "EntityRegistryTestUtil.h"
#include "EntityRegistryUtil.h"
#include "EntityTestUtils.h"
#include "Misc/AutomationTest.h"
#include "Templates/NonNullSubclassOf.h"
#include "VerseContentScope.h"


#define LOCTEXT_NAMESPACE "EntityRegistryComponentTest"

#if WITH_AUTOMATION_WORKER

//----------------------------------------------------------------------//
// Entity registry component tests, the test suite tests that:
// - the correct entity_registry_component is found for entities in a nested entity hiearchy.
// - entities in a nested entity hiearchy with multiple entity_registry_components never are registered on more than one entity_registry_component at a time.
// - the query functions are returning correct results with respect to descendant traversal down into other entity_registry_component.
// - the query functions don't return duplicates.
//----------------------------------------------------------------------//
namespace FEntityRegistryComponentTest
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

	BEGIN_DEFINE_SPEC(FEntityRegistryComponentFixture, "SceneGraph.Entity.Query.EntityRegistryComponent", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
		DECLARE_ENTITY_REGISTRY_TEST_VARIABLES();
		verse::simulation_entity* SimulationEntity = nullptr;
		verse::simulation_entity* OtherSimulationEntity = nullptr;
		verse::entity_registry_component* EntityRegistryComponent = nullptr;
		verse::entity_registry_component* OtherEntityRegistryComponent = nullptr;
	
	END_DEFINE_SPEC(FEntityRegistryComponentFixture)

	void FEntityRegistryComponentFixture::Define()
	{
		BeforeEach([this]()
		{
			UE::SceneGraphUtil::SetIsTestingRuntimeFlow(true);
			UE::SceneGraphUtil::SetIsEnforcingOneComponentOfAType(true);

			INITIALIZE_ENTITY_REGISTRY_TEST_VARIABLES();
			
			SimulationEntity = ASimulationEntity::GetRootSimulationEntity(World);
			check(SimulationEntity);
			SimulationEntity->AddEntities({ Root });

			EntityRegistryComponent = verse::entity_registry_component::FindForEntity(Root);
			check(EntityRegistryComponent);

			OtherSimulationEntity = FEntityAutomationAccess::CreateEntity<verse::simulation_entity>(AAA);
			check(OtherSimulationEntity);
			OtherSimulationEntity->AddEntities({ OtherRoot });

			OtherEntityRegistryComponent = verse::entity_registry_component::FindForEntity(OtherRoot);
			check(OtherEntityRegistryComponent);
		});

		AfterEach([this]()
		{
			OtherRoot->RemoveFromParent();
			OtherSimulationEntity = nullptr;
			OtherEntityRegistryComponent = nullptr;

			Root->RemoveFromParent();
			SimulationEntity = nullptr;
			EntityRegistryComponent = nullptr;

			UNINITIALIZE_ENTITY_REGISTRY_TEST_VARIABLES();

			UE::SceneGraphUtil::SetIsTestingRuntimeFlow(false);
			UE::SceneGraphUtil::RestoreIsEnforcingOneComponentOfATypeDefaults();
		});

		Describe("entity_registry_component::FindForEntity", [this]()
		{
			It("Ensures the correct entity_registry_component is returned for all entities in the hierarchy", [this]()
			{
				ENTITY_TEST_NOT_NULL(TEXT("The root entity_registry_component is null"), EntityRegistryComponent);

				verse::entity_registry_component* QA = verse::entity_registry_component::FindForEntity(A);
				ENTITY_TEST_EQUAL(TEXT("The entity_registry_component is not the same as the root entity_registry_component"), EntityRegistryComponent, QA);

				verse::entity_registry_component* QAA = verse::entity_registry_component::FindForEntity(AA);
				ENTITY_TEST_EQUAL(TEXT("The entity_registry_component is not the same as the root entity_registry_component"), EntityRegistryComponent, QAA);

				verse::entity_registry_component* QAAA = verse::entity_registry_component::FindForEntity(AAA);
				ENTITY_TEST_EQUAL(TEXT("The entity_registry_component is not the same as the root entity_registry_component"), EntityRegistryComponent, QAAA);

				verse::entity_registry_component* QB = verse::entity_registry_component::FindForEntity(B);
				ENTITY_TEST_EQUAL(TEXT("The entity_registry_component is not the same as the root entity_registry_component"), EntityRegistryComponent, QB);

				verse::entity_registry_component* QBB = verse::entity_registry_component::FindForEntity(BB);
				ENTITY_TEST_EQUAL(TEXT("The entity_registry_component is not the same as the root entity_registry_component"), EntityRegistryComponent, QBB);

				verse::entity_registry_component* QBBB = verse::entity_registry_component::FindForEntity(BBB);
				ENTITY_TEST_EQUAL(TEXT("The entity_registry_component is not the same as the root entity_registry_component"), EntityRegistryComponent, QBBB);

				ENTITY_TEST_NOT_EQUAL(TEXT("Expecting different entity_registry_components for each simlation_entity subtree"), EntityRegistryComponent, OtherEntityRegistryComponent);

				ENTITY_TEST_NOT_NULL(TEXT("The root entity_registry_component is null"), OtherEntityRegistryComponent);

				verse::entity_registry_component* QD = verse::entity_registry_component::FindForEntity(D);
				ENTITY_TEST_EQUAL(TEXT("The entity_registry_component is not the same as the root entity_registry_component"), OtherEntityRegistryComponent, QD);

				verse::entity_registry_component* QDD = verse::entity_registry_component::FindForEntity(DD);
				ENTITY_TEST_EQUAL(TEXT("The entity_registry_component is not the same as the root entity_registry_component"), OtherEntityRegistryComponent, QDD);

				verse::entity_registry_component* QDDD = verse::entity_registry_component::FindForEntity(DDD);
				ENTITY_TEST_EQUAL(TEXT("The entity_registry_component is not the same as the root entity_registry_component"), OtherEntityRegistryComponent, QDDD);

				verse::entity_registry_component* QE = verse::entity_registry_component::FindForEntity(E);
				ENTITY_TEST_EQUAL(TEXT("The entity_registry_component is not the same as the root entity_registry_component"), OtherEntityRegistryComponent, QE);

				verse::entity_registry_component* QEE = verse::entity_registry_component::FindForEntity(EE);
				ENTITY_TEST_EQUAL(TEXT("The entity_registry_component is not the same as the root entity_registry_component"), OtherEntityRegistryComponent, QEE);
				
				verse::entity_registry_component* QEEE = verse::entity_registry_component::FindForEntity(EEE);
				ENTITY_TEST_EQUAL(TEXT("The entity_registry_component is not the same as the root entity_registry_component"), OtherEntityRegistryComponent, QEEE);
			});
		});

		Describe("FindEntities", [this]()
		{
			It("Finds all registered entities of base type on EntityRegistryComponent", [this]()
			{
				const TSet<TNonNullPtr<verse::entity>> Expected = { Root, A, AA, AAA, B, BB, BBB, OtherSimulationEntity };
				const TSet<TNonNullPtr<verse::entity>> NotExpected = { SimulationEntity, OtherRoot, D, DD, DDD, E, EE, EEE };
				const TArray<TNonNullPtr<verse::entity>> Found = EntityRegistryComponent->FindEntities(verse::entity::StaticClass());
				const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
				ENTITY_TEST_TRUE(TEXT("Returned collection contained some of the not expected result"), FoundSet.Intersect(NotExpected).IsEmpty());
				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect elements found in search"), Found.Num(), Expected.Num());
			});

			It("Finds all entities of derived type on EntityRegistryComponent", [this]()
			{
				const TSet<TNonNullPtr<verse::entity>> Expected = { AA, BB };
				const TSet<TNonNullPtr<verse::entity>> NotExpected = { SimulationEntity, OtherRoot, D, DD, DDD, E, EE, EEE };
				const TArray<TNonNullPtr<verse::entity>> Found = EntityRegistryComponent->FindEntities(verse::entity_registry_test_entity::StaticClass());
				const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
				ENTITY_TEST_TRUE(TEXT("Returned collection contained some of the not expected result"), FoundSet.Intersect(NotExpected).IsEmpty());
				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect elements found in search"), Found.Num(), Expected.Num());
			});

			It("Finds no entities of unused type on EntityRegistryComponent", [this]()
			{
				const TSet<TNonNullPtr<verse::entity>> Expected;
				const TArray<TNonNullPtr<verse::entity>> Found = EntityRegistryComponent->FindEntities(verse::entity_registry_not_used_test_entity::StaticClass());

				ENTITY_TEST_EQUAL(TEXT("Incorrect elements found in search"), Found.Num(), 0);
			});

			It("Finds all registered entities of base type on OtherEntityRegistryComponent", [this]()
			{
				const TSet<TNonNullPtr<verse::entity>> Expected = { OtherRoot, D, DD, DDD, E, EE, EEE };
				const TSet<TNonNullPtr<verse::entity>> NotExpected = { SimulationEntity, OtherSimulationEntity, Root, A, AA, AAA, B, BB, BBB };
				const TArray<TNonNullPtr<verse::entity>> Found = OtherEntityRegistryComponent->FindEntities(verse::entity::StaticClass());
				const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
				ENTITY_TEST_TRUE(TEXT("Returned collection contained some of the not expected result"), FoundSet.Intersect(NotExpected).IsEmpty());
				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect elements found in search"), Found.Num(), Expected.Num());
			});

			It("Finds all entities of derived type on OtherEntityRegistryComponent", [this]()
			{
				const TSet<TNonNullPtr<verse::entity>> Expected = { DD, EE };
				const TSet<TNonNullPtr<verse::entity>> NotExpected = { SimulationEntity, OtherSimulationEntity, Root, A, AA, AAA, B, BB, BBB };
				const TArray<TNonNullPtr<verse::entity>> Found = OtherEntityRegistryComponent->FindEntities(verse::entity_registry_test_entity::StaticClass());
				const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
				ENTITY_TEST_TRUE(TEXT("Returned collection contained some of the not expected result"), FoundSet.Intersect(NotExpected).IsEmpty());
				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect elements found in search"), Found.Num(), Expected.Num());
			});

			It("Finds no entities of unused type on OtherEntityRegistryComponent", [this]()
			{
				const TSet<TNonNullPtr<verse::entity>> Expected;
				const TArray<TNonNullPtr<verse::entity>> Found = OtherEntityRegistryComponent->FindEntities(verse::entity_registry_not_used_test_entity::StaticClass());

				ENTITY_TEST_EQUAL(TEXT("Incorrect elements found in search"), Found.Num(), 0);
			});
		});

		Describe("FindEntitiesWithComponent", [this]()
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

			It("Finds all entities with component of base type on EntityRegistryComponent", [this]()
			{
				const TSet<TNonNullPtr<verse::entity>> Expected = { A, AA, B, BB, OtherSimulationEntity };
				const TSet<TNonNullPtr<verse::entity>> NotExpected = { SimulationEntity, OtherRoot, D, DD, DDD, E, EE, EEE };
				const TArray<TNonNullPtr<verse::entity>> Found = EntityRegistryComponent->FindEntitiesWithComponent(verse::component::StaticClass());
				const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
				ENTITY_TEST_TRUE(TEXT("Returned collection contained some of the not expected result"), FoundSet.Intersect(NotExpected).IsEmpty());
				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect elements found in search"), Found.Num(), Expected.Num());
			});

			It("Finds all entities with component of type on EntityRegistryComponent", [this]()
			{
				const TSet<TNonNullPtr<verse::entity>> Expected = { A, AA, B, BB };
				const TSet<TNonNullPtr<verse::entity>> NotExpected = { SimulationEntity, OtherSimulationEntity, OtherRoot, D, DD, DDD, E, EE, EEE };
				const TArray<TNonNullPtr<verse::entity>> Found = EntityRegistryComponent->FindEntitiesWithComponent(verse::entity_registry_test_component::StaticClass());
				const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
				ENTITY_TEST_TRUE(TEXT("Returned collection contained some of the not expected result"), FoundSet.Intersect(NotExpected).IsEmpty());
				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect elements found in search"), Found.Num(), Expected.Num());
			});

			It("Finds all entities with component of other type on EntityRegistryComponent", [this]()
			{
				const TSet<TNonNullPtr<verse::entity>> Expected = { AA, BB };
				const TSet<TNonNullPtr<verse::entity>> NotExpected = { SimulationEntity, OtherSimulationEntity, OtherRoot, D, DD, DDD, E, EE, EEE };
				const TArray<TNonNullPtr<verse::entity>> Found = EntityRegistryComponent->FindEntitiesWithComponent(verse::entity_registry_other_test_component::StaticClass());
				const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
				ENTITY_TEST_TRUE(TEXT("Returned collection contained some of the not expected result"), FoundSet.Intersect(NotExpected).IsEmpty());
				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect elements found in search"), Found.Num(), Expected.Num());
			});
#include "EntityRegistryUtil.h"

			It("Finds all entities with component of base type on OtherEntityRegistryComponent", [this]()
			{
				const TSet<TNonNullPtr<verse::entity>> Expected = { D, DD, E, EE };
				const TSet<TNonNullPtr<verse::entity>> NotExpected = { SimulationEntity, OtherSimulationEntity, Root, A, AA, AAA, B, BB, BBB };
				const TArray<TNonNullPtr<verse::entity>> Found = OtherEntityRegistryComponent->FindEntitiesWithComponent(verse::component::StaticClass());
				const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
				ENTITY_TEST_TRUE(TEXT("Returned collection contained some of the not expected result"), FoundSet.Intersect(NotExpected).IsEmpty());
				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect elements found in search"), Found.Num(), Expected.Num());
			});

			It("Finds all entities with component of type on OtherEntityRegistryComponent", [this]()
			{
				const TSet<TNonNullPtr<verse::entity>> Expected = { D, DD, E, EE };
				const TSet<TNonNullPtr<verse::entity>> NotExpected = { SimulationEntity, OtherSimulationEntity, Root, A, AA, AAA, B, BB, BBB };
				const TArray<TNonNullPtr<verse::entity>> Found = OtherEntityRegistryComponent->FindEntitiesWithComponent(verse::entity_registry_test_component::StaticClass());
				const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
				ENTITY_TEST_TRUE(TEXT("Returned collection contained some of the not expected result"), FoundSet.Intersect(NotExpected).IsEmpty());
				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect elements found in search"), Found.Num(), Expected.Num());
			});

			It("Finds all entities with component of other type on OtherEntityRegistryComponent", [this]()
			{
				const TSet<TNonNullPtr<verse::entity>> Expected = { DD, EE };
				const TSet<TNonNullPtr<verse::entity>> NotExpected = { SimulationEntity, OtherSimulationEntity, Root, A, AA, AAA, B, BB, BBB };
				const TArray<TNonNullPtr<verse::entity>> Found = OtherEntityRegistryComponent->FindEntitiesWithComponent(verse::entity_registry_other_test_component::StaticClass());
				const TSet<TNonNullPtr<verse::entity>> FoundSet(Found);

				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
				ENTITY_TEST_TRUE(TEXT("Returned collection contained some of the not expected result"), FoundSet.Intersect(NotExpected).IsEmpty());
				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect elements found in search"), Found.Num(), Expected.Num());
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
				FEntityAutomationAccess::CreateComponent<verse::entity_registry_other_test_component>(DD);
				FEntityAutomationAccess::CreateComponent<verse::entity_registry_test_component>(EE);
			});

			It("Finds all components of base type on EntityRegistryComponent", [this]()
			{
				const TSet<TNonNullPtr<verse::component>> Expected = { AA->GetComponentByType<verse::entity_registry_test_component>(), AA->GetComponentByType<verse::entity_registry_other_test_component>(), BB->GetComponentByType<verse::entity_registry_test_component>() };
				const TSet<TNonNullPtr<verse::component>> NotExpected = { DD->GetComponentByType<verse::entity_registry_test_component>(), DD->GetComponentByType<verse::entity_registry_other_test_component>(), EE->GetComponentByType<verse::entity_registry_test_component>() };
				const TArray<TNonNullPtr<verse::component>> Found = EntityRegistryComponent->FindComponents(verse::component::StaticClass());
				const TSet<TNonNullPtr<verse::component>> FoundSet(Found);

				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
				ENTITY_TEST_TRUE(TEXT("Returned collection contained some of the not expected result"), FoundSet.Intersect(NotExpected).IsEmpty());
				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect elements found in search"), Found.Num(), Expected.Num());
			});

			It("Finds all components of type on EntityRegistryComponent", [this]()
			{
				const TSet<TNonNullPtr<verse::component>> Expected = { AA->GetComponentByType<verse::entity_registry_test_component>(), BB->GetComponentByType<verse::entity_registry_test_component>() };
				const TSet<TNonNullPtr<verse::component>> NotExpected = { AA->GetComponentByType<verse::entity_registry_other_test_component>(), DD->GetComponentByType<verse::entity_registry_test_component>(), DD->GetComponentByType<verse::entity_registry_other_test_component>(), EE->GetComponentByType<verse::entity_registry_test_component>() };
				const TArray<TNonNullPtr<verse::component>> Found = EntityRegistryComponent->FindComponents(verse::entity_registry_test_component::StaticClass());
				const TSet<TNonNullPtr<verse::component>> FoundSet(Found);

				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
				ENTITY_TEST_TRUE(TEXT("Returned collection contained some of the not expected result"), FoundSet.Intersect(NotExpected).IsEmpty());
				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect elements found in search"), Found.Num(), Expected.Num());
			});

			It("Finds no components for unused component type on EntityRegistryComponent", [this]()
			{
				const TSet<TNonNullPtr<verse::component>> Expected;
				const TArray<TNonNullPtr<verse::component>> Found = EntityRegistryComponent->FindComponents(verse::entity_registry_unused_test_component::StaticClass());
				
				ENTITY_TEST_EQUAL(TEXT("Incorrect elements found in search"), Found.Num(), 0);
			});

			It("Finds all components of base type on OtherEntityRegistryComponent", [this]()
			{
				const TSet<TNonNullPtr<verse::component>> Expected = { DD->GetComponentByType<verse::entity_registry_test_component>(), DD->GetComponentByType<verse::entity_registry_other_test_component>(), EE->GetComponentByType<verse::entity_registry_test_component>() };
				const TSet<TNonNullPtr<verse::component>> NotExpected = { AA->GetComponentByType<verse::entity_registry_test_component>(), AA->GetComponentByType<verse::entity_registry_other_test_component>(), BB->GetComponentByType<verse::entity_registry_test_component>() };
				const TArray<TNonNullPtr<verse::component>> Found = OtherEntityRegistryComponent->FindComponents(verse::component::StaticClass());
				const TSet<TNonNullPtr<verse::component>> FoundSet(Found);

				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
				ENTITY_TEST_TRUE(TEXT("Returned collection contained some of the not expected result"), FoundSet.Intersect(NotExpected).IsEmpty());
				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect elements found in search"), Found.Num(), Expected.Num());
			});

			It("Finds all components of type on OtherEntityRegistryComponent", [this]()
			{
				const TSet<TNonNullPtr<verse::component>> Expected = { DD->GetComponentByType<verse::entity_registry_test_component>(), EE->GetComponentByType<verse::entity_registry_test_component>() };
				const TSet<TNonNullPtr<verse::component>> NotExpected = { AA->GetComponentByType<verse::entity_registry_test_component>(), AA->GetComponentByType<verse::entity_registry_other_test_component>(), BB->GetComponentByType<verse::entity_registry_test_component>(), DD->GetComponentByType<verse::entity_registry_other_test_component>() };
				const TArray<TNonNullPtr<verse::component>> Found = OtherEntityRegistryComponent->FindComponents(verse::entity_registry_test_component::StaticClass());
				const TSet<TNonNullPtr<verse::component>> FoundSet(Found);

				ENTITY_TEST_TRUE(TEXT("Returned collection did not contain the expected result"), FoundSet.Includes(Expected));
				ENTITY_TEST_TRUE(TEXT("Returned collection contained some of the not expected result"), FoundSet.Intersect(NotExpected).IsEmpty());
				ENTITY_TEST_EQUAL(TEXT("Returned collection contained duplicates"), Found.Num(), FoundSet.Num());
				ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Incorrect elements found in search"), Found.Num(), Expected.Num());
			});

			It("Finds no components for unused component type on OtherEntityRegistryComponent", [this]()
			{
				const TSet<TNonNullPtr<verse::component>> Expected;
				const TArray<TNonNullPtr<verse::component>> Found = OtherEntityRegistryComponent->FindComponents(verse::entity_registry_unused_test_component::StaticClass());

				ENTITY_TEST_EQUAL(TEXT("Incorrect elements found in search"), Found.Num(), 0);
			});
		});
	}

} // FEntityRegistryComponentTest

#endif // WITH_AUTOMATION_WORKER

#undef LOCTEXT_NAMESPACE
