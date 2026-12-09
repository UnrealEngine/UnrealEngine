// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Component.h"
#include "Entity.h"
#include "EntityTestUtils.h"
#include "EntityVerseEngineSubsystem.h"
#include "IVerseNativeModule.h"
#include "Misc/AutomationTest.h"
#include "TransformEntityComponent.h"
#include "Utils/ContentScopeRepository.h"
#include "VerseFunctionReport.h"
#include "VersePredictsContext.h"

#if WITH_VERSE_COMPILER && WITH_VERSE_BPVM
#include "VerseInteropTypes.h"
#include "uLang/Semantics/SemanticClass.h"
#include "uLang/Semantics/SemanticFunction.h"
#include "uLang/Semantics/SemanticProgram.h"
#include "uLang/Semantics/Signature.h"
#endif

#define LOCTEXT_NAMESPACE "EntityTest"

#if WITH_AUTOMATION_WORKER

namespace FEntityTest
{

//----------------------------------------------------------------------//
// Test Setup and Helpers
//----------------------------------------------------------------------//
#define ENTITY_VERSE_API_TEST_HARNESS                       \
	FEntityTestHelpers::FEntityTestContext TestContext;     \
	UWorld* World = TestContext.TestWorld;                  \
	check(World);                                           \
	verse::entity* Entity = NewObject<verse::entity>(World);\
	check(Entity);                                          \
	ON_SCOPE_EXIT                                           \
	{                                                       \
		FEntityTestHelpers::RemoveTedsEntityData(Entity);   \
		FEntityAutomationAccess::Shutdown(Entity, World);   \
	};

//----------------------------------------------------------------------//
// Tests
//----------------------------------------------------------------------//
	BEGIN_DEFINE_SPEC(FEntityVerseApiTestsFixture, "SceneGraph.Entity.VerseApi", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
	END_DEFINE_SPEC(FEntityVerseApiTestsFixture)

	void FEntityVerseApiTestsFixture::Define()
	{
		BeforeEach([]()
		{
			UE::SceneGraphUtil::SetIsTestingRuntimeFlow(true);
			UE::SceneGraphUtil::SetIsEnforcingOneComponentOfAType(true);
		});

		AfterEach([]()
		{
			UE::SceneGraphUtil::SetIsTestingRuntimeFlow(false);
			UE::SceneGraphUtil::RestoreIsEnforcingOneComponentOfATypeDefaults();
		});

		Describe("EntityParenting", [this]()
		{
			It("FailsWhenParentUnset", [this]()
			{
				ENTITY_VERSE_API_TEST_HARNESS

				ENTITY_TEST_FALSE(TEXT("Expecting GetParent to fail"), Entity->GetParent().IsSet());
			});

			It("ReturnsParent", [this]()
			{
				ENTITY_VERSE_API_TEST_HARNESS
				verse::entity* SubEntity = NewObject<verse::entity>();
				Entity->AddEntities(TArray<TNonNullPtr<verse::entity>>({SubEntity}));

				ENTITY_TEST_EQUAL(TEXT("Expecting GetParent to return Entity"), GetRawPointerOrNull(SubEntity->GetParent()), Entity);
			});

			It("InitializeWhenParenting", [this]()
			{
				ENTITY_VERSE_API_TEST_HARNESS

				FEntityAutomationAccess::NotifyInitialize(Entity, World);
				
				verse::entity* SubEntity = NewObject<verse::entity>();
				Entity->AddEntities(TArray<TNonNullPtr<verse::entity>>({SubEntity}));

				ENTITY_TEST_EQUAL(TEXT("Expecting SubEntity to be initialized to match parent entity state"), FEntityAutomationAccess::GetNotificationState(SubEntity), EEntityNotificationState::Initialized);
			});

			It("AddToWorldWhenParenting", [this]()
			{
				ENTITY_VERSE_API_TEST_HARNESS

				FEntityAutomationAccess::NotifyInitialize(Entity, World);
				FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
				
				verse::entity* SubEntity = NewObject<verse::entity>();
				Entity->AddEntities(TArray<TNonNullPtr<verse::entity>>({SubEntity}));

				ENTITY_TEST_EQUAL(TEXT("Expecting SubEntity to be initialized to match parent entity state"), FEntityAutomationAccess::GetNotificationState(SubEntity), EEntityNotificationState::AddedToScene);
			});

			It("BeginSimulationWhenParenting", [this]()
			{
				ENTITY_VERSE_API_TEST_HARNESS

				FEntityAutomationAccess::NotifyInitialize(Entity, World);
				FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
				FEntityAutomationAccess::NotifyBeginSimulation(Entity);
				
				verse::entity* SubEntity = NewObject<verse::entity>();
				Entity->AddEntities(TArray<TNonNullPtr<verse::entity>>({SubEntity}));

				ENTITY_TEST_EQUAL(TEXT("Expecting SubEntity to be initialized to match parent entity state"), FEntityAutomationAccess::GetNotificationState(SubEntity), EEntityNotificationState::BeganSimulation);
			});

			It("RemovesFromSceneOnRemoveFromParent", [this]()
			{
				ENTITY_VERSE_API_TEST_HARNESS

				FEntityAutomationAccess::NotifyInitialize(Entity, World);
				FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
				FEntityAutomationAccess::NotifyBeginSimulation(Entity);
				
				verse::entity* SubEntity = NewObject<verse::entity>();
				Entity->AddEntities(TArray<TNonNullPtr<verse::entity>>({SubEntity}));

				ENTITY_TEST_EQUAL(TEXT("Expecting SubEntity to be initialized to match parent entity state"), FEntityAutomationAccess::GetNotificationState(SubEntity), EEntityNotificationState::BeganSimulation);
				ENTITY_TEST_EQUAL(TEXT("Expecting GetParent to be the Entity"), GetRawPointerOrNull(SubEntity->GetParent()), Entity);

				SubEntity->RemoveFromParent();
				ENTITY_TEST_EQUAL(TEXT("Expecting SubEntity to be uninitialized when RemoveFromParent is called"), FEntityAutomationAccess::GetNotificationState(SubEntity), EEntityNotificationState::Uninitialized);
				ENTITY_TEST_FALSE(TEXT("Expecting GetParent to fail"), SubEntity->GetParent().IsSet());
			});

			It("GetSubEntities", [this]()
			{
				ENTITY_VERSE_API_TEST_HARNESS

				verse::entity* SubEntity1 = NewObject<verse::entity>();
				verse::entity* SubEntity2 = NewObject<verse::entity>();
				Entity->AddEntities(TArray<TNonNullPtr<verse::entity>>({SubEntity1, SubEntity2}));

				TArray<TNonNullPtr<verse::entity>> Children = Entity->GetEntities();
				ENTITY_TEST_EQUAL(TEXT("Expecting 2 child entities"), Children.Num(), 2);
				ENTITY_TEST_TRUE(TEXT("Expecting to find SubEntity"), Children.Find(SubEntity1) >= 0);
				ENTITY_TEST_TRUE(TEXT("Expecting to find SubEntity2"), Children.Find(SubEntity2) >= 0);
			});

			It("ReparentEntities", [this]()
			{
				ENTITY_VERSE_API_TEST_HARNESS

				verse::entity* SubEntity1 = NewObject<verse::entity>();
				verse::entity* SubEntity2 = NewObject<verse::entity>();
				Entity->AddEntities(TArray<TNonNullPtr<verse::entity>>({SubEntity1, SubEntity2}));
				verse::entity* SubSubEntity = NewObject<verse::entity>();
				SubEntity1->AddEntities(TArray<TNonNullPtr<verse::entity>>({SubSubEntity}));

				ENTITY_TEST_EQUAL(TEXT("Expecting GetParent to return SubEntity1"), GetRawPointerOrNull(SubSubEntity->GetParent()), SubEntity1);
				ENTITY_TEST_TRUE(TEXT("Expecting to find SubSubEntity in SubEntity1"), SubEntity1->GetEntities().Find(SubSubEntity) >= 0);

				// Reparent after initial parenting
				SubEntity2->AddEntities(TArray<TNonNullPtr<verse::entity>>({SubSubEntity}));
				ENTITY_TEST_EQUAL(TEXT("Expecting GetParent to return SubEntity2"), GetRawPointerOrNull(SubSubEntity->GetParent()), SubEntity2);
				ENTITY_TEST_TRUE(TEXT("Expecting to find SubSubEntity in SubEntity2"), SubEntity2->GetEntities().Find(SubSubEntity) >= 0);
				ENTITY_TEST_TRUE(TEXT("Expecting not to find SubSubEntity in SubEntity1"), SubEntity1->GetEntities().Find(SubSubEntity) < 0);
			});
		});

		Describe("EntityAddComponents", [this]()
		{
			It("AddsSingleComponent", [this]()
			{
				ENTITY_VERSE_API_TEST_HARNESS
				verse::component* Comp1 = NewObject<verse::lambda_test_component>(Entity);
				Entity->AddComponents(TArray<TNonNullPtr<verse::component>>({Comp1}));

				ENTITY_TEST_EQUAL(TEXT("Expecting entity to have 1 component"), FEntityAutomationAccess::GetNumEntityComponents(Entity), 1);
			});

			It("AddsMultipleComponentsOfDifferentTypes", [this]()
			{
				ENTITY_VERSE_API_TEST_HARNESS
				verse::component* Comp1 = NewObject<verse::lambda_test_component>(Entity);
				verse::component* Comp2 = NewObject<verse::lambda_test_component_2>(Entity);
				Entity->AddComponents(TArray<TNonNullPtr<verse::component>>({Comp1, Comp2}));

				ENTITY_TEST_EQUAL(TEXT("Expecting entity to have 2 component"), FEntityAutomationAccess::GetNumEntityComponents(Entity), 2);
			});

			It("InvokesLifetimeFunctionsWhenEntityInitialized", [this]()
			{
				ENTITY_VERSE_API_TEST_HARNESS
				FEntityAutomationAccess::NotifyInitialize(Entity, World);

				verse::component* Comp1 = NewObject<verse::lambda_test_component>(Entity);
				verse::component* Comp2 = NewObject<verse::lambda_test_component_2>(Entity);
				Entity->AddComponents(TArray<TNonNullPtr<verse::component>>({Comp1, Comp2}));

				ENTITY_TEST_EQUAL(TEXT("Expecting the component to be initialized"), FComponentAutomationAccess::GetNotificationState(Comp1), EEntityNotificationState::Initialized);
				ENTITY_TEST_EQUAL(TEXT("Expecting the component to be initialized"), FComponentAutomationAccess::GetNotificationState(Comp2), EEntityNotificationState::Initialized);
			});

			It("InvokesLifetimeFunctionsWhenEntityAddedToScene", [this]()
			{
				ENTITY_VERSE_API_TEST_HARNESS
				FEntityAutomationAccess::NotifyInitialize(Entity, World);
				FEntityAutomationAccess::NotifyAddedToScene(Entity, World);

				verse::lambda_test_component* Comp1 = NewObject<verse::lambda_test_component>(Entity);
				verse::lambda_test_component_2* Comp2 = NewObject<verse::lambda_test_component_2>(Entity);
				int InitCount = 0;
				int AddedCount = 0;
				Comp1->OnInitializedFunc = [this, &InitCount, &AddedCount]()
				{
					ENTITY_TEST_EQUAL(TEXT("Expecting the components to both be Initialized before any AddedToScene calls"), AddedCount, 0);
					InitCount++;
				};
				Comp2->OnInitializedFunc = [this, &InitCount, &AddedCount]()
				{
					ENTITY_TEST_EQUAL(TEXT("Expecting the components to both be Initialized before any AddedToScene calls"), AddedCount, 0);
					InitCount++;
				};
				Comp1->OnAddedToSceneFunc = [this, &InitCount, &AddedCount]()
				{
					ENTITY_TEST_EQUAL(TEXT("Expecting the components to both be Initialized before any AddedToScene calls"), InitCount, 2);
					AddedCount++;
				};
				Comp2->OnAddedToSceneFunc = [this, &InitCount, &AddedCount]()
				{
					ENTITY_TEST_EQUAL(TEXT("Expecting the components to both be Initialized before any AddedToScene calls"), InitCount, 2);
					AddedCount++;
				};

				Entity->AddComponents(TArray<TNonNullPtr<verse::component>>({Comp1, Comp2}));

				ENTITY_TEST_EQUAL(TEXT("Expecting the component to be initialized"), FComponentAutomationAccess::GetNotificationState(Comp1), EEntityNotificationState::AddedToScene);
				ENTITY_TEST_EQUAL(TEXT("Expecting the component to be initialized"), FComponentAutomationAccess::GetNotificationState(Comp2), EEntityNotificationState::AddedToScene);
				ENTITY_TEST_EQUAL(TEXT("Expecting the components to both be Initialized"), InitCount, 2);
				ENTITY_TEST_EQUAL(TEXT("Expecting the components to both be AddedToScene"), AddedCount, 2);
			});

			It("InvokesLifetimeFunctionsWhenEntitySimulating", [this]()
			{
				ENTITY_VERSE_API_TEST_HARNESS
				FEntityAutomationAccess::NotifyInitialize(Entity, World);
				FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
				FEntityAutomationAccess::NotifyBeginSimulation(Entity);

				verse::lambda_test_component* Comp1 = NewObject<verse::lambda_test_component>(Entity);
				verse::lambda_test_component_2* Comp2 = NewObject<verse::lambda_test_component_2>(Entity);
				int InitCount = 0;
				int AddedCount = 0;
				int PlayCount = 0;
				Comp1->OnInitializedFunc = [this, &InitCount, &AddedCount, &PlayCount]()
				{
					ENTITY_TEST_EQUAL(TEXT("Expecting the components to both be Initialized before any AddedToScene calls"), AddedCount, 0);
					ENTITY_TEST_EQUAL(TEXT("Expecting the components to both be Initialized before any BeginSimulation calls"), PlayCount, 0);
					InitCount++;
				};
				Comp2->OnInitializedFunc = [this, &InitCount, &AddedCount, &PlayCount]()
				{
					ENTITY_TEST_EQUAL(TEXT("Expecting the components to both be Initialized before any AddedToScene calls"), AddedCount, 0);
					ENTITY_TEST_EQUAL(TEXT("Expecting the components to both be Initialized before any BeginSimulation calls"), PlayCount, 0);
					InitCount++;
				};
				Comp1->OnAddedToSceneFunc = [this, &InitCount, &AddedCount, &PlayCount]()
				{
					ENTITY_TEST_EQUAL(TEXT("Expecting the components to both be Initialized before any AddedToScene calls"), InitCount, 2);
					ENTITY_TEST_EQUAL(TEXT("Expecting the components to both be AddedToScene before any BeginSimulation calls"), PlayCount, 0);
					AddedCount++;
				};
				Comp2->OnAddedToSceneFunc = [this, &InitCount, &AddedCount, &PlayCount]()
				{
					ENTITY_TEST_EQUAL(TEXT("Expecting the components to both be Initialized before any AddedToScene calls"), InitCount, 2);
					ENTITY_TEST_EQUAL(TEXT("Expecting the components to both be AddedToScene before any BeginSimulation calls"), PlayCount, 0);
					AddedCount++;
				};
				Comp1->OnBeginSimulationFunc = [this, &InitCount, &AddedCount, &PlayCount]()
				{
					ENTITY_TEST_EQUAL(TEXT("Expecting the components to both be Initialized before any AddedToScene calls"), InitCount, 2);
					ENTITY_TEST_EQUAL(TEXT("Expecting the components to both be AddedToScene before any BeginSimulation calls"), AddedCount, 2);
					PlayCount++;
				};
				Comp2->OnBeginSimulationFunc = [this, &InitCount, &AddedCount, &PlayCount]()
				{
					ENTITY_TEST_EQUAL(TEXT("Expecting the components to both be Initialized before any AddedToScene calls"), InitCount, 2);
					ENTITY_TEST_EQUAL(TEXT("Expecting the components to both be AddedToScene before any BeginSimulation calls"), AddedCount, 2);
					PlayCount++;
				};

				Entity->AddComponents(TArray<TNonNullPtr<verse::component>>({Comp1, Comp2}));

				ENTITY_TEST_EQUAL(TEXT("Expecting the component to be initialized"), FComponentAutomationAccess::GetNotificationState(Comp1), EEntityNotificationState::BeganSimulation);
				ENTITY_TEST_EQUAL(TEXT("Expecting the component to be initialized"), FComponentAutomationAccess::GetNotificationState(Comp2), EEntityNotificationState::BeganSimulation);
				ENTITY_TEST_EQUAL(TEXT("Expecting the components to both be Initialized"), InitCount, 2);
				ENTITY_TEST_EQUAL(TEXT("Expecting the components to both be AddedToScene"), AddedCount, 2);
				ENTITY_TEST_EQUAL(TEXT("Expecting the components to both be BeginSimulation"), PlayCount, 2);
			});
		});

		Describe("EntityGetComponents", [this]()
		{
			It("GetAnyComponent", [this]()
			{
				ENTITY_VERSE_API_TEST_HARNESS
				verse::lambda_test_component* Comp1 = NewObject<verse::lambda_test_component>(Entity);
				verse::lambda_test_component_2* Comp2 = NewObject<verse::lambda_test_component_2>(Entity);

				Entity->AddComponents(TArray<TNonNullPtr<verse::component>>({ Comp1, Comp2 }));

				// Check that calling GetComponent with base component type as argument does not crash.
				TOptional<TNonNullPtr<verse::component>> AnyComponent = Entity->GetComponent(verse::component::StaticClass());
			});

			It("GetSpecificComponent", [this]()
			{
				ENTITY_VERSE_API_TEST_HARNESS
				verse::lambda_test_component* Comp1 = NewObject<verse::lambda_test_component>(Entity);
				verse::lambda_test_component_2* Comp2 = NewObject<verse::lambda_test_component_2>(Entity);

				Entity->AddComponents(TArray<TNonNullPtr<verse::component>>({ Comp1, Comp2 }));

				TOptional<TNonNullPtr<verse::component>> LambdaComponent = Entity->GetComponent(verse::lambda_test_component::StaticClass());
				ENTITY_TEST_TRUE(TEXT("Expecting return optional to be set for lambda_test_component"), LambdaComponent.IsSet());
				ENTITY_TEST_TRUE(TEXT("Expecting to find Comp1 in AnyComponent"), LambdaComponent.GetValue().Get() == Comp1);
			});

			It("ContainsAllComponents", [this]()
			{
				ENTITY_VERSE_API_TEST_HARNESS
				verse::lambda_test_component* Comp1 = NewObject<verse::lambda_test_component>(Entity);
				verse::lambda_test_component_2* Comp2 = NewObject<verse::lambda_test_component_2>(Entity);

				Entity->AddComponents(TArray<TNonNullPtr<verse::component>>({Comp1, Comp2}));

				TArray<TNonNullPtr<verse::component>> Components = Entity->GetComponents();
				ENTITY_TEST_EQUAL(TEXT("Expecting two components"), Components.Num(), 2);
				ENTITY_TEST_TRUE(TEXT("Expecting to find Comp1"), Components.Find(Comp1) >= 0);
				ENTITY_TEST_TRUE(TEXT("Expecting to find Comp2"), Components.Find(Comp2) >= 0);
			});

			It("ContainsComponentsAddedDuringInitOfOtherComponents", [this]()
			{
				ENTITY_VERSE_API_TEST_HARNESS
				verse::lambda_test_component* Comp1 = NewObject<verse::lambda_test_component>(Entity);
				verse::lambda_test_component_2* Comp2;

				Comp1->OnInitializedFunc = [this, Entity, Comp1, &Comp2]()
				{
					Comp2 = NewObject<verse::lambda_test_component_2>(Entity);
					TArray<TNonNullPtr<verse::component>> NewComponents;
					NewComponents.Emplace(Comp2);
					Entity->AddComponents(NewComponents);

					TArray<TNonNullPtr<verse::component>> Components = Entity->GetComponents();
					ENTITY_TEST_EQUAL(TEXT("Expecting two components"), Components.Num(), 2);
					ENTITY_TEST_TRUE(TEXT("Expecting to find Comp1"), Components.Find(Comp1) >= 0);
					ENTITY_TEST_TRUE(TEXT("Expecting to find Comp2 right after it was added"), Components.Find(Comp2) >= 0);
				};

				Entity->AddComponents(TArray<TNonNullPtr<verse::component>>({Comp1}));

				FEntityAutomationAccess::NotifyInitialize(Entity, World);

				TArray<TNonNullPtr<verse::component>> Components = Entity->GetComponents();
				ENTITY_TEST_EQUAL(TEXT("Expecting two components"), Components.Num(), 2);
				ENTITY_TEST_TRUE(TEXT("Expecting to find Comp1 after initialization"), Components.Find(Comp1) >= 0);
				ENTITY_TEST_TRUE(TEXT("Expecting to find Comp2 after initialization"), Components.Find(Comp2) >= 0);
			});

			It("ContainsComponentsAddedDuringAddedToSceneOfOtherComponents", [this]()
			{
				ENTITY_VERSE_API_TEST_HARNESS
				verse::lambda_test_component* Comp1 = NewObject<verse::lambda_test_component>(Entity);
				verse::lambda_test_component_2* Comp2;

				Comp1->OnAddedToSceneFunc = [this, Entity, Comp1, &Comp2]()
				{
					Comp2 = NewObject<verse::lambda_test_component_2>(Entity);
					Entity->AddComponents(TArray<TNonNullPtr<verse::component>>({Comp2}));

					TArray<TNonNullPtr<verse::component>> Components = Entity->GetComponents();
					ENTITY_TEST_EQUAL(TEXT("Expecting two components"), Components.Num(), 2);
					ENTITY_TEST_TRUE(TEXT("Expecting to find Comp1"), Components.Find(Comp1) >= 0);
					ENTITY_TEST_TRUE(TEXT("Expecting to find Comp2 right after it was added"), Components.Find(Comp2) >= 0);
				};

				Entity->AddComponents(TArray<TNonNullPtr<verse::component>>({Comp1}));

				FEntityAutomationAccess::NotifyInitialize(Entity, World);
				FEntityAutomationAccess::NotifyAddedToScene(Entity, World);

				TArray<TNonNullPtr<verse::component>> Components = Entity->GetComponents();
				ENTITY_TEST_EQUAL(TEXT("Expecting two components"), Components.Num(), 2);
				ENTITY_TEST_TRUE(TEXT("Expecting to find Comp1 after initialization"), Components.Find(Comp1) >= 0);
				ENTITY_TEST_TRUE(TEXT("Expecting to find Comp2 after initialization"), Components.Find(Comp2) >= 0);
			});

			It("ContainsComponentsAddedDuringBeginSimulationOfOtherComponents", [this]()
			{
				ENTITY_VERSE_API_TEST_HARNESS
				verse::lambda_test_component* Comp1 = NewObject<verse::lambda_test_component>(Entity);
				verse::lambda_test_component_2* Comp2;

				Comp1->OnBeginSimulationFunc = [this, Entity, Comp1, &Comp2]()
				{
					Comp2 = NewObject<verse::lambda_test_component_2>(Entity);
					Entity->AddComponents(TArray<TNonNullPtr<verse::component>>({Comp2}));

					TArray<TNonNullPtr<verse::component>> Components = Entity->GetComponents();
					ENTITY_TEST_EQUAL(TEXT("Expecting two components"), Components.Num(), 2);
					ENTITY_TEST_TRUE(TEXT("Expecting to find Comp1"), Components.Find(Comp1) >= 0);
					ENTITY_TEST_TRUE(TEXT("Expecting to find Comp2 right after it was added"), Components.Find(Comp2) >= 0);
				};

				Entity->AddComponents(TArray<TNonNullPtr<verse::component>>({Comp1}));

				FEntityAutomationAccess::NotifyInitialize(Entity, World);
				FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
				FEntityAutomationAccess::NotifyBeginSimulation(Entity);

				TArray<TNonNullPtr<verse::component>> Components = Entity->GetComponents();
				ENTITY_TEST_EQUAL(TEXT("Expecting two components"), Components.Num(), 2);
				ENTITY_TEST_TRUE(TEXT("Expecting to find Comp1 after initialization"), Components.Find(Comp1) >= 0);
				ENTITY_TEST_TRUE(TEXT("Expecting to find Comp2 after initialization"), Components.Find(Comp2) >= 0);
			});

			It("GetsSpecificTypes", [this]()
			{
				ENTITY_VERSE_API_TEST_HARNESS
				verse::lambda_test_component* Comp1 = NewObject<verse::lambda_test_component>(Entity);
				verse::lambda_test_component_2* Comp2 = NewObject<verse::lambda_test_component_2>(Entity);

				Entity->AddComponents(TArray<TNonNullPtr<verse::component>>({Comp1, Comp2}));

				TOptional<TNonNullPtr<verse::component>> LambdaComponents = Entity->GetComponent(verse::lambda_test_component::StaticClass());
				TOptional<TNonNullPtr<verse::component>> Lambda2Components = Entity->GetComponent(verse::lambda_test_component_2::StaticClass());
				ENTITY_TEST_TRUE(TEXT("Expecting return optional to be set for lambda_test_component"), LambdaComponents.IsSet());
				ENTITY_TEST_TRUE(TEXT("Expecting return optional to be set for lambda_test_component_2"), Lambda2Components.IsSet());
				ENTITY_TEST_TRUE(TEXT("Expecting to find Comp1 in LambdaComponents"), LambdaComponents.GetValue().Get() == Comp1);
				ENTITY_TEST_TRUE(TEXT("Expecting to find Comp2 in LambdaComponents"), Lambda2Components.GetValue().Get() == Comp2);
			});
		});

		Describe("ComponentParenting", [this]()
		{
			// TODO: In the future we want to make Entity a non-optional field, so this requirement will change
			It("AddsEntitySetsParent", [this]()
			{
				ENTITY_VERSE_API_TEST_HARNESS

				verse::entity* SubEntity = NewObject<verse::entity>();
				Entity->AddEntities(TArray<TNonNullPtr<verse::entity>>({SubEntity}));

				verse::component* Comp1 = NewObject<verse::lambda_test_component>();
				SubEntity->AddComponents(TArray<TNonNullPtr<verse::component>>({Comp1}));

				ENTITY_TEST_EQUAL(TEXT("Comp1.Entity should not be cleared when disposing the component"), Comp1->GetEntity(), SubEntity);
				ENTITY_TEST_TRUE(TEXT("SubEntity should have a child reference to Comp1"), SubEntity->GetComponents().Find(Comp1) >= 0);
			});
		});

		Describe("ComponentLifetime", [this]()
		{
			It("StagesLifetimeSetupAcrossComponents", [this]()
			{
				ENTITY_VERSE_API_TEST_HARNESS

				bool Comp1Init = false;
				bool Comp1Scene = false;
				bool Comp1StartSim = false;
				bool Comp1Sim = false;

				bool Comp2Init = false;
				bool Comp2Scene = false;
				bool Comp2StartSim = false;
				bool Comp2Sim = false;

				verse::lambda_test_component* Comp1 = NewObject<verse::lambda_test_component>();
				Comp1->OnInitializedFunc = [this, &Comp1Init, &Comp1Scene, &Comp1StartSim, &Comp1Sim, &Comp2Init, &Comp2Scene, &Comp2StartSim, &Comp2Sim](){
					ENTITY_TEST_FALSE(TEXT("Comp1 should not have called OnInitialize yet"), Comp1Init);
					Comp1Init = true;
					ENTITY_TEST_FALSE(TEXT("Comp1 should not have called OnAddedToScene yet"), Comp1Scene);
					ENTITY_TEST_FALSE(TEXT("Comp1 should not have called OnBeginSimulation yet"), Comp1StartSim);
					ENTITY_TEST_FALSE(TEXT("Comp2 should not have called OnAddedToScene yet"), Comp2Scene);
					ENTITY_TEST_FALSE(TEXT("Comp2 should not have called OnBeginSimulation yet"), Comp2StartSim);
				};
				Comp1->OnAddedToSceneFunc = [this, &Comp1Init, &Comp1Scene, &Comp1StartSim, &Comp1Sim, &Comp2Init, &Comp2Scene, &Comp2StartSim, &Comp2Sim](){
					ENTITY_TEST_FALSE(TEXT("Comp1 should not have called OnAddedToScene yet"), Comp1Scene);
					Comp1Scene = true;
					ENTITY_TEST_TRUE(TEXT("Comp1 should have called OnInitialize already"), Comp1Init);
					ENTITY_TEST_FALSE(TEXT("Comp1 should not have called OnBeginSimulation yet"), Comp1StartSim);
					ENTITY_TEST_TRUE(TEXT("Comp2 should have called OnInitialize already"), Comp2Init);
					ENTITY_TEST_FALSE(TEXT("Comp2 should not have called OnBeginSimulation yet"), Comp2StartSim);
				};
				Comp1->OnBeginSimulationFunc = [this, &Comp1Init, &Comp1Scene, &Comp1StartSim, &Comp1Sim, &Comp2Init, &Comp2Scene, &Comp2StartSim, &Comp2Sim](){
					ENTITY_TEST_FALSE(TEXT("Comp1 should not have called OnBeginSimulation yet yet"), Comp1StartSim);
					Comp1StartSim = true;
					ENTITY_TEST_TRUE(TEXT("Comp1 should have called OnInitialize already"), Comp1Init);
					ENTITY_TEST_TRUE(TEXT("Comp1 should have called OnAddedToScene already"), Comp1Scene);
					ENTITY_TEST_TRUE(TEXT("Comp2 should have called OnInitialize already"), Comp2Init);
					ENTITY_TEST_TRUE(TEXT("Comp2 should have called OnAddedToScene already"), Comp2Scene);
				};
				Comp1->OnSimulateFunc = [this, &Comp1Init, &Comp1Scene, &Comp1StartSim, &Comp1Sim, &Comp2Init, &Comp2Scene, &Comp2StartSim, &Comp2Sim](){
					// Called immediately after Comp1->OnBeginSimulation
					ENTITY_TEST_FALSE(TEXT("Comp1 should not have called OnSimulate yet"), Comp1Sim);
					Comp1Sim = true;
					ENTITY_TEST_TRUE(TEXT("Comp1 should have called OnInitialize already"), Comp1Init);
					ENTITY_TEST_TRUE(TEXT("Comp1 should have called OnAddedToScene already"), Comp1Scene);
					ENTITY_TEST_TRUE(TEXT("Comp1 should have called OnBeginSimulation already"), Comp1StartSim);
					ENTITY_TEST_TRUE(TEXT("Comp2 should have called OnInitialize already"), Comp1Init);
					ENTITY_TEST_TRUE(TEXT("Comp2 should have called OnAddedToScene already"), Comp1Scene);
				};

				verse::lambda_test_component_2* Comp2 = NewObject<verse::lambda_test_component_2>();
				Comp2->OnInitializedFunc = [this, &Comp1Init, &Comp1Scene, &Comp1StartSim, &Comp1Sim, &Comp2Init, &Comp2Scene, &Comp2StartSim, &Comp2Sim](){
					ENTITY_TEST_FALSE(TEXT("Comp1 should not have called OnInitialize yet"), Comp2Init);
					Comp2Init = true;
					ENTITY_TEST_FALSE(TEXT("Comp1 should not have called OnAddedToScene yet"), Comp1Scene);
					ENTITY_TEST_FALSE(TEXT("Comp1 should not have called OnBeginSimulation yet"), Comp1StartSim);
					ENTITY_TEST_FALSE(TEXT("Comp2 should not have called OnAddedToScene yet"), Comp2Scene);
					ENTITY_TEST_FALSE(TEXT("Comp2 should not have called OnBeginSimulation yet"), Comp2StartSim);
				};
				Comp2->OnAddedToSceneFunc = [this, &Comp1Init, &Comp1Scene, &Comp1StartSim, &Comp1Sim, &Comp2Init, &Comp2Scene, &Comp2StartSim, &Comp2Sim](){
					ENTITY_TEST_FALSE(TEXT("Comp2 should not have called OnAddedToScene yet"), Comp2Scene);
					Comp2Scene = true;
					ENTITY_TEST_TRUE(TEXT("Comp1 should have called OnInitialize already"), Comp1Init);
					ENTITY_TEST_FALSE(TEXT("Comp1 should not have called OnBeginSimulation yet"), Comp1StartSim);
					ENTITY_TEST_TRUE(TEXT("Comp2 should have called OnInitialize already"), Comp2Init);
					ENTITY_TEST_FALSE(TEXT("Comp2 should not have called OnBeginSimulation yet"), Comp2StartSim);
				};
				Comp2->OnBeginSimulationFunc = [this, &Comp1Init, &Comp1Scene, &Comp1StartSim, &Comp1Sim, &Comp2Init, &Comp2Scene, &Comp2StartSim, &Comp2Sim](){
					ENTITY_TEST_FALSE(TEXT("Comp2 should not have called OnBeginSimulation yet yet"), Comp2StartSim);
					Comp2StartSim = true;
					ENTITY_TEST_TRUE(TEXT("Comp1 should have called OnInitialize already"), Comp1Init);
					ENTITY_TEST_TRUE(TEXT("Comp1 should have called OnAddedToScene already"), Comp1Scene);
					ENTITY_TEST_TRUE(TEXT("Comp2 should have called OnInitialize already"), Comp2Init);
					ENTITY_TEST_TRUE(TEXT("Comp2 should have called OnAddedToScene already"), Comp2Scene);
				};
				Comp2->OnSimulateFunc = [this, &Comp1Init, &Comp1Scene, &Comp1StartSim, &Comp1Sim, &Comp2Init, &Comp2Scene, &Comp2StartSim, &Comp2Sim](){
					// Called immediately after Comp2->OnBeginSimulation
					ENTITY_TEST_FALSE(TEXT("Comp2 should not have called OnSimulate yet"), Comp2Sim);
					Comp2Sim = true;
					ENTITY_TEST_TRUE(TEXT("Comp1 should have called OnInitialize already"), Comp1Init);
					ENTITY_TEST_TRUE(TEXT("Comp1 should have called OnAddedToScene already"), Comp1Scene);
					ENTITY_TEST_TRUE(TEXT("Comp2 should have called OnInitialize already"), Comp1Init);
					ENTITY_TEST_TRUE(TEXT("Comp2 should have called OnAddedToScene already"), Comp1Scene);
					ENTITY_TEST_TRUE(TEXT("Comp2 should have called OnBeginSimulation already"), Comp2StartSim);
				};

				FEntityAutomationAccess::NotifyInitialize(Entity, World);
				FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
				FEntityAutomationAccess::NotifyBeginSimulation(Entity);

				Entity->AddComponents(TArray<TNonNullPtr<verse::component>>({Comp1, Comp2}));

				ENTITY_TEST_TRUE(TEXT("Comp1 should have called OnInitialize already"), Comp1Init);
				ENTITY_TEST_TRUE(TEXT("Comp1 should have called OnAddedToScene already"), Comp1Scene);
				ENTITY_TEST_TRUE(TEXT("Comp1 should have called OnBeginSimulation already"), Comp1StartSim);
				ENTITY_TEST_TRUE(TEXT("Comp1 should have called OnSimulate already"), Comp1Sim);
				ENTITY_TEST_TRUE(TEXT("Comp2 should have called OnInitialize already"), Comp2Init);
				ENTITY_TEST_TRUE(TEXT("Comp2 should have called OnAddedToScene already"), Comp2Scene);
				ENTITY_TEST_TRUE(TEXT("Comp2 should have called OnBeginSimulation already"), Comp2StartSim);
				ENTITY_TEST_TRUE(TEXT("Comp2 should have called OnSimulate already"), Comp2Sim);
			});

			It("StagesLifetimeShutdownAcrossComponents", [this]()
			{
				ENTITY_VERSE_API_TEST_HARNESS

				bool Comp1Sim = false;
				bool Comp1SimCancelled = false;
				bool Comp1EndSim = false;
				bool Comp1RemovingScene = false;
				bool Comp1Uninit = false;

				bool Comp2Sim = false;
				bool Comp2SimCancelled = false;
				bool Comp2EndSim = false;
				bool Comp2RemovingScene = false;
				bool Comp2Uninit = false;

				verse::lambda_test_component* Comp1 = NewObject<verse::lambda_test_component>();
				Comp1->OnSimulateFunc = [this, &Comp1Sim, &Comp1SimCancelled, &Comp1EndSim, &Comp1RemovingScene, &Comp1Uninit, &Comp2Sim, &Comp2SimCancelled, &Comp2EndSim, &Comp2RemovingScene, &Comp2Uninit](){
					ENTITY_TEST_FALSE(TEXT("Comp1 should not have called OnSimulate yet"), Comp1Sim);
					Comp1Sim = true;
					ENTITY_TEST_FALSE(TEXT("Comp1 should not have cancelled OnSimulate yet"), Comp1SimCancelled);
					ENTITY_TEST_FALSE(TEXT("Comp1 should not have called OnRemovingFromScene yet"), Comp1RemovingScene);
					ENTITY_TEST_FALSE(TEXT("Comp1 should not have called OnUninintialize yet"), Comp1Uninit);
					ENTITY_TEST_FALSE(TEXT("Comp2 should not have called OnRemovingFromScene yet"), Comp2RemovingScene);
					ENTITY_TEST_FALSE(TEXT("Comp2 should not have called OnUninitialize yet"), Comp2Uninit);
				};
				Comp1->OnSimulateCancelledFunc = [this, &Comp1Sim, &Comp1SimCancelled, &Comp1EndSim, &Comp1RemovingScene, &Comp1Uninit, &Comp2Sim, &Comp2SimCancelled, &Comp2EndSim, &Comp2RemovingScene, &Comp2Uninit](){
					ENTITY_TEST_FALSE(TEXT("Comp1 should not have cancelled OnSimulate yet"), Comp1SimCancelled);
					Comp1SimCancelled = true;
					ENTITY_TEST_TRUE(TEXT("Comp1 should have called OnSimulate already"), Comp1Sim);
					ENTITY_TEST_FALSE(TEXT("Comp1 should not have called OnRemovingFromScene yet"), Comp1RemovingScene);
					ENTITY_TEST_FALSE(TEXT("Comp1 should not have called OnUninitializing yet"), Comp1Uninit);
					ENTITY_TEST_FALSE(TEXT("Comp2 should not have called OnRemovingFromScene yet"), Comp2RemovingScene);
					ENTITY_TEST_FALSE(TEXT("Comp2 should not have called OnUninitializing yet"), Comp2Uninit);
				};
				Comp1->OnEndSimulationFunc = [this, &Comp1Sim, &Comp1SimCancelled, &Comp1EndSim, &Comp1RemovingScene, &Comp1Uninit, &Comp2Sim, &Comp2SimCancelled, &Comp2EndSim, &Comp2RemovingScene, &Comp2Uninit](){
					ENTITY_TEST_FALSE(TEXT("Comp1 should not have called OnEndSimulation yet"), Comp1EndSim);
					Comp1EndSim = true;
					ENTITY_TEST_TRUE(TEXT("Comp1 should have called OnSimulate already"), Comp1Sim);
					ENTITY_TEST_TRUE(TEXT("Comp1 should have cancelled OnSimulate already"), Comp1SimCancelled);
					ENTITY_TEST_FALSE(TEXT("Comp1 should not have called OnRemovingFromScene yet"), Comp1RemovingScene);
					ENTITY_TEST_FALSE(TEXT("Comp1 should not have called OnUninitializing yet"), Comp1Uninit);
					ENTITY_TEST_FALSE(TEXT("Comp2 should not have called OnRemovingFromScene yet"), Comp2RemovingScene);
					ENTITY_TEST_FALSE(TEXT("Comp2 should not have called OnUninitializing yet"), Comp2Uninit);
				};
				Comp1->OnRemovingFromSceneFunc = [this, &Comp1Sim, &Comp1SimCancelled, &Comp1EndSim, &Comp1RemovingScene, &Comp1Uninit, &Comp2Sim, &Comp2SimCancelled, &Comp2EndSim, &Comp2RemovingScene, &Comp2Uninit](){
					ENTITY_TEST_FALSE(TEXT("Comp1 should not have called OnRemovingFromScene yet yet"), Comp1RemovingScene);
					Comp1RemovingScene = true;
					ENTITY_TEST_TRUE(TEXT("Comp1 should have called OnSimulate already"), Comp1Sim);
					ENTITY_TEST_TRUE(TEXT("Comp1 should have cancelled OnSimulate already"), Comp1SimCancelled);
					ENTITY_TEST_TRUE(TEXT("Comp1 should have called OnEndSimulation already"), Comp1EndSim);
					ENTITY_TEST_FALSE(TEXT("Comp1 should not have called OnUninitializing yet"), Comp1Uninit);
					ENTITY_TEST_TRUE(TEXT("Comp2 should have called OnEndSimulation already"), Comp1EndSim);
					ENTITY_TEST_FALSE(TEXT("Comp2 should not have called OnUninitializing yet"), Comp2Uninit);
				};
				Comp1->OnUninitializingFunc = [this, &Comp1Sim, &Comp1SimCancelled, &Comp1EndSim, &Comp1RemovingScene, &Comp1Uninit, &Comp2Sim, &Comp2SimCancelled, &Comp2EndSim, &Comp2RemovingScene, &Comp2Uninit](){
					ENTITY_TEST_FALSE(TEXT("Comp1 should not have called OnUninitializing yet yet"), Comp1Uninit);
					Comp1Uninit = true;
					ENTITY_TEST_TRUE(TEXT("Comp1 should have called OnSimulate already"), Comp1Sim);
					ENTITY_TEST_TRUE(TEXT("Comp1 should have cancelled OnSimulate already"), Comp1SimCancelled);
					ENTITY_TEST_TRUE(TEXT("Comp1 should have called OnEndSimulation already"), Comp1EndSim);
					ENTITY_TEST_TRUE(TEXT("Comp1 should have called OnRemovingFromScene already"), Comp1RemovingScene);
					ENTITY_TEST_TRUE(TEXT("Comp2 should have called OnEndSimulation already"), Comp1EndSim);
					ENTITY_TEST_TRUE(TEXT("Comp2 should have called OnRemovingFromScene already"), Comp2RemovingScene);
				};

				verse::lambda_test_component_2* Comp2 = NewObject<verse::lambda_test_component_2>();
				Comp2->OnSimulateFunc = [this, &Comp1Sim, &Comp1SimCancelled, &Comp1EndSim, &Comp1RemovingScene, &Comp1Uninit, &Comp2Sim, &Comp2SimCancelled, &Comp2EndSim, &Comp2RemovingScene, &Comp2Uninit](){
					ENTITY_TEST_FALSE(TEXT("Comp2 should not have called OnSimulate yet"), Comp2Sim);
					Comp2Sim = true;
					ENTITY_TEST_FALSE(TEXT("Comp1 should not have called OnRemovingFromScene yet"), Comp1RemovingScene);
					ENTITY_TEST_FALSE(TEXT("Comp1 should not have called OnUninintialize yet"), Comp1Uninit);
					ENTITY_TEST_FALSE(TEXT("Comp2 should not have cancelled OnSimulate yet"), Comp2SimCancelled);
					ENTITY_TEST_FALSE(TEXT("Comp2 should not have called OnRemovingFromScene yet"), Comp2RemovingScene);
					ENTITY_TEST_FALSE(TEXT("Comp2 should not have called OnUninitialize yet"), Comp2Uninit);
				};
				Comp2->OnSimulateCancelledFunc = [this, &Comp1Sim, &Comp1SimCancelled, &Comp1EndSim, &Comp1RemovingScene, &Comp1Uninit, &Comp2Sim, &Comp2SimCancelled, &Comp2EndSim, &Comp2RemovingScene, &Comp2Uninit](){
					ENTITY_TEST_FALSE(TEXT("Comp2 should not have cancelled OnSimulate yet"), Comp2SimCancelled);
					Comp2SimCancelled = true;
					ENTITY_TEST_FALSE(TEXT("Comp1 should not have called OnRemovingFromScene yet"), Comp1RemovingScene);
					ENTITY_TEST_FALSE(TEXT("Comp1 should not have called OnUninitializing yet"), Comp1Uninit);
					ENTITY_TEST_TRUE(TEXT("Comp2 should have called OnSimulate already"), Comp2Sim);
					ENTITY_TEST_FALSE(TEXT("Comp2 should not have called OnRemovingFromScene yet"), Comp2RemovingScene);
					ENTITY_TEST_FALSE(TEXT("Comp2 should not have called OnUninitializing yet"), Comp2Uninit);
				};
				Comp2->OnEndSimulationFunc = [this, &Comp1Sim, &Comp1SimCancelled, &Comp1EndSim, &Comp1RemovingScene, &Comp1Uninit, &Comp2Sim, &Comp2SimCancelled, &Comp2EndSim, &Comp2RemovingScene, &Comp2Uninit](){
					ENTITY_TEST_FALSE(TEXT("Comp2 should not have called OnEndSimulation yet"), Comp2EndSim);
					Comp2EndSim = true;
					ENTITY_TEST_FALSE(TEXT("Comp1 should not have called OnRemovingFromScene yet"), Comp1RemovingScene);
					ENTITY_TEST_FALSE(TEXT("Comp1 should not have called OnUninitializing yet"), Comp1Uninit);
					ENTITY_TEST_FALSE(TEXT("Comp2 should not have called OnRemovingFromScene yet"), Comp2RemovingScene);
					ENTITY_TEST_FALSE(TEXT("Comp2 should not have called OnUninitializing yet"), Comp2Uninit);
					ENTITY_TEST_TRUE(TEXT("Comp2 should have called OnSimulate already"), Comp2Sim);
					ENTITY_TEST_TRUE(TEXT("Comp2 should have cancelled OnSimulate already"), Comp2SimCancelled);
				};
				Comp2->OnRemovingFromSceneFunc = [this, &Comp1Sim, &Comp1SimCancelled, &Comp1EndSim, &Comp1RemovingScene, &Comp1Uninit, &Comp2Sim, &Comp2SimCancelled, &Comp2EndSim, &Comp2RemovingScene, &Comp2Uninit](){
					ENTITY_TEST_FALSE(TEXT("Comp2 should not have called OnRemovingFromScene yet yet"), Comp2RemovingScene);
					Comp2RemovingScene = true;
					ENTITY_TEST_TRUE(TEXT("Comp1 should have called OnEndSimulation already"), Comp1EndSim);
					ENTITY_TEST_FALSE(TEXT("Comp1 should not have called OnUninitializing yet"), Comp1Uninit);
					ENTITY_TEST_TRUE(TEXT("Comp2 should have called OnEndSimulation already"), Comp1EndSim);
					ENTITY_TEST_FALSE(TEXT("Comp2 should not have called OnUninitializing yet"), Comp2Uninit);
					ENTITY_TEST_TRUE(TEXT("Comp2 should have called OnSimulate already"), Comp2Sim);
					ENTITY_TEST_TRUE(TEXT("Comp2 should have cancelled OnSimulate already"), Comp2SimCancelled);
				};
				Comp2->OnUninitializingFunc = [this, &Comp1Sim, &Comp1SimCancelled, &Comp1EndSim, &Comp1RemovingScene, &Comp1Uninit, &Comp2Sim, &Comp2SimCancelled, &Comp2EndSim, &Comp2RemovingScene, &Comp2Uninit](){
					ENTITY_TEST_FALSE(TEXT("Comp2 should not have called OnUninitializing yet yet"), Comp2Uninit);
					Comp2Uninit = true;
					ENTITY_TEST_TRUE(TEXT("Comp1 should have called OnEndSimulation already"), Comp1EndSim);
					ENTITY_TEST_TRUE(TEXT("Comp1 should have called OnRemovingFromScene already"), Comp1RemovingScene);
					ENTITY_TEST_TRUE(TEXT("Comp2 should have called OnEndSimulation already"), Comp1EndSim);
					ENTITY_TEST_TRUE(TEXT("Comp2 should have called OnRemovingFromScene already"), Comp2RemovingScene);
					ENTITY_TEST_TRUE(TEXT("Comp2 should have called OnSimulate already"), Comp2Sim);
					ENTITY_TEST_TRUE(TEXT("Comp2 should have cancelled OnSimulate already"), Comp2SimCancelled);
				};

				FEntityAutomationAccess::NotifyInitialize(Entity, World);
				FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
				FEntityAutomationAccess::NotifyBeginSimulation(Entity);

				Entity->AddComponents(TArray<TNonNullPtr<verse::component>>({Comp1, Comp2}));
				FEntityAutomationAccess::Shutdown(Entity, World);

				ENTITY_TEST_TRUE(TEXT("Comp1 should have called OnEndSimulation already"), Comp1EndSim);
				ENTITY_TEST_TRUE(TEXT("Comp1 should have called OnRemovingFromScene already"), Comp1RemovingScene);
				ENTITY_TEST_TRUE(TEXT("Comp1 should have called OnUninitailize already"), Comp1Uninit);
				ENTITY_TEST_TRUE(TEXT("Comp2 should have called OnEndSimulation already"), Comp2EndSim);
				ENTITY_TEST_TRUE(TEXT("Comp2 should have called OnRemovingFromScene already"), Comp2RemovingScene);
				ENTITY_TEST_TRUE(TEXT("Comp2 should have called OnUninitailize already"), Comp2Uninit);
			});
		});

		Describe("RemoveComponent", [this]()
		{
			It("RemovesFromParent", [this]()
			{
				ENTITY_VERSE_API_TEST_HARNESS

				verse::entity* SubEntity = NewObject<verse::entity>();
				Entity->AddEntities(TArray<TNonNullPtr<verse::entity>>({SubEntity}));

				verse::component* Comp1 = NewObject<verse::lambda_test_component>();
				SubEntity->AddComponents(TArray<TNonNullPtr<verse::component>>({Comp1}));

				SubEntity->RemoveComponent(Comp1);
				ENTITY_TEST_TRUE(TEXT("SubEntity should no longer have a child reference to Comp1"), SubEntity->GetComponents().Find(Comp1) < 0);
			});
		});

		Describe("AccessSpecifiers", [this]()
		{
			// Called from C++, the Verse natives find no Verse caller, which access checks deny, so these read as a registered caller would.
			static auto IsVisibleEntity = [](verse::entity* Entity, verse::entity* SubEntity, const UE::Core::FWeakVersePath& CallerPath)
			{
				TArray<TNonNullPtr<verse::entity>> Children;
				Entity->GetEntities(Children, EEntityIterationFlags::IncludePending, CallerPath);
				return Children.Contains(SubEntity);
			};
			static auto IsVisibleComponent = [](verse::entity* Entity, verse::component* Component, const UE::Core::FWeakVersePath& CallerPath)
			{
				TArray<TNonNullPtr<verse::component>> Components;
				Entity->GetComponents(Components, EEntityIterationFlags::IncludePending, CallerPath);
				return Components.Contains(Component);
			};
		
			AfterEach([]()
			{
				verse::CVarEnforceAccessSpecifiers->Set(false);
				UE::AccessSpecifier::SetForceEpicInternalHidden(false);
				UE::AccessSpecifier::SetForceEpicInternalVisible(false);
			});

			It("DoesNotFilterEpicInternalChildrenWhenEnforcementDisabled", [this]()
			{
				ENTITY_VERSE_API_TEST_HARNESS
				FEntityTestHelpers::FScopedVerseCaller VerseCaller;
				UE::AccessSpecifier::SetForceEpicInternalHidden(true);

				verse::entity* SubEntity = NewObject<verse::entity>();
				Entity->AddEntities(TArray<TNonNullPtr<verse::entity>>({SubEntity}), Einternal_access_specifier::EpicInternal);

				verse::component* Comp1 = NewObject<verse::lambda_test_component>();
				Entity->AddComponents(TArray<TNonNullPtr<verse::component>>({Comp1}), Einternal_access_specifier::EpicInternal);

				ENTITY_TEST_TRUE(TEXT("Expecting the epic_internal child entity to still be returned when access specifier enforcement is disabled"), IsVisibleEntity(Entity, SubEntity, VerseCaller.GetPath()));
				ENTITY_TEST_TRUE(TEXT("Expecting the epic_internal component to still be returned when access specifier enforcement is disabled"), IsVisibleComponent(Entity, Comp1, VerseCaller.GetPath()));
			});

			It("MakesEpicInternalChildrenVisibleWhenForceVisible", [this]()
			{
				ENTITY_VERSE_API_TEST_HARNESS
				FEntityTestHelpers::FScopedVerseCaller VerseCaller;
				verse::CVarEnforceAccessSpecifiers->Set(true);
				UE::AccessSpecifier::SetForceEpicInternalHidden(false);
				UE::AccessSpecifier::SetForceEpicInternalVisible(true);

				verse::entity* SubEntity = NewObject<verse::entity>();
				Entity->AddEntities(TArray<TNonNullPtr<verse::entity>>({SubEntity}), Einternal_access_specifier::EpicInternal);

				verse::component* Comp1 = NewObject<verse::lambda_test_component>();
				Entity->AddComponents(TArray<TNonNullPtr<verse::component>>({Comp1}), Einternal_access_specifier::EpicInternal);

				ENTITY_TEST_TRUE(TEXT("Expecting the epic_internal child entity to be visible when force-visible is enabled"), IsVisibleEntity(Entity, SubEntity, VerseCaller.GetPath()));
				ENTITY_TEST_TRUE(TEXT("Expecting the epic_internal component to be visible when force-visible is enabled"), IsVisibleComponent(Entity, Comp1, VerseCaller.GetPath()));
			});

			It("ReturnsAccessibleBaseTypeMatchWhenFirstMatchIsHidden", [this]()
			{
				ENTITY_VERSE_API_TEST_HARNESS
				FEntityTestHelpers::FScopedVerseCaller VerseCaller;
				verse::CVarEnforceAccessSpecifiers->Set(true);
				UE::AccessSpecifier::SetForceEpicInternalHidden(true);

				verse::component* Hidden = NewObject<verse::lambda_test_component>();
				Entity->AddComponents(TArray<TNonNullPtr<verse::component>>({Hidden}), Einternal_access_specifier::EpicInternal);
				verse::component* Visible = NewObject<verse::lambda_test_component_2>();
				Entity->AddComponents(TArray<TNonNullPtr<verse::component>>({Visible}));

				const TOptional<TNonNullPtr<verse::component>> AnyComponent = Entity->GetComponent(verse::component::StaticClass(), VerseCaller.GetPath());
				ENTITY_TEST_TRUE(TEXT("Expecting a base type query to skip the hidden component and return the visible one"), AnyComponent.IsSet() && AnyComponent->Get() == Visible);
				ENTITY_TEST_FALSE(TEXT("Expecting a query for the hidden component's own type to return nothing"), Entity->GetComponent(verse::lambda_test_component::StaticClass(), VerseCaller.GetPath()).IsSet());

				// Called from C++, the Verse native finds no Verse caller, which is denied even the visible component.
				AddExpectedMessagePlain(TEXT("does not exist in the Verse Path Registry"), EAutomationExpectedMessageFlags::Contains, 0);
				ENTITY_TEST_FALSE(TEXT("Expecting the Verse native to return nothing to a caller without a Verse path"), Entity->GetComponent(verse::component::StaticClass()).IsSet());
			});

			It("HidesEpicInternalChildrenWhenForceHidden", [this]()
			{
				ENTITY_VERSE_API_TEST_HARNESS
				FEntityTestHelpers::FScopedVerseCaller VerseCaller;
				verse::CVarEnforceAccessSpecifiers->Set(true);
				UE::AccessSpecifier::SetForceEpicInternalHidden(true);

				verse::entity* SubEntity = NewObject<verse::entity>();
				Entity->AddEntities(TArray<TNonNullPtr<verse::entity>>({SubEntity}), Einternal_access_specifier::EpicInternal);

				verse::component* Comp1 = NewObject<verse::lambda_test_component>();
				Entity->AddComponents(TArray<TNonNullPtr<verse::component>>({Comp1}), Einternal_access_specifier::EpicInternal);

				ENTITY_TEST_TRUE(TEXT("Expecting the epic_internal child entity to be hidden when force-hidden is enabled"), !IsVisibleEntity(Entity, SubEntity, VerseCaller.GetPath()));
				ENTITY_TEST_TRUE(TEXT("Expecting the epic_internal component to be hidden when force-hidden is enabled"), !IsVisibleComponent(Entity, Comp1, VerseCaller.GetPath()));
			});

			It("UpdatesEntitySpecifierWhenReAddedWithDifferentSpecifierAfterRemoval", [this]()
			{
				ENTITY_VERSE_API_TEST_HARNESS
				FEntityTestHelpers::FScopedVerseCaller VerseCaller;
				verse::CVarEnforceAccessSpecifiers->Set(true);
				UE::AccessSpecifier::SetForceEpicInternalHidden(true);

				verse::entity* SubEntity = NewObject<verse::entity>();
				Entity->AddEntities(TArray<TNonNullPtr<verse::entity>>({SubEntity}), Einternal_access_specifier::EpicInternal);
				ENTITY_TEST_TRUE(TEXT("Expecting the epic_internal child entity to be hidden before re-adding"), !IsVisibleEntity(Entity, SubEntity, VerseCaller.GetPath()));

				SubEntity->RemoveFromParent();
				Entity->AddEntities(TArray<TNonNullPtr<verse::entity>>({SubEntity}), Einternal_access_specifier::Public);

				ENTITY_TEST_TRUE(TEXT("Expecting the child entity to be visible after being re-added as public"), IsVisibleEntity(Entity, SubEntity, VerseCaller.GetPath()));
			});

			It("KeepsEntitySpecifierWhenAddedAgainWithoutRemoval", [this]()
			{
				ENTITY_VERSE_API_TEST_HARNESS
				FEntityTestHelpers::FScopedVerseCaller VerseCaller;
				verse::CVarEnforceAccessSpecifiers->Set(true);
				UE::AccessSpecifier::SetForceEpicInternalHidden(true);

				// Access only changes through a remove and re-add, so the duplicate add warns and leaves it alone.
				AddExpectedMessagePlain(TEXT("ignored (already owned)"), EAutomationExpectedMessageFlags::Contains, 1);

				verse::entity* SubEntity = NewObject<verse::entity>();
				Entity->AddEntities(TArray<TNonNullPtr<verse::entity>>({SubEntity}), Einternal_access_specifier::EpicInternal);
				ENTITY_TEST_TRUE(TEXT("Expecting the epic_internal child entity to be hidden before the second add call"), !IsVisibleEntity(Entity, SubEntity, VerseCaller.GetPath()));

				Entity->AddEntities(TArray<TNonNullPtr<verse::entity>>({SubEntity}), Einternal_access_specifier::Public);

				ENTITY_TEST_TRUE(TEXT("Expecting the child entity to stay hidden after being added again as public without being removed first"), !IsVisibleEntity(Entity, SubEntity, VerseCaller.GetPath()));
			});

			It("UpdatesComponentSpecifierWhenReAddedWithDifferentSpecifierAfterRemoval", [this]()
			{
				ENTITY_VERSE_API_TEST_HARNESS
				FEntityTestHelpers::FScopedVerseCaller VerseCaller;
				verse::CVarEnforceAccessSpecifiers->Set(true);
				UE::AccessSpecifier::SetForceEpicInternalHidden(true);

				verse::component* Comp1 = NewObject<verse::lambda_test_component>();
				Entity->AddComponents(TArray<TNonNullPtr<verse::component>>({Comp1}), Einternal_access_specifier::EpicInternal);
				ENTITY_TEST_TRUE(TEXT("Expecting the epic_internal component to be hidden before re-adding"), !IsVisibleComponent(Entity, Comp1, VerseCaller.GetPath()));

				Entity->RemoveComponent(Comp1);
				Entity->AddComponents(TArray<TNonNullPtr<verse::component>>({Comp1}), Einternal_access_specifier::Public);

				ENTITY_TEST_TRUE(TEXT("Expecting the component to be visible after being re-added as public"), IsVisibleComponent(Entity, Comp1, VerseCaller.GetPath()));
			});

			It("KeepsComponentSpecifierWhenAddedAgainWithoutRemoval", [this]()
			{
				ENTITY_VERSE_API_TEST_HARNESS
				FEntityTestHelpers::FScopedVerseCaller VerseCaller;
				verse::CVarEnforceAccessSpecifiers->Set(true);
				UE::AccessSpecifier::SetForceEpicInternalHidden(true);

				// Access only changes through a remove and re-add, so the duplicate add warns and leaves it alone.
				AddExpectedMessagePlain(TEXT("already exist on this entity"), EAutomationExpectedMessageFlags::Contains, -1);
				AddExpectedMessagePlain(TEXT("ignored (already owned)"), EAutomationExpectedMessageFlags::Contains, 1);

				verse::component* Comp1 = NewObject<verse::lambda_test_component>();
				Entity->AddComponents(TArray<TNonNullPtr<verse::component>>({Comp1}), Einternal_access_specifier::EpicInternal);
				ENTITY_TEST_TRUE(TEXT("Expecting the epic_internal component to be hidden before the second add call"), !IsVisibleComponent(Entity, Comp1, VerseCaller.GetPath()));

				Entity->AddComponents(TArray<TNonNullPtr<verse::component>>({Comp1}), Einternal_access_specifier::Public);

				ENTITY_TEST_TRUE(TEXT("Expecting the component to stay hidden after being added again as public without being removed first"), !IsVisibleComponent(Entity, Comp1, VerseCaller.GetPath()));
			});
		});

		Describe("TransformIntrinsics", [this]()
		{
			It("ExecutesVerseTransformIntrinsicsAndReportsServerCalls", [this]()
			{
				ENTITY_VERSE_API_TEST_HARNESS
				FEntityAutomationAccess::NotifyInitialize(Entity, World);
				FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
				FEntityAutomationAccess::NotifyBeginSimulation(Entity);

				verse::transform_intrinsic_test_component* Probe = NewObject<verse::transform_intrinsic_test_component>(Entity);
				Entity->AddComponents(TArray<TNonNullPtr<verse::component>>({Probe}));

#if WITH_SERVER_CODE
				TGuardValue<bool> GuardLogEpicCalls(Verse::GLogEpicAuthoredVerseAPICalls, true);
				FVerseFunctionReport& Report = FVerseFunctionReport::GetRuntime();
				Report.EmptyFunctionReport();
				ON_SCOPE_EXIT
				{
					Report.EmptyFunctionReport();
				};

				auto&& GetSceneGraphCount = [&Report](FName Name) -> int64
				{
					const FName Qualifier(TEXT("/Verse.org/SceneGraph"));
					for (const FFunctionReport& Entry : Report.GetFunctionReport())
					{
						if (Entry.FunctionData.Qualifier == Qualifier && Entry.FunctionData.Name == Name)
						{
							return Entry.NumCalls;
						}
					}
					return 0;
				};
#endif

				{
					verse::simulation_entity* SimulationEntity = ASimulationEntity::GetSimulationEntity(World, World->PersistentLevel);
					UContentScopeRepository::FScopeGuard ContentScope(UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), SimulationEntity);
					verse::FExecutionContext Context = verse::FExecutionContext::GetActiveContext();

					const TIfNoRuntimeError<double> DirectResult = Probe->SetAndReadGlobalForward(Context, Entity, 125.0);
					ENTITY_TEST_TRUE(TEXT("SetAndReadGlobalForward succeeded"), DirectResult.IsSet());
					ENTITY_TEST_NEARLYEQUAL(TEXT("Direct intrinsic SetGlobalTransform and GetGlobalTransform"), DirectResult.GetValue(), 125.0);

					const TIfNoRuntimeError<double> VoidValueResult = Probe->SetGlobalAsVoidValue(Context, Entity, 200.0);
					ENTITY_TEST_TRUE(TEXT("SetGlobalAsVoidValue succeeded"), VoidValueResult.IsSet());
					ENTITY_TEST_NEARLYEQUAL(TEXT("Void-valued SetGlobalTransform in local and stack positions"), VoidValueResult.GetValue(), 205.0);
				}

#if WITH_SERVER_CODE
				ENTITY_TEST_EQUAL(TEXT("Server GetGlobalTransform calls are reported"), GetSceneGraphCount(TEXT("operator'.GetGlobalTransform'(:entity,:tuple())")), int64(2));
				ENTITY_TEST_EQUAL(TEXT("Server SetGlobalTransform calls are reported"), GetSceneGraphCount(TEXT("operator'.SetGlobalTransform'(:entity,:transform)")), int64(3));

				{
					TGuardValue<FVersePredictsNode> GuardClientContext(verse::GetTLSPredictsClientContextNodeID(), FVersePredictsNode{1});
					UEntityTransformIntrinsics::GetGlobalTransform(Entity);
					UEntityTransformIntrinsics::SetGlobalTransform(Entity, FVTransform{});
				}

				ENTITY_TEST_EQUAL(TEXT("Client predicts GetGlobalTransform is not reported"), GetSceneGraphCount(TEXT("operator'.GetGlobalTransform'(:entity,:tuple())")), int64(2));
				ENTITY_TEST_EQUAL(TEXT("Client predicts SetGlobalTransform is not reported"), GetSceneGraphCount(TEXT("operator'.SetGlobalTransform'(:entity,:transform)")), int64(3));
#endif
			});

#if WITH_VERSE_COMPILER && WITH_VERSE_BPVM
			It("BindsOnlyGlobalTransformExtensionMethods", [this]()
			{
				AutoRTFM::Open([this]()
				{
					uLang::CSemanticProgram Program;
					Program.PopulateCoreAPI();

					uLang::CModule* VerseOrg = Program.FindDefinitionByVersePath<uLang::CModule>("/Verse.org");
					ENTITY_TEST_NOT_NULL(TEXT("/Verse.org module exists"), VerseOrg);

					const uLang::TSRef<uLang::CModule> SpatialMath = VerseOrg->RegisterModule(Program.GetSymbols()->AddChecked("SpatialMath"));
					VerseOrg->AddRegisteredDefinition(SpatialMath);
					const uLang::CClass& TransformType = SpatialMath->CreateClass(Program.GetSymbols()->AddChecked("transform"), nullptr, {}, uLang::EClassKind::Struct);

					const uLang::TSRef<uLang::CModule> SceneGraph = VerseOrg->RegisterModule(Program.GetSymbols()->AddChecked("SceneGraph"));
					VerseOrg->AddRegisteredDefinition(SceneGraph);
					const uLang::CClass& EntityType = SceneGraph->CreateClass(Program.GetSymbols()->AddChecked("entity"), nullptr);

					auto&& MethodSymbol = [&Program](const char* MethodName) -> uLang::CSymbol
					{
						const uLang::CSymbol Base = Program.GetSymbols()->AddChecked(MethodName);
						return Program.GetSymbols()->AddChecked(Program._IntrinsicSymbols.MakeExtensionFieldOpName(Base));
					};
					auto&& AddMethod = [&Program, &SceneGraph](uLang::CSymbol Name, const uLang::CTypeBase& Params, const uLang::CTypeBase& ReturnType) -> uLang::CFunction*
					{
						const uLang::TSRef<uLang::CFunction> Function = SceneGraph->CreateFunction(Name);
						Function->_Signature.SetFunctionType(&Program.GetOrCreateFunctionType(Params, ReturnType));
						return Function.Get();
					};

					const uLang::CTupleType& EntityEmpty = Program.GetOrCreateTupleType({ &EntityType, &Program._EmptyTupleType });
					const uLang::CTupleType& EntityTransform = Program.GetOrCreateTupleType({ &EntityType, &TransformType });

					const uLang::CFunction* GetGlobal = AddMethod(MethodSymbol("GetGlobalTransform"), EntityEmpty, TransformType);
					const uLang::CFunction* SetGlobal = AddMethod(MethodSymbol("SetGlobalTransform"), EntityTransform, Program._voidType);
					const uLang::CFunction* GetLocal = AddMethod(MethodSymbol("GetLocalTransform"), EntityEmpty, TransformType);
					const uLang::CFunction* SetLocal = AddMethod(MethodSymbol("SetLocalTransform"), EntityTransform, Program._voidType);

					IVerseNativeModule::FExtraIntrinsicMap Bindings;
					IVerseNativeModule::Get().AddExtraIntrinsics(Program, Bindings);

					const IVerseNativeModule::FExtraIntrinsic GetGlobalBinding = Bindings.FindRef(GetGlobal);
					ENTITY_TEST_EQUAL(TEXT("GetGlobalTransform binds to UEntityTransformIntrinsics::GetGlobalTransform"),
						GetGlobalBinding.Function,
						UEntityTransformIntrinsics::StaticClass()->FindFunctionByName(GET_FUNCTION_NAME_CHECKED(UEntityTransformIntrinsics, GetGlobalTransform)));
					ENTITY_TEST_TRUE(TEXT("GetGlobalTransform defaults bMayWriteState to true"), GetGlobalBinding.bMayWriteState);

					const IVerseNativeModule::FExtraIntrinsic SetGlobalBinding = Bindings.FindRef(SetGlobal);
					ENTITY_TEST_EQUAL(TEXT("SetGlobalTransform binds to UEntityTransformIntrinsics::SetGlobalTransform"),
						SetGlobalBinding.Function,
						UEntityTransformIntrinsics::StaticClass()->FindFunctionByName(GET_FUNCTION_NAME_CHECKED(UEntityTransformIntrinsics, SetGlobalTransform)));
					ENTITY_TEST_TRUE(TEXT("SetGlobalTransform defaults bMayWriteState to true"), SetGlobalBinding.bMayWriteState);
					ENTITY_TEST_FALSE(TEXT("GetLocalTransform is not bound"), Bindings.Contains(GetLocal));
					ENTITY_TEST_FALSE(TEXT("SetLocalTransform is not bound"), Bindings.Contains(SetLocal));
				});
			});
#endif
		});
	}
} // FEntityTest

#endif // WITH_AUTOMATION_WORKER

#undef LOCTEXT_NAMESPACE
