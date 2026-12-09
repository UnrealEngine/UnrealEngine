// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

		// The component-type index in UEntityContainer registers an entity under every class in a
		// component's chain, so entities share bucket entries for common base types. These cover the
		// eviction side of that: removing one component must not drop the owning entity from buckets
		// that its other live components still satisfy.
		Describe("SimulationEntity_FindComponents_AfterComponentRemoval", [this]()
		{
			It("Finds a subclass component when queried by its base type", [this]()
			{
				verse::entity_registry_derived_test_component* Derived = FEntityAutomationAccess::CreateComponent<verse::entity_registry_derived_test_component>(AA);
				ENTITY_TEST_NOT_NULL(TEXT("Failed to create the derived component"), Derived);

				const TArray<TNonNullPtr<verse::component>> Found = verse::SceneGraph::operator_U_2eFindDescendantComponents_U(SimulationEntity, verse::entity_registry_base_test_component::StaticClass());
				const TSet<TNonNullPtr<verse::component>> FoundSet(Found);

				ENTITY_TEST_TRUE(TEXT("A component queried by its base type was not found through the registry"),
					FoundSet.Contains(TNonNullPtr<verse::component>(Derived)));
			});

			It("Stops returning an entity's components once it leaves the scene", [this]()
			{
				verse::entity_registry_test_component* Component = FEntityAutomationAccess::CreateComponent<verse::entity_registry_test_component>(AAA);
				ENTITY_TEST_NOT_NULL(TEXT("Failed to create the component"), Component);

				// Precondition: the component is reachable while the entity is in the scene, so a hit after
				// removal below is a leaked registration rather than a component that was never registered.
				{
					const TArray<TNonNullPtr<verse::component>> FoundBefore = verse::SceneGraph::operator_U_2eFindDescendantComponents_U(SimulationEntity, verse::component::StaticClass());
					const TSet<TNonNullPtr<verse::component>> FoundBeforeSet(FoundBefore);
					ENTITY_TEST_TRUE(TEXT("Expecting the component to be found while its entity is in the scene"),
						FoundBeforeSet.Contains(TNonNullPtr<verse::component>(Component)));
				}

				AAA->RemoveFromParent();

				const TArray<TNonNullPtr<verse::component>> Found = verse::SceneGraph::operator_U_2eFindDescendantComponents_U(SimulationEntity, verse::component::StaticClass());
				const TSet<TNonNullPtr<verse::component>> FoundSet(Found);

				ENTITY_TEST_FALSE(TEXT("An entity that left the scene is still registered for its component types"),
					FoundSet.Contains(TNonNullPtr<verse::component>(Component)));
			});

			It("Finds an entity's remaining components after another component is removed", [this]()
			{
				verse::entity_registry_test_component* Removed = FEntityAutomationAccess::CreateComponent<verse::entity_registry_test_component>(AA);
				verse::entity_registry_other_test_component* Kept = FEntityAutomationAccess::CreateComponent<verse::entity_registry_other_test_component>(AA);
				ENTITY_TEST_NOT_NULL(TEXT("Failed to create the component to be removed"), Removed);
				ENTITY_TEST_NOT_NULL(TEXT("Failed to create the component to be kept"), Kept);

				ENTITY_TEST_TRUE(TEXT("Failed to remove the component"), FEntityAutomationAccess::RemoveComponent(AA, Removed));

				// Precondition: the kept component is still on the entity, so a miss below is an index defect
				// rather than a broken setup.
				ENTITY_TEST_EQUAL(TEXT("Expecting the kept component to still be on the entity"),
					static_cast<verse::component*>(AA->GetComponentByType<verse::entity_registry_other_test_component>()),
					static_cast<verse::component*>(Kept));

				const TArray<TNonNullPtr<verse::component>> Found = verse::SceneGraph::operator_U_2eFindDescendantComponents_U(SimulationEntity, verse::component::StaticClass());
				const TSet<TNonNullPtr<verse::component>> FoundSet(Found);

				ENTITY_TEST_TRUE(TEXT("Removing one component hid the entity's remaining components from the registry"),
					FoundSet.Contains(TNonNullPtr<verse::component>(Kept)));
			});

			It("Finds a replacement subclass component when the replaced base component removal was queued", [this]()
			{
				ENTITY_TEST_NOT_NULL(TEXT("Failed to create the base component"),
					FEntityAutomationAccess::CreateComponent<verse::entity_registry_base_test_component>(AA));

				// Adding this component performs the replace from inside its own AddedToScene notification,
				// mirroring the archetype mutator: the base removal is queued while the subclass addition
				// notifies immediately, so the subclass registers before the base unregisters.
				ENTITY_TEST_NOT_NULL(TEXT("Failed to create the replacing component"),
					FEntityAutomationAccess::CreateComponent<verse::entity_registry_replacing_test_component>(AA));

				verse::entity_registry_derived_test_component* Derived = AA->GetComponentByType<verse::entity_registry_derived_test_component>();
				ENTITY_TEST_NOT_NULL(TEXT("The replace did not leave a derived component on the entity"), Derived);

				// Precondition: the derived component is the entity's only base-typed component, so a miss
				// below is an index defect rather than a broken replace.
				ENTITY_TEST_EQUAL(TEXT("Expecting the derived component to be the entity's only base-typed component"),
					static_cast<verse::component*>(AA->GetComponentByType<verse::entity_registry_base_test_component>()),
					static_cast<verse::component*>(Derived));

				const TArray<TNonNullPtr<verse::component>> Found = verse::SceneGraph::operator_U_2eFindDescendantComponents_U(SimulationEntity, verse::entity_registry_base_test_component::StaticClass());
				const TSet<TNonNullPtr<verse::component>> FoundSet(Found);

				ENTITY_TEST_TRUE(TEXT("The registry did not find the replacement subclass component queried by its base type"),
					FoundSet.Contains(TNonNullPtr<verse::component>(Derived)));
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
