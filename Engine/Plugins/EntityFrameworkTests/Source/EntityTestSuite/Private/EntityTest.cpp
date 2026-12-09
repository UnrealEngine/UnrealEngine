// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityTest.h"

#include "Assets/AssetTypes.h"
#include "Engine/AssetManager.h"
#include "Entity.h"
#include "EntityTestUtils.h"
#include "EntityVerseEngineSubsystem.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Misc/VersePath.h"
#include "ReplicationEntityComponent.h"
#include "Runtime/Engine/Classes/Engine/CoreSettings.h"
#include "SimulationEntity.h"
#include "TransformEntityComponent.h"
#include "UObject/ReferenceChainSearch.h"
#include "UObject/UnrealType.h"
#include "Utils/ContentScopeRepository.h"
#include "VerseVM/VVMVerseSubobjectBase.h"

#include "EntityTestSuite.test_preload_component.gen.ipp"
#include "EntityTestSuite.test_entity_suite_component.gen.ipp"

#define LOCTEXT_NAMESPACE "EntityTest"

namespace verse
{
	TEST_PRELOAD_COMPONENT_IMPL();

	test_preload_component::test_preload_component()
	{
	}

	TEST_ENTITY_SUITE_COMPONENT_IMPL();
}

#if WITH_AUTOMATION_WORKER

//----------------------------------------------------------------------//
// Entity tests
//----------------------------------------------------------------------//
namespace FEntityTest
{
	/*

	BEGIN_DEFINE_SPEC(FEntityTemplateTestFixture, "SceneGraph.Entity", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
	END_DEFINE_SPEC(FEntityTemplateTestFixture)

	void FEntityTemplateTestFixture::Define()
	{
		BeforeEach([this]()
		{
		});

		Describe("TODO : ", [this]()
		{
			BeforeEach([this]()
			{
				// TODO: Setup
			});

			It("Create a build test", [this]()
			{
				//
			});

			AfterEach([this]()
			{
				// TODO: Reset
			});
		});

		AfterEach([this]()
		{
		});
	}
	*/

	// DeclaringClassVersePath is private to CoreUObject, so it's read by name, as UE::SceneGraphAPI::EditOwningFieldAccessSpecifier reaches VerseAccessibility.
	static FString GetDeclaringClassVersePath(TNotNull<const UBaseVerseSubobject*> Subobject)
	{
		const FStrProperty* Property = CastField<FStrProperty>(UBaseVerseSubobject::StaticClass()->FindPropertyByName(FName("DeclaringClassVersePath")));
		if (!ensureMsgf(Property, TEXT("UBaseVerseSubobject::DeclaringClassVersePath not found")))
		{
			return FString(TEXT("<DeclaringClassVersePath not found>"));
		}
		return Property->GetPropertyValue_InContainer(NotNullGet(Subobject));
	}

	BEGIN_DEFINE_SPEC(FEntityTestFixture, "SceneGraph.Entity", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)
		FEntityTestHelpers::FEntityTestContext* TestContext = nullptr;
		UWorld* World = nullptr;
		verse::entity* Entity = nullptr;
		verse::entity* Entity2 = nullptr;
		verse::entity* Child = nullptr;
		verse::entity* Child2 = nullptr;
		verse::entity* SubChild = nullptr;
		verse::component* Comp = nullptr;
		verse::component* Comp2 = nullptr;
		verse::component* Comp3 = nullptr;
		verse::lambda_test_component* CompLambda = nullptr;
	    bool bOperationSucceeded = false;
		bool bOperationSucceeded2 = false;
		bool bWasStillInEntity_RejectsAddWhileOwnerHasRemovalQueued = false;
		int32 ExpectedCountOfEntity = 0;
		int32 ExpectedCountOfComponentBeforeInitialize = 0;
		int32 ExpectedCountOfComponentAfterInitialize = 0;
	END_DEFINE_SPEC(FEntityTestFixture)

	void FEntityTestFixture::Define()
	{
		BeforeEach([this]()
		{
			UE::SceneGraphUtil::SetIsTestingRuntimeFlow(true);
			UE::SceneGraphUtil::SetIsEnforcingOneComponentOfAType(true);
			TestContext = new FEntityTestHelpers::FEntityTestContext();
			World = TestContext->TestWorld;
			check(World);
			Entity = NewObject<verse::entity>(World);
			check(Entity);
			Entity2 = NewObject<verse::entity>(World);
			check(Entity2);
		});

		AfterEach([this]()
		{
			FEntityTestHelpers::RemoveTedsEntityData(Entity);

			FEntityAutomationAccess::Shutdown(Entity, World);
			FEntityAutomationAccess::Shutdown(Entity2, World);
			FEntityAutomationAccess::Shutdown(Child, World);
			FEntityAutomationAccess::Shutdown(Child2, World);
			FEntityAutomationAccess::Shutdown(SubChild, World);

			World = nullptr;
			Entity = nullptr;
			Child = nullptr;
			Child2 = nullptr;
			SubChild = nullptr;
			Comp = nullptr;
			Comp2 = nullptr;
			Comp3 = nullptr;
			CompLambda = nullptr;

			delete TestContext;
			TestContext = nullptr;

			UE::SceneGraphUtil::SetIsTestingRuntimeFlow(false);
			UE::SceneGraphUtil::RestoreIsEnforcingOneComponentOfATypeDefaults();
		});

		Describe("AddEntity", [this]()
		{
			Describe("BetweenNotification", [this]()
			{
				It("Created.All", [this]()
				{
					Child = FEntityAutomationAccess::CreateEntity(Entity);
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the a child entity to be created"), Child);
					SubChild = FEntityAutomationAccess::CreateEntity(Child);
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the a child of the previously created child entity to be created"), SubChild);
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to be initialized"), FEntityAutomationAccess::GetNotificationState(Entity), EEntityNotificationState::Initialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to be initialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Initialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the sub child entity to be initialized"), FEntityAutomationAccess::GetNotificationState(SubChild), EEntityNotificationState::Initialized);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to be added to world"), FEntityAutomationAccess::GetNotificationState(Entity), EEntityNotificationState::AddedToScene);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to be added to world"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::AddedToScene);
					ENTITY_TEST_EQUAL(TEXT("Expecting the sub child entity to be added to world"), FEntityAutomationAccess::GetNotificationState(SubChild), EEntityNotificationState::AddedToScene);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have began play"), FEntityAutomationAccess::GetNotificationState(Entity), EEntityNotificationState::BeganSimulation);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to have began play"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::BeganSimulation);
					ENTITY_TEST_EQUAL(TEXT("Expecting the sub child entity to have began play"), FEntityAutomationAccess::GetNotificationState(SubChild), EEntityNotificationState::BeganSimulation);
					FEntityAutomationAccess::NotifyEndSimulation(Entity);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have ended play"), FEntityAutomationAccess::GetNotificationState(Entity), EEntityNotificationState::EndedSimulation);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to have ended play"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::EndedSimulation);
					ENTITY_TEST_EQUAL(TEXT("Expecting the sub child entity to have ended play"), FEntityAutomationAccess::GetNotificationState(SubChild), EEntityNotificationState::EndedSimulation);
					FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to be removed from world"), FEntityAutomationAccess::GetNotificationState(Entity), EEntityNotificationState::RemovedFromScene);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to be removed from world"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::RemovedFromScene);
					ENTITY_TEST_EQUAL(TEXT("Expecting the sub child entity to be removed from world"), FEntityAutomationAccess::GetNotificationState(SubChild), EEntityNotificationState::RemovedFromScene);
					FEntityAutomationAccess::NotifyUninitialize(Entity, World);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Entity), EEntityNotificationState::Uninitialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the sub child entity to uninitialized"), FEntityAutomationAccess::GetNotificationState(SubChild), EEntityNotificationState::Uninitialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 1);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child to have one child"), FEntityAutomationAccess::GetNumOwnedEntities(Child), 1);
					ENTITY_TEST_EQUAL(TEXT("Expecting the sub child to have one child"), FEntityAutomationAccess::GetNumOwnedEntities(SubChild), 0);
				});

				It("Created.WithoutBeginPlay", [this]()
				{
					Child = FEntityAutomationAccess::CreateEntity(Entity);
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the a child entity to be created"), Child);
					SubChild = FEntityAutomationAccess::CreateEntity(Child);
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the a child of the previously created child entity to be created"), SubChild);
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to be initialized"), FEntityAutomationAccess::GetNotificationState(Entity), EEntityNotificationState::Initialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to be initialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Initialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the sub child entity to be initialized"), FEntityAutomationAccess::GetNotificationState(SubChild), EEntityNotificationState::Initialized);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to be added to world"), FEntityAutomationAccess::GetNotificationState(Entity), EEntityNotificationState::AddedToScene);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to be added to world"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::AddedToScene);
					ENTITY_TEST_EQUAL(TEXT("Expecting the sub child entity to be added to world"), FEntityAutomationAccess::GetNotificationState(SubChild), EEntityNotificationState::AddedToScene);
					FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to be removed from world"), FEntityAutomationAccess::GetNotificationState(Entity), EEntityNotificationState::RemovedFromScene);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to be removed from world"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::RemovedFromScene);
					ENTITY_TEST_EQUAL(TEXT("Expecting the sub child entity to be removed from world"), FEntityAutomationAccess::GetNotificationState(SubChild), EEntityNotificationState::RemovedFromScene);
					FEntityAutomationAccess::NotifyUninitialize(Entity, World);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Entity), EEntityNotificationState::Uninitialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the sub child entity to uninitialized"), FEntityAutomationAccess::GetNotificationState(SubChild), EEntityNotificationState::Uninitialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 1);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child to have one child"), FEntityAutomationAccess::GetNumOwnedEntities(Child), 1);
					ENTITY_TEST_EQUAL(TEXT("Expecting the sub child to have one child"), FEntityAutomationAccess::GetNumOwnedEntities(SubChild), 0);
				});

				It("Initialized", [this]()
				{
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					Child = FEntityAutomationAccess::CreateEntity(Entity);
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the a child entity to be created"), Child);
					SubChild = FEntityAutomationAccess::CreateEntity(Child);
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the a child of the previously created child entity to be created"), SubChild);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to be initialized"), FEntityAutomationAccess::GetNotificationState(Entity), EEntityNotificationState::Initialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to be initialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Initialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the sub child entity to be initialized"), FEntityAutomationAccess::GetNotificationState(SubChild), EEntityNotificationState::Initialized);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to be added to world"), FEntityAutomationAccess::GetNotificationState(Entity), EEntityNotificationState::AddedToScene);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to be added to world"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::AddedToScene);
					ENTITY_TEST_EQUAL(TEXT("Expecting the sub child entity to be added to world"), FEntityAutomationAccess::GetNotificationState(SubChild), EEntityNotificationState::AddedToScene);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have began play"), FEntityAutomationAccess::GetNotificationState(Entity), EEntityNotificationState::BeganSimulation);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to have began play"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::BeganSimulation);
					ENTITY_TEST_EQUAL(TEXT("Expecting the sub child entity to have began play"), FEntityAutomationAccess::GetNotificationState(SubChild), EEntityNotificationState::BeganSimulation);
					FEntityAutomationAccess::NotifyEndSimulation(Entity);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have ended play"), FEntityAutomationAccess::GetNotificationState(Entity), EEntityNotificationState::EndedSimulation);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to have ended play"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::EndedSimulation);
					ENTITY_TEST_EQUAL(TEXT("Expecting the sub child entity to have ended play"), FEntityAutomationAccess::GetNotificationState(SubChild), EEntityNotificationState::EndedSimulation);
					FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to be removed from world"), FEntityAutomationAccess::GetNotificationState(Entity), EEntityNotificationState::RemovedFromScene);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to be removed from world"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::RemovedFromScene);
					ENTITY_TEST_EQUAL(TEXT("Expecting the sub child entity to be removed from world"), FEntityAutomationAccess::GetNotificationState(SubChild), EEntityNotificationState::RemovedFromScene);
					FEntityAutomationAccess::NotifyUninitialize(Entity, World);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Entity), EEntityNotificationState::Uninitialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the sub child entity to uninitialized"), FEntityAutomationAccess::GetNotificationState(SubChild), EEntityNotificationState::Uninitialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 1);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child to have one child"), FEntityAutomationAccess::GetNumOwnedEntities(Child), 1);
					ENTITY_TEST_EQUAL(TEXT("Expecting the sub child to have one child"), FEntityAutomationAccess::GetNumOwnedEntities(SubChild), 0);
				});

				It("AddedToWorld", [this]()
				{
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					Child = FEntityAutomationAccess::CreateEntity(Entity);
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the a child entity to be created"), Child);
					SubChild = FEntityAutomationAccess::CreateEntity(Child);
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the a child of the previously created child entity to be created"), SubChild);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to be added to world"), FEntityAutomationAccess::GetNotificationState(Entity), EEntityNotificationState::AddedToScene);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to be added to world"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::AddedToScene);
					ENTITY_TEST_EQUAL(TEXT("Expecting the sub child entity to be added to world"), FEntityAutomationAccess::GetNotificationState(SubChild), EEntityNotificationState::AddedToScene);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have began play"), FEntityAutomationAccess::GetNotificationState(Entity), EEntityNotificationState::BeganSimulation);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to have began play"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::BeganSimulation);
					ENTITY_TEST_EQUAL(TEXT("Expecting the sub child entity to have began play"), FEntityAutomationAccess::GetNotificationState(SubChild), EEntityNotificationState::BeganSimulation);
					FEntityAutomationAccess::NotifyEndSimulation(Entity);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have ended play"), FEntityAutomationAccess::GetNotificationState(Entity), EEntityNotificationState::EndedSimulation);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to have ended play"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::EndedSimulation);
					ENTITY_TEST_EQUAL(TEXT("Expecting the sub child entity to have ended play"), FEntityAutomationAccess::GetNotificationState(SubChild), EEntityNotificationState::EndedSimulation);
					FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to be removed from world"), FEntityAutomationAccess::GetNotificationState(Entity), EEntityNotificationState::RemovedFromScene);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to be removed from world"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::RemovedFromScene);
					ENTITY_TEST_EQUAL(TEXT("Expecting the sub child entity to be removed from world"), FEntityAutomationAccess::GetNotificationState(SubChild), EEntityNotificationState::RemovedFromScene);
					FEntityAutomationAccess::NotifyUninitialize(Entity, World);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Entity), EEntityNotificationState::Uninitialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the sub child entity to uninitialized"), FEntityAutomationAccess::GetNotificationState(SubChild), EEntityNotificationState::Uninitialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 1);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child to have one child"), FEntityAutomationAccess::GetNumOwnedEntities(Child), 1);
					ENTITY_TEST_EQUAL(TEXT("Expecting the sub child to have one child"), FEntityAutomationAccess::GetNumOwnedEntities(SubChild), 0);
				});

				It("BeganPlay", [this]()
				{
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity);
					Child = FEntityAutomationAccess::CreateEntity(Entity);
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the a child entity to be created"), Child);
					SubChild = FEntityAutomationAccess::CreateEntity(Child);
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the a child of the previously created child entity to be created"), SubChild);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have began play"), FEntityAutomationAccess::GetNotificationState(Entity), EEntityNotificationState::BeganSimulation);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to have began play"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::BeganSimulation);
					ENTITY_TEST_EQUAL(TEXT("Expecting the sub child entity to have began play"), FEntityAutomationAccess::GetNotificationState(SubChild), EEntityNotificationState::BeganSimulation);
					FEntityAutomationAccess::NotifyEndSimulation(Entity);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have ended play"), FEntityAutomationAccess::GetNotificationState(Entity), EEntityNotificationState::EndedSimulation);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to have ended play"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::EndedSimulation);
					ENTITY_TEST_EQUAL(TEXT("Expecting the sub child entity to have ended play"), FEntityAutomationAccess::GetNotificationState(SubChild), EEntityNotificationState::EndedSimulation);
					FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to be removed from world"), FEntityAutomationAccess::GetNotificationState(Entity), EEntityNotificationState::RemovedFromScene);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to be removed from world"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::RemovedFromScene);
					ENTITY_TEST_EQUAL(TEXT("Expecting the sub child entity to be removed from world"), FEntityAutomationAccess::GetNotificationState(SubChild), EEntityNotificationState::RemovedFromScene);
					FEntityAutomationAccess::NotifyUninitialize(Entity, World);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Entity), EEntityNotificationState::Uninitialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the sub child entity to uninitialized"), FEntityAutomationAccess::GetNotificationState(SubChild), EEntityNotificationState::Uninitialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 1);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child to have one child"), FEntityAutomationAccess::GetNumOwnedEntities(Child), 1);
					ENTITY_TEST_EQUAL(TEXT("Expecting the sub child to have one child"), FEntityAutomationAccess::GetNumOwnedEntities(SubChild), 0);
				});

				It("EndedPlay", [this]()
				{
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity);
					FEntityAutomationAccess::NotifyEndSimulation(Entity);
					Child = FEntityAutomationAccess::CreateEntity(Entity);
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the a child entity to be created"), Child);
					SubChild = FEntityAutomationAccess::CreateEntity(Child);
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the a child of the previously created child entity to be created"), SubChild);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have ended play"), FEntityAutomationAccess::GetNotificationState(Entity), EEntityNotificationState::EndedSimulation);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to have ended play"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::AddedToScene);
					ENTITY_TEST_EQUAL(TEXT("Expecting the sub child entity to have ended play"), FEntityAutomationAccess::GetNotificationState(SubChild), EEntityNotificationState::AddedToScene);
					FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to be removed from world"), FEntityAutomationAccess::GetNotificationState(Entity), EEntityNotificationState::RemovedFromScene);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to be removed from world"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::RemovedFromScene);
					ENTITY_TEST_EQUAL(TEXT("Expecting the sub child entity to be removed from world"), FEntityAutomationAccess::GetNotificationState(SubChild), EEntityNotificationState::RemovedFromScene);
					FEntityAutomationAccess::NotifyUninitialize(Entity, World);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Entity), EEntityNotificationState::Uninitialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the sub child entity to uninitialized"), FEntityAutomationAccess::GetNotificationState(SubChild), EEntityNotificationState::Uninitialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 1);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child to have one child"), FEntityAutomationAccess::GetNumOwnedEntities(Child), 1);
					ENTITY_TEST_EQUAL(TEXT("Expecting the sub child to have one child"), FEntityAutomationAccess::GetNumOwnedEntities(SubChild), 0);
				});

				It("RemovedFromWorld", [this]()
				{
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity);
					FEntityAutomationAccess::NotifyEndSimulation(Entity);
					FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
					Child = FEntityAutomationAccess::CreateEntity(Entity);
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the a child entity to be created"), Child);
					SubChild = FEntityAutomationAccess::CreateEntity(Child);
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the a child of the previously created child entity to be created"), SubChild);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to be removed from world"), FEntityAutomationAccess::GetNotificationState(Entity), EEntityNotificationState::RemovedFromScene);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to be removed from world"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Initialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the sub child entity to be removed from world"), FEntityAutomationAccess::GetNotificationState(SubChild), EEntityNotificationState::Initialized);
					FEntityAutomationAccess::NotifyUninitialize(Entity, World);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Entity), EEntityNotificationState::Uninitialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the sub child entity to uninitialized"), FEntityAutomationAccess::GetNotificationState(SubChild), EEntityNotificationState::Uninitialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 1);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child to have one child"), FEntityAutomationAccess::GetNumOwnedEntities(Child), 1);
					ENTITY_TEST_EQUAL(TEXT("Expecting the sub child to have one child"), FEntityAutomationAccess::GetNumOwnedEntities(SubChild), 0);
				});

				It("Uninitialized", [this]()
				{
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity);
					FEntityAutomationAccess::NotifyEndSimulation(Entity);
					FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
					FEntityAutomationAccess::NotifyUninitialize(Entity, World);
					Child = FEntityAutomationAccess::CreateEntity(Entity);
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the a child entity to be created"), Child);
					SubChild = FEntityAutomationAccess::CreateEntity(Child);
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the a child of the previously created child entity to be created"), SubChild);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Entity), EEntityNotificationState::Uninitialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Created);
					ENTITY_TEST_EQUAL(TEXT("Expecting the sub child entity to uninitialized"), FEntityAutomationAccess::GetNotificationState(SubChild), EEntityNotificationState::Created);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 1);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child to have one child"), FEntityAutomationAccess::GetNumOwnedEntities(Child), 1);
					ENTITY_TEST_EQUAL(TEXT("Expecting the sub child to have one child"), FEntityAutomationAccess::GetNumOwnedEntities(SubChild), 0);
				});
			});

			Describe("DuringNotification", [this]()
			{
				It("Initializing", [this]()
				{
					verse::lambda_test_component* Component = FEntityAutomationAccess::CreateComponent<verse::lambda_test_component>(Entity);
					check(Component);
					int32 MatchingStateCount = 0;
					Component->OnInitializedFunc = [this, &Component, &MatchingStateCount]()
					{
						Child = FEntityAutomationAccess::CreateEntity(Component->GetEntity());
						MatchingStateCount += Component->IsInitialized() ? 1 : 0;
						MatchingStateCount += Component->IsInScene() ? 0 : 1;
						MatchingStateCount += Component->IsSimulating() ? 0 : 1;
					};
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the a child entity to be created"), Child);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to be initialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Initialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 1);
					ENTITY_TEST_EQUAL(TEXT("Expecting the state to be correct during OnInitialized"), MatchingStateCount, 3);
				});

				It("AddingToWorld", [this]()
				{
					verse::lambda_test_component* Component = FEntityAutomationAccess::CreateComponent<verse::lambda_test_component>(Entity);
					check(Component);
					int32 MatchingStateCount = 0;
					Component->OnAddedToSceneFunc = [this, &Component, &MatchingStateCount]()
					{
						Child = FEntityAutomationAccess::CreateEntity(Component->GetEntity());
						MatchingStateCount += Component->IsInitialized() ? 1 : 0;
						MatchingStateCount += Component->IsInScene() ? 1 : 0;
						MatchingStateCount += Component->IsSimulating() ? 0 : 1;
					};
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the a child entity to be created"), Child);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to be added to world"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::AddedToScene);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 1);
					ENTITY_TEST_EQUAL(TEXT("Expecting the state to be correct during OnAddedToScene"), MatchingStateCount, 3);
				});

				It("BeginningPlay", [this]()
				{
					verse::lambda_test_component* Component = FEntityAutomationAccess::CreateComponent<verse::lambda_test_component>(Entity);
					check(Component);
					int32 MatchingStateCount = 0;
					Component->OnBeginSimulationFunc = [this, &Component, &MatchingStateCount]()
					{
						Child = FEntityAutomationAccess::CreateEntity(Component->GetEntity());
						MatchingStateCount += Component->IsInitialized() ? 1 : 0;
						MatchingStateCount += Component->IsInScene() ? 1 : 0;
						MatchingStateCount += Component->IsSimulating() ? 1 : 0;
					};
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity);
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the a child entity to be created"), Child);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to have began play"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::BeganSimulation);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 1);
					ENTITY_TEST_EQUAL(TEXT("Expecting the state to be correct during OnBeginSimulation"), MatchingStateCount, 3);
				});

				It("EndingPlay", [this]()
				{
					verse::lambda_test_component* Component = FEntityAutomationAccess::CreateComponent<verse::lambda_test_component>(Entity);
					check(Component);
					int32 MatchingStateCount = 0;
					Component->OnEndSimulationFunc = [this, &Component, &MatchingStateCount]()
					{
						Child = FEntityAutomationAccess::CreateEntity(Component->GetEntity());
						MatchingStateCount += Component->IsInitialized() ? 1 : 0;
						MatchingStateCount += Component->IsInScene() ? 1 : 0;
						MatchingStateCount += Component->IsSimulating() ? 1 : 0;
					};
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity);
					FEntityAutomationAccess::NotifyEndSimulation(Entity);
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the a child entity to be created"), Child);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to be added to world"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::AddedToScene);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 1);
					ENTITY_TEST_EQUAL(TEXT("Expecting the state to be correct during OnEndSimulation"), MatchingStateCount, 3);
				});

				It("RemovingFromWorld", [this]()
				{
					verse::lambda_test_component* Component = FEntityAutomationAccess::CreateComponent<verse::lambda_test_component>(Entity);
					check(Component);
					int32 MatchingStateCount = 0;
					Component->OnRemovingFromSceneFunc = [this, &Component, &MatchingStateCount]()
					{
						Child = FEntityAutomationAccess::CreateEntity(Component->GetEntity());
						MatchingStateCount += Component->IsInitialized() ? 1 : 0;
						MatchingStateCount += Component->IsInScene() ? 1 : 0;
						MatchingStateCount += Component->IsSimulating() ? 0 : 1;
					};
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity);
					FEntityAutomationAccess::NotifyEndSimulation(Entity);
					FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the a child entity to be created"), Child);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to be initialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Initialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 1);
					ENTITY_TEST_EQUAL(TEXT("Expecting the state to be correct during OnRemovingFromScene"), MatchingStateCount, 3);
				});

				It("Uninitializing", [this]()
				{
					verse::lambda_test_component* Component = FEntityAutomationAccess::CreateComponent<verse::lambda_test_component>(Entity);
					check(Component);
					int32 MatchingStateCount = 0;
					Component->OnUninitializingFunc = [this, &Component, &MatchingStateCount]()
					{
						Child = FEntityAutomationAccess::CreateEntity(Component->GetEntity());
						MatchingStateCount += Component->IsInitialized() ? 1 : 0;
						MatchingStateCount += Component->IsInScene() ? 0 : 1;
						MatchingStateCount += Component->IsSimulating() ? 0 : 1;
					};
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity);
					FEntityAutomationAccess::NotifyEndSimulation(Entity);
					FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
					FEntityAutomationAccess::NotifyUninitialize(Entity, World);
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the a child entity to be created"), Child);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to be created"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Created);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 1);
					ENTITY_TEST_EQUAL(TEXT("Expecting the state to be correct during OnUninitializing"), MatchingStateCount, 3);
				});

				It("Re-add during uninitialization", [this]()
				{
					AddExpectedMessagePlain(TEXT("it was removed from its parent, but re-added to"), ELogVerbosity::Warning);
					Child = FEntityAutomationAccess::CreateEntity(Entity);
					Child2 = FEntityAutomationAccess::CreateEntity(Entity);
					check(Child && Child2);
					verse::lambda_test_component* Component = FEntityAutomationAccess::CreateComponent<verse::lambda_test_component>(Entity2);
					check(Component);
					Component->OnUninitializingFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::AddEntity(Child2, Entity2);
						};
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyInitialize(Entity2, World);
					// This covers a case where the entity is being added to another entity upon uninitialization, as the usual workflow goes like this:
					// AddEntity(NewParent, Child)
					//    -> RemoveFromParent(Child)
					//          -> Uninitialize(Child)
					//    -> add implementation (NewParent, Child)		
					bOperationSucceeded2 = FEntityAutomationAccess::AddEntity(Child, Entity2);

					ENTITY_TEST_FALSE(TEXT("Expecting the operation during deinitialization to return false"), bOperationSucceeded);  // Op should be queued, thus return false.
					ENTITY_TEST_FALSE(TEXT("Expecting the initial operation to return false"), bOperationSucceeded2); // Op should fail, thus return false.
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to be parented correctly"), Entity2->GetParentNative(), Child2);
					ENTITY_TEST_TRUE(TEXT("Expecting the parent entity to own the child"), Child2->GetEntities().Contains(TNonNullPtr<verse::entity>(Entity2)));
					ENTITY_TEST_FALSE(TEXT("Expecting the other entity to not own the child"), Child->GetEntities().Contains(TNonNullPtr<verse::entity>(Entity2)));
				});
			});

			Describe("DuringNotification_AlreadyNotified", [this]()
			{
				BeforeEach( [this]
				{
					CompLambda = FEntityAutomationAccess::ConstructComponent<verse::lambda_test_component>(Entity);
					check(CompLambda);
				});
				It("Initializing", [this]()
				{
					CompLambda->OnInitializedFunc = [this]()
					{
						Child = FEntityAutomationAccess::CreateEntity(CompLambda->GetEntity());
					};
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					Entity->AddComponentsNative({CompLambda});
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the a child entity to be created"), Child);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to be initialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Initialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 1);
				});

				It("AddingToWorld", [this]()
				{
					CompLambda->OnAddedToSceneFunc = [this]()
					{
						Child = FEntityAutomationAccess::CreateEntity(CompLambda->GetEntity());
					};
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					Entity->AddComponentsNative({CompLambda});
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the a child entity to be created"), Child);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to be added to world"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::AddedToScene);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 1);
				});

				It("BeginningPlay", [this]()
				{
					CompLambda->OnBeginSimulationFunc = [this]()
					{
						Child = FEntityAutomationAccess::CreateEntity(CompLambda->GetEntity());
					};
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity);
					Entity->AddComponentsNative({CompLambda});
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the a child entity to be created"), Child);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to have began play"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::BeganSimulation);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 1);
				});

				It("EndingPlay", [this]()
				{
					CompLambda->OnEndSimulationFunc = [this]()
					{
						Child = FEntityAutomationAccess::CreateEntity(CompLambda->GetEntity());
					};
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity);
					Entity->AddComponentsNative({CompLambda});
					CompLambda->RemoveFromEntity();
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the a child entity to be created"), Child);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to be added to world"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::BeganSimulation);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 1);
				});

				It("RemovingFromWorld", [this]()
				{
					CompLambda->OnRemovingFromSceneFunc = [this]()
					{
						Child = FEntityAutomationAccess::CreateEntity(CompLambda->GetEntity());
					};
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					Entity->AddComponentsNative({CompLambda});
					CompLambda->RemoveFromEntity();
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the a child entity to be created"), Child);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to be initialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::AddedToScene);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 1);
				});

				It("Uninitializing", [this]()
				{
					CompLambda->OnUninitializingFunc = [this]()
					{
						Child = FEntityAutomationAccess::CreateEntity(CompLambda->GetEntity());
					};
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					Entity->AddComponentsNative({CompLambda});
					CompLambda->RemoveFromEntity();
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the a child entity to be created"), Child);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to be created"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Initialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 1);
				});

			});

			Describe("CanAddEntity_CanCreateEntity", [this]()
			{
				BeforeEach( [this]
				{

				});

				It( "EntityToItself", [this]
				{
					ENTITY_TEST_NOT_NULL(TEXT("Expecting Entity to not be null."), Entity);
					
					UE::SceneGraphAPI::EAddEntityResult Result = UE::SceneGraphAPI::CanAddEntity(Entity, Entity);
					ENTITY_TEST_EQUAL(TEXT("An entity should not be able to add to itself"), Result, UE::SceneGraphAPI::EAddEntityResult::SameEntity);
				});

				It( "InvalidChild", [this]
				{
					Entity2->MarkAsGarbage();
					const UE::SceneGraphAPI::EAddEntityResult Result = UE::SceneGraphAPI::CanAddEntity(Entity, Entity2);
					Entity2->ClearGarbage();
					ENTITY_TEST_EQUAL(TEXT("Cannot add an invalid entity"), Result, UE::SceneGraphAPI::EAddEntityResult::InvalidChild);
				});

				It( "ChildToParent", [this]
				{
					Child = FEntityAutomationAccess::ConstructEntity(Entity);
					ENTITY_TEST_NOT_NULL(TEXT("Expecting child entity to be created"), Child);
					
					UE::SceneGraphAPI::EAddEntityResult Result = UE::SceneGraphAPI::CanAddEntity(Entity, Child);
					ENTITY_TEST_EQUAL(TEXT("Expected child to be able to be added to parent"), Result, UE::SceneGraphAPI::EAddEntityResult::Ok);
				});

				It( "ParentToChild", [this]
				{
					Child = FEntityAutomationAccess::CreateEntity(Entity);
					ENTITY_TEST_NOT_NULL(TEXT("Expecting child entity to be created"), Child);
					
					UE::SceneGraphAPI::EAddEntityResult Result = UE::SceneGraphAPI::CanAddEntity(Child, Entity);
					ENTITY_TEST_EQUAL(TEXT("Cannot add an entity as a child when it is already one of its parent"), Result, UE::SceneGraphAPI::EAddEntityResult::RecursiveHierarchy);
				});

				It( "ParentToChildOfChild", [this]
				{
					Child = FEntityAutomationAccess::CreateEntity(Entity);
					ENTITY_TEST_NOT_NULL(TEXT("Expecting child entity to be created"), Child);
					Child2 = FEntityAutomationAccess::CreateEntity(Child);
					ENTITY_TEST_NOT_NULL(TEXT("Expecting child2 entity to be created"), Child2);
					
					UE::SceneGraphAPI::EAddEntityResult Result = UE::SceneGraphAPI::CanAddEntity(Child2, Entity);
					ENTITY_TEST_EQUAL(TEXT("Cannot add an entity as a child when it is already one of its parent"), Result, UE::SceneGraphAPI::EAddEntityResult::RecursiveHierarchy);
				});
				
				It( "DefaultEntityToEntity", [this]
				{
					ENTITY_TEST_NOT_NULL(TEXT("Expecting Entity to not be null."), Entity);
						
					const verse::entity* DefaultEntity = GetDefault<verse::entity>();
					checkf(DefaultEntity != nullptr, TEXT("Expected default entity to exist!"));

					UE::SceneGraphAPI::EAddEntityResult Result = UE::SceneGraphAPI::CanAddEntity(Entity, DefaultEntity);	
					ENTITY_TEST_EQUAL(TEXT("Cannot add default entity to another entity"), Result, UE::SceneGraphAPI::EAddEntityResult::RecursiveInheritance);
				});
					
				It( "EntityToDefaultEntity", [this]
				{
					ENTITY_TEST_NOT_NULL(TEXT("Expecting Entity to not be null."), Entity);
						
					const verse::entity* DefaultEntity = GetDefault<verse::entity>();
					checkf(DefaultEntity != nullptr, TEXT("Expected default entity to exist!"));

					UE::SceneGraphAPI::EAddEntityResult Result = UE::SceneGraphAPI::CanAddEntity(DefaultEntity, Entity);	
					ENTITY_TEST_EQUAL(TEXT("Cannot add entity to default entity"), Result, UE::SceneGraphAPI::EAddEntityResult::RecursiveInheritance);
				});
				
				It( "EntityClassToEntity", [this]
				{
					ENTITY_TEST_NOT_NULL(TEXT("Expecting Entity to not be null."), Entity);
						
					TSubclassOf<verse::entity> EntityClass = verse::entity::StaticClass();
					checkf(EntityClass != nullptr, TEXT("Expected default entity class to exist!"));

					UE::SceneGraphAPI::EAddEntityResult Result = UE::SceneGraphAPI::CanCreateEntity(Entity, EntityClass);
					ENTITY_TEST_EQUAL(TEXT("Expected instance of entity class to be able to be added to entity"), Result, UE::SceneGraphAPI::EAddEntityResult::Ok);
				});
					
				It( "EntityToEntityClass", [this]
				{
					ENTITY_TEST_NOT_NULL(TEXT("Expecting Entity to not be null."), Entity);

					TSubclassOf<verse::entity> EntityClass = verse::entity::StaticClass();
					checkf(EntityClass != nullptr, TEXT("Expected default entity class to exist!"));

					UE::SceneGraphAPI::EAddEntityResult Result = UE::SceneGraphAPI::CanCreateEntity(EntityClass, Entity);
					ENTITY_TEST_EQUAL(TEXT("Expected entity to be able to be added to instance of entity class"), Result, UE::SceneGraphAPI::EAddEntityResult::Ok);
				});
					
				It( "EntityClassToEntityClass", [this]
				{
					TSubclassOf<verse::entity> EntityClass = verse::entity::StaticClass();
					checkf(EntityClass != nullptr, TEXT("Expected default entity class to exist!"));

					UE::SceneGraphAPI::EAddEntityResult Result = UE::SceneGraphAPI::CanCreateEntities(EntityClass, EntityClass);
					ENTITY_TEST_EQUAL(TEXT("Expected to be able to be add two instances of entity class to each other"), Result, UE::SceneGraphAPI::EAddEntityResult::Ok);
				});
			});

			It( "ToItself", [this]
			{
				AddExpectedMessagePlain(TEXT("attempting to add entity to itself"), ELogVerbosity::Warning);
				ENTITY_TEST_FALSE(TEXT("An entity should not be able to add to itself"), FEntityAutomationAccess::AddEntity(Entity, Entity));
				ENTITY_TEST_EQUAL(TEXT("The entity should not have been able to be added to itself"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0 );
			});

			It( "ParentToChild", [this]
			{
				AddExpectedMessagePlain(TEXT("circular ownership detected, cannot add entity"), ELogVerbosity::Warning);
				Child = FEntityAutomationAccess::CreateEntity(Entity);
				ENTITY_TEST_NOT_NULL(TEXT("Expecting the a child entity to be created"), Child);
				ENTITY_TEST_FALSE(TEXT("Cannot add an entity as a child when it is already one of its parent"), FEntityAutomationAccess::AddEntity(Child, Entity));
			});

			It( "ParentToChildOfChild", [this]
			{
				AddExpectedMessagePlain(TEXT("circular ownership detected, cannot add entity"), ELogVerbosity::Warning);
				Child = FEntityAutomationAccess::CreateEntity(Entity);
				ENTITY_TEST_NOT_NULL(TEXT("Expecting the a child entity to be created"), Child);
				Child2 = FEntityAutomationAccess::CreateEntity(Child);
				ENTITY_TEST_NOT_NULL(TEXT("Expecting the a child2 entity to be created"), Child2);
				ENTITY_TEST_FALSE(TEXT("Cannot add an entity as a child when it is already one of its parent"), FEntityAutomationAccess::AddEntity(Child2, Entity));
			});

			It("ReAddingTheSameEntityWhileItIsBeingAdded", [this]
			{
				// Testing that while calling the lifetime function for an entity being added while already in a pending context, 
				// that if the user is trying to readd the same entity to the same parent would not call again the lifetime methods
				// This used to fire an check that the lifetime methods were already called.
				FEntityAutomationAccess::NotifyInitialize(Entity, World);

				Child = FEntityAutomationAccess::ConstructEntity(Entity);
				ENTITY_TEST_NOT_NULL(TEXT("Expecting the a child entity to be constructed"), Child);

				Child2 = FEntityAutomationAccess::ConstructEntity(Entity);
				ENTITY_TEST_NOT_NULL(TEXT("Expecting the a child2 entity to be constructed"), Child2);

				verse::lambda_test_component* Component = FEntityAutomationAccess::CreateComponent<verse::lambda_test_component>(Child);
				check(Component);
				Component->OnInitializedFunc = [this]()
				{
					Entity->AddEntitiesNative({ Child2 });
				};
				verse::lambda_test_component* Component2 = FEntityAutomationAccess::CreateComponent<verse::lambda_test_component>(Child2);
				check(Component2);
				Component2->OnInitializedFunc = [this]()
				{
					Entity->AddEntitiesNative( {Child2 } );
				};

				Entity->AddEntitiesNative({ Child });
			});

			It("AddThenMoveEntityDuringNotification", [this]
				{
					// Testing that while calling the lifetime function for an entity being added then immediately being moved,
					// since the add is queued up, the entire move operation is also queued up. So after the moved is called,
					// any operation on it would be done on the entity in relation to its parent, would be done on the previous parent
					// not the expected one.
					Entity->AddEntitiesNative( { Entity2 });

					const FTransform EntityTransform(FVector(10.0f, 20.0f, 30.0f));
					UE::SceneGraphAPI::SetGlobalFTransform(Entity, EntityTransform);
					const FTransform Entity2Transform(FVector(-10.0f, -20.0f, -30.0f));
					UE::SceneGraphAPI::SetGlobalFTransform(Entity2, Entity2Transform);

					Child = FEntityAutomationAccess::CreateEntity(Entity);
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the child entity to be constructed"), Child);

					Child2 = FEntityAutomationAccess::ConstructEntity(Entity);
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the child2 entity to be constructed"), Child2);
					UE::SceneGraphAPI::SetLocalFTransform(Child2, FTransform::Identity);

					verse::lambda_test_component* Component = FEntityAutomationAccess::ConstructComponent<verse::lambda_test_component>(Child);
					check(Component);
					Component->OnInitializedFunc = [this, EntityTransform, Entity2Transform]()
						{
							// Add Child to Entity
							Entity->AddEntitiesNative({ Child2 });
							UE::SceneGraphAPI::SetLocalFTransform(Child2, FTransform::Identity);
							ENTITY_TEST_TRUE(TEXT("Expected the Child2 to be at same place as the Entity"), UE::SceneGraphAPI::GetGlobalFTransform(Child2).GetLocation().Equals(EntityTransform.GetLocation()));
							// Move Child from Entity to Entity2
							Entity2->AddEntitiesNative({ Child2 });
							UE::SceneGraphAPI::SetLocalFTransform(Child2, FTransform::Identity);
							// Uncomment this to repro jira FORT-1026495
							//ENTITY_TEST_TRUE(TEXT("Expected the Child2 to be at same place as the Entity2"), UE::SceneGraphAPI::GetGlobalFTransform(Child2).GetLocation().Equals(Entity2Transform.GetLocation()));
						};
					Child->AddComponents({Component});

					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					UE::SceneGraphAPI::SetLocalFTransform(Child2, FTransform::Identity);
					ENTITY_TEST_TRUE(TEXT("Expected the Child2 to be at same place as the Entity2"), UE::SceneGraphAPI::GetGlobalFTransform(Child2).GetLocation().Equals(Entity2Transform.GetLocation()));
				});
		});

		Describe("CreateEntities", [this]()
		{
			It("DuplicateNamedEntities", [this]()
			{
				const FName DuplicateEntityName = FName(TEXT("DuplicateEntityName"));

				// Add a known error message, that way it will be detected when the message changes in this test
				AddExpectedErrorPlain(FString::Printf(
					TEXT("A subobject with name '%ls' already exists with '%ls(0x%p)' as outer. Creating an entity with the same name is not a valid operation."),
					*DuplicateEntityName.ToString(), *(Entity->GetName()), Entity
				));

				ENTITY_TEST_NOT_NULL(TEXT("Expecting the first added entity to be constructed"), Entity->CreateEntityNative(DuplicateEntityName));
				ENTITY_TEST_NULL(TEXT("Expecting the second added entity to not be constructed"), Entity->CreateEntityNative(DuplicateEntityName));
			});

			It("ComponentAndEntityNameCollision", [this]()
			{
				const FName DuplicatedName = FName(TEXT("DuplicatedName"));

				// Add a known error message, that way it will be detected when the message changes in this test
				AddExpectedErrorPlain(FString::Printf(
					TEXT("A subobject with name '%ls' already exists with '%ls(0x%p)' as outer. Creating an entity with the same name is not a valid operation."),
					*DuplicatedName.ToString(), *(Entity->GetName()), Entity
				));

				verse::test_component* test_component = Entity->CreateComponentNative<verse::test_component>();
				test_component->Rename(*DuplicatedName.ToString());

				ENTITY_TEST_NULL(TEXT("Expecting the new child entity to not be constructed"), Entity->CreateEntityNative(DuplicatedName));
			});
		});

		Describe("AddEntities", [this]()
		{
			It("DistinctPhases", [this]()
			{
				FEntityAutomationAccess::NotifyInitialize(Entity, World);
				FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
				FEntityAutomationAccess::NotifyBeginSimulation(Entity);

				Child = NewObject<verse::entity>(World);
				ENTITY_TEST_NOT_NULL(TEXT("Expecting the first child entity to be created"), Child);

				Child2 = NewObject<verse::entity>(World);
				ENTITY_TEST_NOT_NULL(TEXT("Expecting the second child entity to be created"), Child2);

				int32 MatchingStateCount = 0;

				verse::lambda_test_component* Component = Child2->CreateComponentNative<verse::lambda_test_component>();
				Component->OnInitializedFunc = [this, &MatchingStateCount]()
				{
					if (FEntityAutomationAccess::GetNotificationState(Child) == EEntityNotificationState::Initialized &&
						FEntityAutomationAccess::GetNotificationState(Child2) == EEntityNotificationState::Initializing)
					{
						MatchingStateCount++;
					}
				};
				Component->OnAddedToSceneFunc = [this, &MatchingStateCount]()
				{
					if (FEntityAutomationAccess::GetNotificationState(Child) == EEntityNotificationState::AddedToScene &&
						FEntityAutomationAccess::GetNotificationState(Child2) == EEntityNotificationState::AddingToScene)
					{
						MatchingStateCount++;
					}
				};
				Component->OnBeginSimulationFunc = [this, &MatchingStateCount]()
				{
					if (FEntityAutomationAccess::GetNotificationState(Child) == EEntityNotificationState::BeganSimulation &&
						FEntityAutomationAccess::GetNotificationState(Child2) == EEntityNotificationState::BeginningSimulation)
					{
						MatchingStateCount++;
					}
				};

				Entity->AddEntitiesNative({Child, Child2});
				ENTITY_TEST_EQUAL(TEXT("Expecting both child to be at the same notification state"), MatchingStateCount, 3);

				Component->OnInitializedFunc = nullptr;
				Component->OnAddedToSceneFunc = nullptr;
				Component->OnBeginSimulationFunc = nullptr;

				FEntityAutomationAccess::NotifyEndSimulation(Entity);
				FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
				FEntityAutomationAccess::NotifyUninitialize(Entity, World);
			});

			It("AddAlreadyInitializedEntities", [this]()
			{
				verse::entity* RootEntity = NewObject<verse::entity>(World);
				ENTITY_TEST_NOT_NULL(TEXT("Expecting the root entity to be created"), RootEntity);

				FEntityAutomationAccess::NotifyInitialize(RootEntity, World);

				ENTITY_TEST_TRUE(TEXT("Expecting the root entity to be initialized"), FEntityAutomationAccess::GetNotificationState(RootEntity) == EEntityNotificationState::Initialized);

				verse::entity* ThiefEntity = RootEntity->CreateEntityNative<verse::entity>();
				ENTITY_TEST_NOT_NULL(TEXT("Expecting the thief entity to be created"), ThiefEntity);

				ENTITY_TEST_TRUE(TEXT("Expecting the thief entity to be initialized"), FEntityAutomationAccess::GetNotificationState(ThiefEntity) == EEntityNotificationState::Initialized);

				verse::entity* ChildEntityToSteal = RootEntity->CreateEntityNative<verse::entity>();
				ENTITY_TEST_NOT_NULL(TEXT("Expecting the child entity to steal to be created"), ChildEntityToSteal);

				ENTITY_TEST_TRUE(TEXT("Expecting the child entity to steal to be initialized"), FEntityAutomationAccess::GetNotificationState(ChildEntityToSteal) == EEntityNotificationState::Initialized);

				ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to have the root entity as parent"), ChildEntityToSteal->GetParentNative(), RootEntity);

				ThiefEntity->AddEntitiesNative({ ChildEntityToSteal });

				ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to steal to have the thief entity as parent"), ChildEntityToSteal->GetParentNative(), ThiefEntity);

				FEntityAutomationAccess::RemoveEntities(RootEntity, { ThiefEntity });

				ENTITY_TEST_NULL(TEXT("Expecting the thief entity to not have a parent"), ThiefEntity->GetParentNative());

				FEntityAutomationAccess::Shutdown(RootEntity, World);
			});

			It("CleanedUpUpdateConnectorWhenEntityNotAddedToScene", [this]()
			{
				// There was an issue whereby we would have UpdateConnector objects created before objects are initialized, and not cleared properly before teardown when 
				// entities aren't added to the scene yet. This case below sets up that case. It should not produce any ensures if things are working correctly. 

				verse::entity* EntityForTest1 = NewObject<verse::entity>(World);
				verse::entity* EntityForTest2 = NewObject<verse::entity>(World);

				verse::transform_component* TransformComponent1 = FEntityAutomationAccess::CreateComponent<verse::transform_component>(EntityForTest1);
				check(TransformComponent1);

				verse::entity_origin* Origin = NewObject<verse::entity_origin>(World);
				Origin->SetEntityNative(EntityForTest2);
				TransformComponent1->SetOrigin(Origin);
				
				//no asserts/ensures should fail after we do garbage collection here:
				GEngine->ForceGarbageCollection(true);					
			});

			It("CircularDependencySituationRejected", [this]()
			{
				//	Here we test that we don't get into an infinite loop/circular dependency when adding one entity to another
				//	This specific case takes a hierarchy like this: 
				//	Entity
				//		Component
				//			Entity2
				// 
				//	Then we remove the parent entity from its parent (root), and try to add ParentEntity to MemberEntity (a bit of a bizarre situation, but needs supporting nonetheless). It ends up like this:
				//	
				//	Entity
				//		Component
				//			Entity2
				//				Entity
				// 
				//	In this situation we have a circular chain, so we have code to catch it.
				AddExpectedMessagePlain(TEXT("circular ownership detected, cannot add entity"), ELogVerbosity::Warning);
				Comp = FEntityAutomationAccess::CreateComponent<verse::test_component>(Entity);
				ENTITY_TEST_NOT_NULL(TEXT("Expecting the component to be created"), Comp);

				Entity2 = FEntityAutomationAccess::ConstructEntity(Comp, verse::entity::StaticClass());
				ENTITY_TEST_NOT_NULL(TEXT("Expecting the member entity to be created in the component"), Entity2);
				
				// The actual crux of the test here
				// We just crash if this scenario is not caught properly within:
				ENTITY_TEST_FALSE(TEXT("Expecting add entity to succeed"), FEntityAutomationAccess::AddEntity(Entity2, Entity));
			});

			It("AddAlreadyEntitiesAlreadyInScene", [this]()
			{
				verse::entity* RootEntity = NewObject<verse::entity>(World);
				ENTITY_TEST_NOT_NULL(TEXT("Expecting the root entity to be created"), RootEntity);

				FEntityAutomationAccess::NotifyInitialize(RootEntity, World);
				FEntityAutomationAccess::NotifyAddedToScene(RootEntity, World);

				ENTITY_TEST_TRUE(TEXT("Expecting the root entity to be added to the scene"), FEntityAutomationAccess::GetNotificationState(RootEntity) == EEntityNotificationState::AddedToScene);

				verse::entity* ThiefEntity = RootEntity->CreateEntityNative<verse::entity>();
				ENTITY_TEST_NOT_NULL(TEXT("Expecting the thief entity to be created"), ThiefEntity);

				ENTITY_TEST_TRUE(TEXT("Expecting the thief entity to be added to the scene"), FEntityAutomationAccess::GetNotificationState(ThiefEntity) == EEntityNotificationState::AddedToScene);

				verse::entity* ChildEntityToSteal = RootEntity->CreateEntityNative<verse::entity>();
				ENTITY_TEST_NOT_NULL(TEXT("Expecting the child entity to steal to be created"), ChildEntityToSteal);

				ENTITY_TEST_TRUE(TEXT("Expecting the child entity to steal to be added to the scene"), FEntityAutomationAccess::GetNotificationState(ChildEntityToSteal) == EEntityNotificationState::AddedToScene);

				ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to have the root entity as parent"), ChildEntityToSteal->GetParentNative(), RootEntity);

				ThiefEntity->AddEntitiesNative({ ChildEntityToSteal });

				ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to steal to have the thief entity as parent"), ChildEntityToSteal->GetParentNative(), ThiefEntity);

				FEntityAutomationAccess::RemoveEntities(RootEntity, { ThiefEntity });

				ENTITY_TEST_NULL(TEXT("Expecting the thief entity to not have a parent"), ThiefEntity->GetParentNative());

				FEntityAutomationAccess::Shutdown(RootEntity, World);
			});

			It("AddAlreadySimulatingEntities", [this]()
			{
				verse::entity* RootEntity = NewObject<verse::entity>(World);
				ENTITY_TEST_NOT_NULL(TEXT("Expecting the root entity to be created"), RootEntity);

				FEntityAutomationAccess::NotifyInitialize(RootEntity, World);
				FEntityAutomationAccess::NotifyAddedToScene(RootEntity, World);
				FEntityAutomationAccess::NotifyBeginSimulation(RootEntity);

				ENTITY_TEST_TRUE(TEXT("Expecting the root entity to be simulating"), FEntityAutomationAccess::GetNotificationState(RootEntity) == EEntityNotificationState::BeganSimulation);

				verse::entity* ThiefEntity = RootEntity->CreateEntityNative<verse::entity>();
				ENTITY_TEST_NOT_NULL(TEXT("Expecting the thief entity to be created"), ThiefEntity);

				ENTITY_TEST_TRUE(TEXT("Expecting the thief entity to be simulating"), FEntityAutomationAccess::GetNotificationState(ThiefEntity) == EEntityNotificationState::BeganSimulation);

				verse::entity* ChildEntityToSteal = RootEntity->CreateEntityNative<verse::entity>();
				ENTITY_TEST_NOT_NULL(TEXT("Expecting the child entity to steal to be created"), ChildEntityToSteal);
				
				ENTITY_TEST_TRUE(TEXT("Expecting the child entity to steal to be simulating"), FEntityAutomationAccess::GetNotificationState(ChildEntityToSteal) == EEntityNotificationState::BeganSimulation);

				ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to have the root entity as parent"), ChildEntityToSteal->GetParentNative(), RootEntity);

				ThiefEntity->AddEntitiesNative({ ChildEntityToSteal });

				ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to steal to have the thief entity as parent"), ChildEntityToSteal->GetParentNative(), ThiefEntity);

				FEntityAutomationAccess::RemoveEntities(RootEntity, { ThiefEntity });

				ENTITY_TEST_NULL(TEXT("Expecting the thief entity to not have a parent"), ThiefEntity->GetParentNative());

				FEntityAutomationAccess::Shutdown(RootEntity, World);
			});

			It("ReAddWhileQueuedAddIsBeingProcessed", [this]()
			{
				// While the parent processes its pending operations, a queued RemoveEntity runs EndSimulation on the
				// removed child, whose callback re-adds an entity that is still waiting in the same queue for its AddEntity.
				// The re-add must be skipped instead of initializing the already simulating entity a second time.
				FEntityAutomationAccess::NotifyInitialize(Entity, World);
				FEntityAutomationAccess::NotifyAddedToScene(Entity, World);

				Child = FEntityAutomationAccess::CreateEntity(Entity);
				ENTITY_TEST_NOT_NULL(TEXT("Expecting the child entity to be created"), Child);

				Child2 = NewObject<verse::entity>(World);
				ENTITY_TEST_NOT_NULL(TEXT("Expecting the second child entity to be created"), Child2);

				int32 InitializeCount = 0;
				verse::lambda_test_component* AddedComponent = FEntityAutomationAccess::CreateComponent<verse::lambda_test_component>(Child2);
				check(AddedComponent);
				AddedComponent->OnInitializedFunc = [&InitializeCount]()
				{
					++InitializeCount;
				};

				verse::lambda_test_component* RemovedComponent = FEntityAutomationAccess::CreateComponent<verse::lambda_test_component>(Child);
				check(RemovedComponent);
				RemovedComponent->OnEndSimulationFunc = [this]()
				{
					Entity->AddEntitiesNative({ Child2 });
				};

				CompLambda = FEntityAutomationAccess::CreateComponent<verse::lambda_test_component>(Entity);
				check(CompLambda);
				CompLambda->OnBeginSimulationFunc = [this]()
				{
					Child->RemoveFromParentNative();
					Entity->AddEntitiesNative({ Child2 });
				};

				FEntityAutomationAccess::NotifyBeginSimulation(Entity);

				AddedComponent->OnInitializedFunc = nullptr;
				RemovedComponent->OnEndSimulationFunc = nullptr;
				CompLambda->OnBeginSimulationFunc = nullptr;

				ENTITY_TEST_NULL(TEXT("Expecting the removed child entity to not have a parent"), Child->GetParentNative());
				ENTITY_TEST_EQUAL(TEXT("Expecting the added entity to be parented to the entity"), Child2->GetParentNative(), Entity);
				ENTITY_TEST_TRUE(TEXT("Expecting the added entity to be simulating"), FEntityAutomationAccess::GetNotificationState(Child2) == EEntityNotificationState::BeganSimulation);
				ENTITY_TEST_EQUAL(TEXT("Expecting the added entity to be owned once"), Entity->GetEntities().FilterByPredicate([this](const TNonNullPtr<verse::entity>& Owned) { return Owned == Child2; }).Num(), 1);
				ENTITY_TEST_EQUAL(TEXT("Expecting the added entity to be initialized once"), InitializeCount, 1);
			});

			It("MoveToBusyParentFromOwnBeginSimulation", [this]()
			{
				// Mirrors ALevelEntity::AddEntitiesToScene: a simulation entity adds a hierarchy whose child moves itself to the
				// simulation entity from OnBeginSimulation. The move is deferred until the old parent's begin simulation completes,
				// and the deferred add runs while the simulation entity is still busy, so the add is queued and the child begins
				// simulating again, re-entering the same move. That second add must be skipped as already pending.
				FEntityAutomationAccess::NotifyInitialize(Entity, World);
				FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
				FEntityAutomationAccess::NotifyBeginSimulation(Entity);

				Child = NewObject<verse::entity>(World);
				ENTITY_TEST_NOT_NULL(TEXT("Expecting the old parent entity to be created"), Child);

				SubChild = FEntityAutomationAccess::CreateEntity(Child);
				ENTITY_TEST_NOT_NULL(TEXT("Expecting the moved entity to be created"), SubChild);

				int32 BeginSimulationCount = 0;
				CompLambda = FEntityAutomationAccess::CreateComponent<verse::lambda_test_component>(SubChild);
				check(CompLambda);
				CompLambda->OnBeginSimulationFunc = [this, &BeginSimulationCount]() //-V1047 - This lambda is cleared before routine exit
				{
					++BeginSimulationCount;
					Entity->AddEntitiesNative({ SubChild });
				};

				Entity->AddEntitiesNative({ Child });
				CompLambda->OnBeginSimulationFunc = nullptr;

				ENTITY_TEST_EQUAL(TEXT("Expecting the old parent entity to be parented to the entity"), Child->GetParentNative(), Entity);
				ENTITY_TEST_FALSE(TEXT("Expecting the moved entity to no longer be owned by the old parent"), Child->GetEntities().Contains(SubChild));
				ENTITY_TEST_EQUAL(TEXT("Expecting the moved entity to be parented to the entity"), SubChild->GetParentNative(), Entity);
				ENTITY_TEST_TRUE(TEXT("Expecting the moved entity to be simulating"), FEntityAutomationAccess::GetNotificationState(SubChild) == EEntityNotificationState::BeganSimulation);
				ENTITY_TEST_EQUAL(TEXT("Expecting the moved entity to be owned once"), Entity->GetEntities().FilterByPredicate([this](const TNonNullPtr<verse::entity>& Owned) { return Owned == SubChild; }).Num(), 1);
				ENTITY_TEST_EQUAL(TEXT("Expecting the moved entity to begin simulating once under each parent"), BeginSimulationCount, 2);
			});

			It("ReAddAfterQueuedAddAndRemoveWereProcessed", [this]()
			{
				// The parent queues an AddEntity and a RemoveEntity for the same entity, followed by a RemoveEntity of another child
				// whose EndSimulation callback re-adds the first entity. By then the queued AddEntity has already been processed,
				// so it must not be treated as pending, otherwise the re-add is skipped as already owned and hits the parent checkf.
				FEntityAutomationAccess::NotifyInitialize(Entity, World);
				FEntityAutomationAccess::NotifyAddedToScene(Entity, World);

				Child = FEntityAutomationAccess::CreateEntity(Entity);
				ENTITY_TEST_NOT_NULL(TEXT("Expecting the child entity to be created"), Child);

				Child2 = NewObject<verse::entity>(World);
				ENTITY_TEST_NOT_NULL(TEXT("Expecting the second child entity to be created"), Child2);

				int32 BeginSimulationCount = 0;
				verse::lambda_test_component* ReAddedComponent = FEntityAutomationAccess::CreateComponent<verse::lambda_test_component>(Child2);
				check(ReAddedComponent);
				ReAddedComponent->OnBeginSimulationFunc = [&BeginSimulationCount]()
				{
					++BeginSimulationCount;
				};

				verse::lambda_test_component* RemovedComponent = FEntityAutomationAccess::CreateComponent<verse::lambda_test_component>(Child);
				check(RemovedComponent);
				RemovedComponent->OnEndSimulationFunc = [this]()
				{
					Entity->AddEntitiesNative({ Child2 });
				};

				CompLambda = FEntityAutomationAccess::CreateComponent<verse::lambda_test_component>(Entity);
				check(CompLambda);
				CompLambda->OnBeginSimulationFunc = [this]()
				{
					Entity->AddEntitiesNative({ Child2 });
					Child2->RemoveFromParentNative();
					Child->RemoveFromParentNative();
				};

				FEntityAutomationAccess::NotifyBeginSimulation(Entity);

				ReAddedComponent->OnBeginSimulationFunc = nullptr;
				RemovedComponent->OnEndSimulationFunc = nullptr;
				CompLambda->OnBeginSimulationFunc = nullptr;

				ENTITY_TEST_NULL(TEXT("Expecting the removed child entity to not have a parent"), Child->GetParentNative());
				ENTITY_TEST_EQUAL(TEXT("Expecting the re-added entity to be parented to the entity"), Child2->GetParentNative(), Entity);
				ENTITY_TEST_TRUE(TEXT("Expecting the re-added entity to be simulating"), FEntityAutomationAccess::GetNotificationState(Child2) == EEntityNotificationState::BeganSimulation);
				ENTITY_TEST_EQUAL(TEXT("Expecting the re-added entity to be owned once"), Entity->GetEntities().FilterByPredicate([this](const TNonNullPtr<verse::entity>& Owned) { return Owned == Child2; }).Num(), 1);
				ENTITY_TEST_EQUAL(TEXT("Expecting the re-added entity to begin simulating once per add"), BeginSimulationCount, 2);
			});

			It("FlushAllSkipsOperationsProcessedByEntityScope", [this]()
			{
				// The parent's own flush runs a queued lambda and a queued RemoveEntity. The removed child's EndSimulation callback
				// queues another lambda on the parent while the remove scope is still open, so the parent's list outlives its own flush
				// and is finished by the flush of all remaining operations. That flush must resume after the already processed operations.
				FEntityAutomationAccess::NotifyInitialize(Entity, World);
				FEntityAutomationAccess::NotifyAddedToScene(Entity, World);

				Child = FEntityAutomationAccess::CreateEntity(Entity);
				ENTITY_TEST_NOT_NULL(TEXT("Expecting the child entity to be created"), Child);

				int32 QueuedLambdaRunCount = 0;
				int32 LateLambdaRunCount = 0;
				bool bLateLambdaRanImmediately = true;

				verse::lambda_test_component* RemovedComponent = FEntityAutomationAccess::CreateComponent<verse::lambda_test_component>(Child);
				check(RemovedComponent);
				RemovedComponent->OnEndSimulationFunc = [this, &LateLambdaRunCount, &bLateLambdaRanImmediately]()
				{
					Entity->RunOrPendOperation([&LateLambdaRunCount, &bLateLambdaRanImmediately](TNotNull<verse::entity*>, const bool bRanImmediately)
					{
						++LateLambdaRunCount;
						bLateLambdaRanImmediately = bRanImmediately;
					});
				};

				CompLambda = FEntityAutomationAccess::CreateComponent<verse::lambda_test_component>(Entity);
				check(CompLambda);
				CompLambda->OnBeginSimulationFunc = [this, &QueuedLambdaRunCount]() //-V1047 - This lambda is cleared before routine exit
				{
					Entity->RunOrPendOperation([&QueuedLambdaRunCount](TNotNull<verse::entity*>, const bool)
					{
						++QueuedLambdaRunCount;
					});
					Child->RemoveFromParentNative();
				};

				FEntityAutomationAccess::NotifyBeginSimulation(Entity);

				RemovedComponent->OnEndSimulationFunc = nullptr;
				CompLambda->OnBeginSimulationFunc = nullptr;

				ENTITY_TEST_NULL(TEXT("Expecting the removed child entity to not have a parent"), Child->GetParentNative());
				ENTITY_TEST_FALSE(TEXT("Expecting the entity to no longer own the removed child"), Entity->GetEntities().Contains(TNonNullPtr<verse::entity>(Child)));
				ENTITY_TEST_EQUAL(TEXT("Expecting the queued lambda to run once"), QueuedLambdaRunCount, 1);
				ENTITY_TEST_EQUAL(TEXT("Expecting the lambda queued during the remove to run once"), LateLambdaRunCount, 1);
				ENTITY_TEST_FALSE(TEXT("Expecting the lambda queued during the remove to be deferred"), bLateLambdaRanImmediately);
			});
		});

		Describe("RemoveEntities", [this]()
		{
			It("DistinctPhases", [this]()
			{
				FEntityAutomationAccess::NotifyInitialize(Entity, World);
				FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
				FEntityAutomationAccess::NotifyBeginSimulation(Entity);

				Child = NewObject<verse::entity>(World);
				ENTITY_TEST_NOT_NULL(TEXT("Expecting the first child entity to be created"), Child);

				Child2 = NewObject<verse::entity>(World);
				ENTITY_TEST_NOT_NULL(TEXT("Expecting the second child entity to be created"), Child2);

				int32 MatchingStateCount = 0;

				verse::lambda_test_component* Component = Child2->CreateComponentNative<verse::lambda_test_component>();

				Component->OnEndSimulationFunc = [this, &MatchingStateCount]()
				{
					if (FEntityAutomationAccess::GetNotificationState(Child) == EEntityNotificationState::EndedSimulation &&
						FEntityAutomationAccess::GetNotificationState(Child2) == EEntityNotificationState::EndingSimulation)
					{
						MatchingStateCount++;
					}
				};
				Component->OnRemovingFromSceneFunc = [this, &MatchingStateCount]()
				{
					if (FEntityAutomationAccess::GetNotificationState(Child) == EEntityNotificationState::RemovedFromScene &&
						FEntityAutomationAccess::GetNotificationState(Child2) == EEntityNotificationState::RemovingFromScene)
					{
						MatchingStateCount++;
					}
				};
				Component->OnUninitializingFunc = [this, &MatchingStateCount]()
				{
					if (FEntityAutomationAccess::GetNotificationState(Child) == EEntityNotificationState::Uninitialized &&
						FEntityAutomationAccess::GetNotificationState(Child2) == EEntityNotificationState::Uninitializing)
					{
						MatchingStateCount++;
					}
				};

				Entity->AddEntitiesNative({Child, Child2});
				ENTITY_TEST_EQUAL(TEXT("Expecting both child to be at the same notification state"), MatchingStateCount, 0);

				FEntityAutomationAccess::RemoveEntities(Entity, {Child, Child2});
				ENTITY_TEST_EQUAL(TEXT("Expecting both child to be at the same notification state"), MatchingStateCount, 3);

				Component->OnEndSimulationFunc = nullptr;
				Component->OnRemovingFromSceneFunc = nullptr;
				Component->OnUninitializingFunc = nullptr;

				FEntityAutomationAccess::NotifyEndSimulation(Entity);
				FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
				FEntityAutomationAccess::NotifyUninitialize(Entity, World);
			});

			It("GetEntitiesFromEndSimulationOfQueuedRemove", [this]()
			{
				// A child removed while its parent begins simulating is queued and removed by the parent's flush. Its
				// EndSimulation callback runs while that RemoveEntity is being processed, so the operation must no longer be
				// considered pending and the child must still be listed by the parent, matching an immediate removal.
				FEntityAutomationAccess::NotifyInitialize(Entity, World);
				FEntityAutomationAccess::NotifyAddedToScene(Entity, World);

				Child = FEntityAutomationAccess::CreateEntity(Entity);
				ENTITY_TEST_NOT_NULL(TEXT("Expecting the child entity to be created"), Child);

				bool bEndSimulationCalled = false;
				bool bChildListedDuringEndSimulation = false;
				verse::lambda_test_component* RemovedComponent = FEntityAutomationAccess::CreateComponent<verse::lambda_test_component>(Child);
				check(RemovedComponent);
				RemovedComponent->OnEndSimulationFunc = [this, &bEndSimulationCalled, &bChildListedDuringEndSimulation]()
				{
					bEndSimulationCalled = true;
					bChildListedDuringEndSimulation = Entity->GetEntities().Contains(TNonNullPtr<verse::entity>(Child));
				};

				CompLambda = FEntityAutomationAccess::CreateComponent<verse::lambda_test_component>(Entity);
				check(CompLambda);
				CompLambda->OnBeginSimulationFunc = [this]()
				{
					Child->RemoveFromParentNative();
					ENTITY_TEST_EQUAL(TEXT("Expecting the child to keep its parent until the queued remove is processed"), Child->GetParentNative(), Entity);
				};

				FEntityAutomationAccess::NotifyBeginSimulation(Entity);

				RemovedComponent->OnEndSimulationFunc = nullptr;
				CompLambda->OnBeginSimulationFunc = nullptr;

				ENTITY_TEST_TRUE(TEXT("Expecting the removed child to end simulation"), bEndSimulationCalled);
				ENTITY_TEST_TRUE(TEXT("Expecting the child being removed to be listed by its parent from its own EndSimulation"), bChildListedDuringEndSimulation);
				ENTITY_TEST_NULL(TEXT("Expecting the removed child entity to not have a parent"), Child->GetParentNative());
				ENTITY_TEST_FALSE(TEXT("Expecting the entity to no longer list the removed child"), Entity->GetEntities().Contains(TNonNullPtr<verse::entity>(Child)));

				FEntityAutomationAccess::NotifyEndSimulation(Entity);
				FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
				FEntityAutomationAccess::NotifyUninitialize(Entity, World);
			});
		});

		Describe("AddComponents", [this]()
		{
			It("DistinctPhases", [this]()
			{
				FEntityAutomationAccess::NotifyInitialize(Entity, World);
				FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
				FEntityAutomationAccess::NotifyBeginSimulation(Entity);

				int32 MatchingStateCount = 0;

				verse::component* TestComponent = NewObject<verse::test_component>(Entity);
				verse::lambda_test_component* Component = NewObject<verse::lambda_test_component>(Entity);

				ENTITY_TEST_FALSE(TEXT("Newly constructed TestComponent should not be added to an entity"), TestComponent->IsInEntity());
				ENTITY_TEST_FALSE(TEXT("Newly constructed Component should not be added to an entity"), Component->IsInEntity());

				Component->OnInitializedFunc = [this, TestComponent, Component, &MatchingStateCount]()
				{
					if (FComponentAutomationAccess::GetNotificationState(TestComponent) == EEntityNotificationState::Initialized
						&& FComponentAutomationAccess::GetNotificationState(Component) == EEntityNotificationState::Initializing)
					{
						MatchingStateCount++;
					}

					ENTITY_TEST_TRUE(TEXT("Components should be considered added to an entity"), TestComponent->IsInEntity() && Component->IsInEntity());
				};
				Component->OnAddedToSceneFunc = [this, TestComponent, Component, &MatchingStateCount]()
				{
					if (FComponentAutomationAccess::GetNotificationState(TestComponent) == EEntityNotificationState::AddedToScene
						&& FComponentAutomationAccess::GetNotificationState(Component) == EEntityNotificationState::AddingToScene)
					{
						MatchingStateCount++;
					}

					ENTITY_TEST_TRUE(TEXT("Components should be considered added to an entity"), TestComponent->IsInEntity() && Component->IsInEntity());
				};
				Component->OnBeginSimulationFunc = [this, TestComponent, Component, &MatchingStateCount]()
				{
					if (FComponentAutomationAccess::GetNotificationState(TestComponent) == EEntityNotificationState::BeganSimulation
						&& FComponentAutomationAccess::GetNotificationState(Component) == EEntityNotificationState::BeginningSimulation)
					{
						MatchingStateCount++;
					}

					ENTITY_TEST_TRUE(TEXT("Components should be considered added to an entity"), TestComponent->IsInEntity() && Component->IsInEntity());
				};

				Entity->AddComponentsNative({TestComponent, Component});
				ENTITY_TEST_EQUAL(TEXT("Expecting both components to be at the same notification state"), MatchingStateCount, 3);

				ENTITY_TEST_TRUE(TEXT("Components should now be considered added to an entity"), TestComponent->IsInEntity() && Component->IsInEntity());

				Component->OnInitializedFunc = nullptr;
				Component->OnAddedToSceneFunc = nullptr;
				Component->OnBeginSimulationFunc = nullptr;

				FEntityAutomationAccess::NotifyEndSimulation(Entity);
				FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
				FEntityAutomationAccess::NotifyUninitialize(Entity, World);
			});

			It("AllowsReAddToSameEntityAfterRemoveFromEntity", [this]()
			{
				verse::component* Component = NewObject<verse::test_component>(Entity);
				Entity->AddComponentsNative({ Component });
				Component->RemoveFromEntity();

				ENTITY_TEST_TRUE(TEXT("Component should be re-add-able to the same entity"),
					Entity->AddComponentsNative({ Component }));
			});

			It("ParentDuplicatedObject", [this]()
			{
				verse::component* Component = NewObject<verse::test_component>(Entity);
				Entity->AddComponentsNative({Component});

				verse::component* DuplicatedComponent = DuplicateObject(Entity->GetComponentByType<verse::test_component>(), Entity2);

				ENTITY_TEST_TRUE(TEXT("Duplicated component should be added to entity"), Entity2->AddComponentsNative({DuplicatedComponent}));
				ENTITY_TEST_EQUAL(TEXT("Duplicated component should have parent as second entity"), DuplicatedComponent->GetEntity(), Entity2);
				ENTITY_TEST_FALSE(TEXT("Original entity should not own the duplicated component"), Entity->ContainsComponent(DuplicatedComponent));
			});

			It("AddWhileStillInAnotherEntityFollowsCVar", [this]()
			{
				// Unlike the move test below, the component is still listed by its first entity, so an allowed add leaves it in both.
				// The editor-only owner check may warn whenever the add goes through.
				AddExpectedMessagePlain(TEXT("Entity owner should already point to the correct parent"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1);

				for (const int32 Behavior : {2, 1, 0})
				{
					TGuardConsoleVariable<int32> BehaviorGuard(TEXT("Entity.ComponentReparentingBehavior"), Behavior, ECVF_SetByConsole);
					const bool bRejects = Behavior == 2;
					if (Behavior == 2)
					{
						AddExpectedMessagePlain(TEXT("cannot be moved to entity"), ELogVerbosity::Error);
					}
					else if (Behavior == 1)
					{
						AddExpectedMessagePlain(TEXT("should not be moved to entity"), ELogVerbosity::Warning);
					}

					verse::entity* FirstEntity = NewObject<verse::entity>(World);
					verse::entity* SecondEntity = NewObject<verse::entity>(World);
					verse::component* Component = NewObject<verse::test_component>(FirstEntity);
					ENTITY_TEST_TRUE(TEXT("Component should be added to its first entity"), FirstEntity->AddComponentsNative({Component}));

					ENTITY_TEST_EQUAL(TEXT("Adding the component to a second entity should fail only when the cvar rejects it"), SecondEntity->AddComponentsNative({Component}), !bRejects);
					ENTITY_TEST_TRUE(TEXT("First entity should still list the component"), FirstEntity->ContainsComponent(Component));
					ENTITY_TEST_EQUAL(TEXT("Second entity should list the component only when the add was allowed"), SecondEntity->ContainsComponent(Component), !bRejects);
					ENTITY_TEST_EQUAL(TEXT("Component should report the entity that last took it"), Component->GetEntity(), bRejects ? FirstEntity : SecondEntity);
					ENTITY_TEST_EQUAL(TEXT("Component should be outered to the entity that last took it"), Component->GetOuter(), bRejects ? FirstEntity : SecondEntity);
				}
			});

			It("RejectsInitializedComponentOfAnotherEntity", [this]()
			{
				AddExpectedMessagePlain(TEXT("is not in a state to be added"), ELogVerbosity::Error);

				verse::component* Component = NewObject<verse::test_component>(Entity);
				ENTITY_TEST_TRUE(TEXT("Component should be added to its first entity"), Entity->AddComponentsNative({Component}));
				FEntityAutomationAccess::NotifyInitialize(Entity, World);
				ENTITY_TEST_TRUE(TEXT("Component should be initialized with its entity"), Component->IsInitialized().IsSet());

				ENTITY_TEST_FALSE(TEXT("Initialized component should not be add-able to a second entity"), Entity2->AddComponentsNative({Component}));
				ENTITY_TEST_TRUE(TEXT("Original entity should still own the component"), Entity->ContainsComponent(Component));
				ENTITY_TEST_FALSE(TEXT("Second entity should not own the component"), Entity2->ContainsComponent(Component));

				FEntityAutomationAccess::NotifyUninitialize(Entity, World);
			});

			It("RejectsAddWhileOwnerIsInitializing", [this]()
			{
				TGuardConsoleVariable<int32> ReparentingGuard(TEXT("Entity.ComponentReparentingBehavior"), 2, ECVF_SetByConsole);
				// The component is not initialized yet when an earlier sibling's OnInitialized runs, so only the reparenting check stops the add.
				AddExpectedMessagePlain(TEXT("cannot be moved to entity"), ELogVerbosity::Error);

				CompLambda = NewObject<verse::lambda_test_component>(Entity);
				verse::component* Component = NewObject<verse::test_component>(Entity);
				ENTITY_TEST_TRUE(TEXT("Both components should be added to the entity"), Entity->AddComponentsNative({CompLambda, Component}));

				bOperationSucceeded = true;
				CompLambda->OnInitializedFunc = [this, Component]()
				{
					bOperationSucceeded = Entity2->AddComponentsNative({Component});
				};

				FEntityAutomationAccess::NotifyInitialize(Entity, World);
				CompLambda->OnInitializedFunc = nullptr;

				ENTITY_TEST_FALSE(TEXT("Component should not be add-able to a second entity while its entity initializes"), bOperationSucceeded);
				ENTITY_TEST_TRUE(TEXT("Component should be initialized with its original entity"), Component->IsInitialized().IsSet());
				ENTITY_TEST_EQUAL(TEXT("Component should still report its original entity"), Component->GetEntity(), Entity);
				ENTITY_TEST_TRUE(TEXT("Original entity should still own the component"), Entity->ContainsComponent(Component));
				ENTITY_TEST_FALSE(TEXT("Second entity should not own the component"), Entity2->ContainsComponent(Component));

				FEntityAutomationAccess::NotifyUninitialize(Entity, World);
			});

			It("RejectsAddWhileOwnerHasRemovalQueued", [this]()
			{
				TGuardConsoleVariable<int32> ReparentingGuard(TEXT("Entity.ComponentReparentingBehavior"), 2, ECVF_SetByConsole);
				// A removal requested while the entity uninitializes is queued, so the component stays listed there until the queue runs.
				AddExpectedMessagePlain(TEXT("cannot be moved to entity"), ELogVerbosity::Error);

				verse::component* Component = NewObject<verse::test_component>(Entity);
				CompLambda = NewObject<verse::lambda_test_component>(Entity);
				ENTITY_TEST_TRUE(TEXT("Both components should be added to the entity"), Entity->AddComponentsNative({Component, CompLambda}));
				FEntityAutomationAccess::NotifyInitialize(Entity, World);

				bOperationSucceeded = true;
				bWasStillInEntity_RejectsAddWhileOwnerHasRemovalQueued = false;
				CompLambda->OnUninitializingFunc = [this, Component]()
				{
					Component->RemoveFromEntity();
					bWasStillInEntity_RejectsAddWhileOwnerHasRemovalQueued = Entity->ContainsComponent(Component);
					bOperationSucceeded = Entity2->AddComponentsNative({Component});
				};

				FEntityAutomationAccess::NotifyUninitialize(Entity, World);
				CompLambda->OnUninitializingFunc = nullptr;

				ENTITY_TEST_TRUE(TEXT("Component should stay in its entity while its removal is queued"), bWasStillInEntity_RejectsAddWhileOwnerHasRemovalQueued);
				ENTITY_TEST_FALSE(TEXT("Component should not be add-able to a second entity while its removal is queued"), bOperationSucceeded);
				ENTITY_TEST_FALSE(TEXT("Original entity should no longer own the component once the queued removal ran"), Entity->ContainsComponent(Component));
				ENTITY_TEST_FALSE(TEXT("Second entity should not own the component"), Entity2->ContainsComponent(Component));
			});

			It("RejectsInvalidComponent", [this]()
			{
				AddExpectedMessagePlain(TEXT("is not valid and cannot be added to the entity"), ELogVerbosity::Warning);

				verse::component* Component = NewObject<verse::test_component>(Entity);
				Component->MarkAsGarbage();
				const verse::entity::EAddComponentResult Result = Entity->CanAddComponent(Component);
				const bool bAdded = Entity->AddComponentsNative({Component});
				Component->ClearGarbage();

				ENTITY_TEST_EQUAL(TEXT("An invalid component should be refused"), Result, verse::entity::EAddComponentResult::Invalid);
				ENTITY_TEST_FALSE(TEXT("An invalid component should not be added"), bAdded);
				ENTITY_TEST_FALSE(TEXT("Entity should not own the invalid component"), Entity->ContainsComponent(Component));
				ENTITY_TEST_EQUAL(TEXT("Component should be add-able once it is valid again"), Entity->CanAddComponent(Component), verse::entity::EAddComponentResult::Ok);
			});

#if WITH_EDITOR
			It("AuthoringAddRefusesComponentStillInAnotherEntity", [this]()
			{
				TGuardConsoleVariable<int32> ReparentingGuard(TEXT("Entity.ComponentReparentingBehavior"), 2, ECVF_SetByConsole);
				// Entities outside a game world take the authoring path of UE::SceneGraphAPI::AddComponent once the runtime flow flag is off.
				UE::SceneGraphUtil::SetIsTestingRuntimeFlow(false);
				ON_SCOPE_EXIT { UE::SceneGraphUtil::SetIsTestingRuntimeFlow(true); };

				verse::entity* AuthoringEntity = NewObject<verse::entity>(GetTransientPackage());
				verse::entity* AuthoringEntity2 = NewObject<verse::entity>(GetTransientPackage());
				verse::component* Component = NewObject<verse::test_component>(AuthoringEntity);
				ENTITY_TEST_TRUE(TEXT("Component should be added to its first entity"), UE::SceneGraphAPI::AddComponent(AuthoringEntity, Component));

				ENTITY_TEST_EQUAL(TEXT("Second entity should refuse the component because it still belongs to another entity"), AuthoringEntity2->CanAddComponent(Component), verse::entity::EAddComponentResult::Reparenting);
				ENTITY_TEST_FALSE(TEXT("Component should not be add-able to a second entity"), UE::SceneGraphAPI::AddComponent(AuthoringEntity2, Component));
				ENTITY_TEST_TRUE(TEXT("Original entity should still own the component"), AuthoringEntity->ContainsComponent(Component));
				ENTITY_TEST_FALSE(TEXT("Second entity should not own the component"), AuthoringEntity2->ContainsComponent(Component));
			});
#endif // WITH_EDITOR

			It("MoveAfterRemoveFromEntityFollowsCVar", [this]()
			{
				// The editor-only owner check may warn whenever the move goes through.
				AddExpectedMessagePlain(TEXT("Entity owner should already point to the correct parent"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1);

				for (const int32 Behavior : {2, 1, 0})
				{
					TGuardConsoleVariable<int32> BehaviorGuard(TEXT("Entity.ComponentReparentingBehavior"), Behavior, ECVF_SetByConsole);
					const bool bRejects = Behavior == 2;
					if (Behavior == 2)
					{
						AddExpectedMessagePlain(TEXT("cannot be moved to entity"), ELogVerbosity::Error);
					}
					else if (Behavior == 1)
					{
						AddExpectedMessagePlain(TEXT("should not be moved to entity"), ELogVerbosity::Warning);
					}

					verse::entity* FirstEntity = NewObject<verse::entity>(World);
					verse::entity* SecondEntity = NewObject<verse::entity>(World);
					verse::component* Component = NewObject<verse::test_component>(FirstEntity);
					ENTITY_TEST_TRUE(TEXT("Component should be added to its first entity"), FirstEntity->AddComponentsNative({Component}));
					Component->RemoveFromEntity();
					ENTITY_TEST_FALSE(TEXT("Removed component should not be in an entity"), Component->IsInEntity());

					ENTITY_TEST_EQUAL(TEXT("Moving the removed component to a second entity should fail only when the cvar rejects it"), SecondEntity->AddComponentsNative({Component}), !bRejects);
					ENTITY_TEST_FALSE(TEXT("First entity should no longer list the component"), FirstEntity->ContainsComponent(Component));
					ENTITY_TEST_EQUAL(TEXT("Second entity should list the component only when the move was allowed"), SecondEntity->ContainsComponent(Component), !bRejects);
					ENTITY_TEST_EQUAL(TEXT("Component should report the entity that last took it"), Component->GetEntity(), bRejects ? FirstEntity : SecondEntity);
					ENTITY_TEST_EQUAL(TEXT("Component should be outered to the entity that last took it"), Component->GetOuter(), bRejects ? FirstEntity : SecondEntity);
				}
			});
		});

		Describe("RemoveComponents", [this]()
		{
			It("DistinctPhases", [this]()
			{
				FEntityAutomationAccess::NotifyInitialize(Entity, World);
				FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
				FEntityAutomationAccess::NotifyBeginSimulation(Entity);

				int32 MatchingStateCount = 0;

				verse::component* TestComponent = NewObject<verse::test_component>(Entity);
				verse::lambda_test_component* Component = NewObject<verse::lambda_test_component>(Entity);

				ENTITY_TEST_FALSE(TEXT("Newly constructed TestComponent should not be considered in an entity"), TestComponent->IsInEntity());
				ENTITY_TEST_FALSE(TEXT("Newly constructed Component should not be considered in an entity"), Component->IsInEntity());

				Component->OnEndSimulationFunc = [this, TestComponent, Component, &MatchingStateCount]()
				{
					if (FComponentAutomationAccess::GetNotificationState(TestComponent) == EEntityNotificationState::EndedSimulation
						&& FComponentAutomationAccess::GetNotificationState(Component) == EEntityNotificationState::EndingSimulation)
					{
						MatchingStateCount++;
					}

					ENTITY_TEST_TRUE(TEXT("Components should be considered added to an entity"), TestComponent->IsInEntity() && Component->IsInEntity());
				};
				Component->OnRemovingFromSceneFunc = [this, TestComponent, Component, &MatchingStateCount]()
				{
					if (FComponentAutomationAccess::GetNotificationState(TestComponent) == EEntityNotificationState::RemovedFromScene
						&& FComponentAutomationAccess::GetNotificationState(Component) == EEntityNotificationState::RemovingFromScene)
					{
						MatchingStateCount++;
					}

					ENTITY_TEST_TRUE(TEXT("Components should be considered added to an entity"), TestComponent->IsInEntity() && Component->IsInEntity());
				};
				Component->OnUninitializingFunc = [this, TestComponent, Component, &MatchingStateCount]()
				{
					if (FComponentAutomationAccess::GetNotificationState(TestComponent) == EEntityNotificationState::Uninitialized
						&& FComponentAutomationAccess::GetNotificationState(Component) == EEntityNotificationState::Uninitializing)
					{
						MatchingStateCount++;
					}

					ENTITY_TEST_TRUE(TEXT("Components should be considered added to an entity"), TestComponent->IsInEntity() && Component->IsInEntity());
				};

				Entity->AddComponentsNative({TestComponent, Component});
				ENTITY_TEST_TRUE(TEXT("Expecting components to be considered in an entity"), TestComponent->IsInEntity() && Component->IsInEntity());

				FEntityAutomationAccess::RemoveComponents(Entity, {TestComponent, Component});
				ENTITY_TEST_EQUAL(TEXT("Expecting both components to be at the same notification state"), MatchingStateCount, 3);

				ENTITY_TEST_FALSE(TEXT("Expecting TestComponent to not be considered in an entity"), TestComponent->IsInEntity()); ENTITY_TEST_FALSE(TEXT("Expecting Component to not be considered in an entity"), Component->IsInEntity());

				Component->OnEndSimulationFunc = nullptr;
				Component->OnRemovingFromSceneFunc = nullptr;
				Component->OnUninitializingFunc = nullptr;

				FEntityAutomationAccess::NotifyEndSimulation(Entity);
				FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
				FEntityAutomationAccess::NotifyUninitialize(Entity, World);
			});

			It("GetComponentFromEndSimulationOfQueuedRemove", [this]()
			{
				// A component removed while the entity begins simulating is queued and removed by the entity's flush. Its
				// EndSimulation callback runs while that RemoveComponent is being processed, so the operation must no longer be
				// considered pending and the component must still be found, matching an immediate removal.
				FEntityAutomationAccess::NotifyInitialize(Entity, World);
				FEntityAutomationAccess::NotifyAddedToScene(Entity, World);

				bool bEndSimulationCalled = false;
				verse::component* FoundComponentDuringEndSimulation = nullptr;
				verse::lambda_test_component_2* RemovedComponent = FEntityAutomationAccess::CreateComponent<verse::lambda_test_component_2>(Entity);
				check(RemovedComponent);
				RemovedComponent->OnEndSimulationFunc = [this, &bEndSimulationCalled, &FoundComponentDuringEndSimulation]()
				{
					bEndSimulationCalled = true;
					FoundComponentDuringEndSimulation = Entity->GetComponentByType<verse::lambda_test_component_2>();
				};

				CompLambda = FEntityAutomationAccess::CreateComponent<verse::lambda_test_component>(Entity);
				check(CompLambda);
				CompLambda->OnBeginSimulationFunc = [this, RemovedComponent]()
				{
					RemovedComponent->RemoveFromEntity();
					ENTITY_TEST_TRUE(TEXT("Expecting the component to stay in the entity until the queued remove is processed"), RemovedComponent->IsInEntity());
				};

				FEntityAutomationAccess::NotifyBeginSimulation(Entity);

				RemovedComponent->OnEndSimulationFunc = nullptr;
				CompLambda->OnBeginSimulationFunc = nullptr;

				ENTITY_TEST_TRUE(TEXT("Expecting the removed component to end simulation"), bEndSimulationCalled);
				ENTITY_TEST_EQUAL(TEXT("Expecting the component being removed to be found from its own EndSimulation"), FoundComponentDuringEndSimulation, static_cast<verse::component*>(RemovedComponent));
				ENTITY_TEST_FALSE(TEXT("Expecting the component to no longer be in the entity"), RemovedComponent->IsInEntity());
				ENTITY_TEST_NULL(TEXT("Expecting the component to no longer be found on the entity"), Entity->GetComponentByType<verse::lambda_test_component_2>());

				FEntityAutomationAccess::NotifyEndSimulation(Entity);
				FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
				FEntityAutomationAccess::NotifyUninitialize(Entity, World);
			});
		});

		Describe("RemoveOwnedEntity", [this]()
		{
			BeforeEach([this]
			{
				Child = FEntityAutomationAccess::CreateEntity(Entity);
				check(Child);
			});

			Describe("BetweenNotification", [this]()
			{
				BeforeEach([this]
				{
					SubChild = FEntityAutomationAccess::CreateEntity(Child);
					check(SubChild);
				});

				It("Created", [this]()
				{
					const bool bSubChildRemoved = FEntityAutomationAccess::RemoveEntity(Child, SubChild);
					ENTITY_TEST_TRUE(TEXT("Expecting the sub child to be removed succesfully"), bSubChildRemoved);
					ENTITY_TEST_EQUAL(TEXT("Expecting the sub child to be created"), FEntityAutomationAccess::GetNotificationState(SubChild), EEntityNotificationState::Created);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Child), 0);
					const bool bChildRemoved = FEntityAutomationAccess::RemoveEntity(Entity, Child);
					ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bChildRemoved);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child to be created"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Created);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
				});

				It("Initialized", [this]()
				{
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					const bool bSubChildRemoved = FEntityAutomationAccess::RemoveEntity(Child, SubChild);
					ENTITY_TEST_TRUE(TEXT("Expecting the sub child to be removed succesfully"), bSubChildRemoved);
					ENTITY_TEST_EQUAL(TEXT("Expecting the sub child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(SubChild), EEntityNotificationState::Uninitialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Child), 0);
					const bool bChildRemoved = FEntityAutomationAccess::RemoveEntity(Entity, Child);
					ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bChildRemoved);
					ENTITY_TEST_TRUE(TEXT("Expecting the sub child to be removed succesfully"), Child->GetParentNative() == nullptr);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
				});

				It("AddedToWorld", [this]()
				{
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					const bool bSubChildRemoved = FEntityAutomationAccess::RemoveEntity(Child, SubChild);
					ENTITY_TEST_TRUE(TEXT("Expecting the sub child to be removed succesfully"), bSubChildRemoved);
					ENTITY_TEST_EQUAL(TEXT("Expecting the sub child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(SubChild), EEntityNotificationState::Uninitialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Child), 0);
					const bool bChildRemoved = FEntityAutomationAccess::RemoveEntity(Entity, Child);
					ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bChildRemoved);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
				});

				It("BeganPlay", [this]()
				{
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity);
					const bool bSubChildRemoved = FEntityAutomationAccess::RemoveEntity(Child, SubChild);
					ENTITY_TEST_TRUE(TEXT("Expecting the sub child to be removed succesfully"), bSubChildRemoved);
					ENTITY_TEST_EQUAL(TEXT("Expecting the sub child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(SubChild), EEntityNotificationState::Uninitialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Child), 0);
					const bool bChildRemoved = FEntityAutomationAccess::RemoveEntity(Entity, Child);
					ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bChildRemoved);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
				});

				It("EndedPlay", [this]()
				{
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity);
					FEntityAutomationAccess::NotifyEndSimulation(Entity);
					const bool bSubChildRemoved = FEntityAutomationAccess::RemoveEntity(Child, SubChild);
					ENTITY_TEST_TRUE(TEXT("Expecting the sub child to be removed succesfully"), bSubChildRemoved);
					ENTITY_TEST_EQUAL(TEXT("Expecting the sub child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(SubChild), EEntityNotificationState::Uninitialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Child), 0);
					const bool bChildRemoved = FEntityAutomationAccess::RemoveEntity(Entity, Child);
					ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bChildRemoved);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
				});

				It("RemovedFromWorld", [this]()
				{
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity);
					FEntityAutomationAccess::NotifyEndSimulation(Entity);
					FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
					const bool bSubChildRemoved = FEntityAutomationAccess::RemoveEntity(Child, SubChild);
					ENTITY_TEST_TRUE(TEXT("Expecting the sub child to be removed succesfully"), bSubChildRemoved);
					ENTITY_TEST_EQUAL(TEXT("Expecting the sub child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(SubChild), EEntityNotificationState::Uninitialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Child), 0);
					const bool bChildRemoved = FEntityAutomationAccess::RemoveEntity(Entity, Child);
					ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bChildRemoved);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
				});

				It("Uninitialized", [this]()
				{
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity);
					FEntityAutomationAccess::NotifyEndSimulation(Entity);
					FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
					FEntityAutomationAccess::NotifyUninitialize(Entity, World);
					const bool bSubChildRemoved = FEntityAutomationAccess::RemoveEntity(Child, SubChild);
					ENTITY_TEST_TRUE(TEXT("Expecting the sub child to be removed succesfully"), bSubChildRemoved);
					ENTITY_TEST_EQUAL(TEXT("Expecting the sub child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(SubChild), EEntityNotificationState::Uninitialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Child), 0);
					const bool bChildRemoved = FEntityAutomationAccess::RemoveEntity(Entity, Child);
					ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bChildRemoved);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
				});

				It("Remove one valid and one invalid child", [this]()
				{
					Child = FEntityAutomationAccess::CreateEntity(Entity);
					Child2 = FEntityAutomationAccess::CreateEntity(Entity2);
					check(Child && Child2);

					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyInitialize(Entity2, World);

					bOperationSucceeded = FEntityAutomationAccess::RemoveEntities(Entity, { Child, Child2 });

					ENTITY_TEST_TRUE(TEXT("Expecting the operation to return true"), bOperationSucceeded);
					ENTITY_TEST_NULL(TEXT("Expecting the entity to be parented correctly"), Child->GetParentNative());
					ENTITY_TEST_FALSE(TEXT("Expecting the entity to not own the child"), Entity->GetEntities().Contains(TNonNullPtr<verse::entity>(Child)));
				});

				It("Remove invalid child", [this]()
				{
					ENTITY_TEST_FALSE(TEXT("RemoveEntity should not be removing invalid child"), FEntityAutomationAccess::RemoveEntity(Entity2, Child));
					ENTITY_TEST_EQUAL(TEXT("Child should still have Entity as parent"), Child->GetParentNative(), Entity);
					ENTITY_TEST_TRUE(TEXT("Entity should still have Child as owned entity"), Entity->ContainsEntity(Child));
				});
			});

			Describe("DuringNotification", [this]()
			{
				Describe("ComponentOnSelf", [this]()
				{
					BeforeEach([this]
					{
						CompLambda = FEntityAutomationAccess::CreateComponent<verse::lambda_test_component>(Entity);
						check(CompLambda);
					});

					It("Initializing", [this]()
					{
						CompLambda->OnInitializedFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveEntity(Entity, Child);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});

					It("AddingToWorld", [this]()
					{
						CompLambda->OnAddedToSceneFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveEntity(Entity, Child);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});

					It("BeginningPlay", [this]()
					{
						CompLambda->OnBeginSimulationFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveEntity(Entity, Child);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});

					It("EndingPlay", [this]()
					{
						CompLambda->OnEndSimulationFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveEntity(Entity, Child);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						FEntityAutomationAccess::NotifyEndSimulation(Entity);
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});

					It("RemovingFromWorld", [this]()
					{
						CompLambda->OnRemovingFromSceneFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveEntity(Entity, Child);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						FEntityAutomationAccess::NotifyEndSimulation(Entity);
						FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});

					It("Uninitializing", [this]()
					{
						CompLambda->OnUninitializingFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveEntity(Entity, Child);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						FEntityAutomationAccess::NotifyEndSimulation(Entity);
						FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
						FEntityAutomationAccess::NotifyUninitialize(Entity, World);
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});
				});

				Describe("ComponentOnSiblingBefore", [this]()
				{
					BeforeEach([this]
					{
						Child2 = FEntityAutomationAccess::CreateEntity(Entity);
						check(Child2);
						CompLambda = FEntityAutomationAccess::CreateComponent<verse::lambda_test_component>(Child);
						check(CompLambda);
					});

					It("Initializing", [this]()
					{
						CompLambda->OnInitializedFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveEntity(Entity, Child2);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child2), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 1);
					});

					It("AddingToWorld", [this]()
					{
						CompLambda->OnAddedToSceneFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveEntity(Entity, Child2);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child2), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 1);
					});

					It("BeginningPlay", [this]()
					{
						CompLambda->OnBeginSimulationFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveEntity(Entity, Child2);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child2), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 1);
					});

					It("EndingPlay", [this]()
					{
						CompLambda->OnEndSimulationFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveEntity(Entity, Child2);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						FEntityAutomationAccess::NotifyEndSimulation(Entity);
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child2), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 1);
					});

					It("RemovingFromWorld", [this]()
					{
						CompLambda->OnRemovingFromSceneFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveEntity(Entity, Child2);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						FEntityAutomationAccess::NotifyEndSimulation(Entity);
						FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child2), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 1);
					});

					It("Uninitializing", [this]()
					{
						CompLambda->OnUninitializingFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveEntity(Entity, Child2);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						FEntityAutomationAccess::NotifyEndSimulation(Entity);
						FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
						FEntityAutomationAccess::NotifyUninitialize(Entity, World);
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child2), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 1);
					});
				});

				Describe("ComponentOnSiblingAfter", [this]()
				{
					BeforeEach([this]
					{
						Child2 = FEntityAutomationAccess::CreateEntity(Entity);
						check(Child2);
						CompLambda = FEntityAutomationAccess::CreateComponent<verse::lambda_test_component>(Child2);
						check(CompLambda);
					});

					It("Initializing", [this]()
					{
						CompLambda->OnInitializedFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveEntity(Entity, Child);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 1);
					});

					It("AddingToWorld", [this]()
					{
						CompLambda->OnAddedToSceneFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveEntity(Entity, Child);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 1);
					});

					It("BeginningPlay", [this]()
					{
						CompLambda->OnBeginSimulationFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveEntity(Entity, Child);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 1);
					});

					It("EndingPlay", [this]()
					{
						CompLambda->OnEndSimulationFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveEntity(Entity, Child);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						FEntityAutomationAccess::NotifyEndSimulation(Entity);
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 1);
					});

					It("RemovingFromWorld", [this]()
					{
						CompLambda->OnRemovingFromSceneFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveEntity(Entity, Child);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						FEntityAutomationAccess::NotifyEndSimulation(Entity);
						FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 1);
					});

					It("Uninitializing", [this]()
					{
						CompLambda->OnUninitializingFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveEntity(Entity, Child);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						FEntityAutomationAccess::NotifyEndSimulation(Entity);
						FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
						FEntityAutomationAccess::NotifyUninitialize(Entity, World);
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 1);
					});
				});

				Describe("ComponentOnChild", [this]()
				{
					BeforeEach([this]
					{
						CompLambda = FEntityAutomationAccess::CreateComponent<verse::lambda_test_component>(Child);
						check(CompLambda);
					});

					It("Initializing", [this]()
					{
						CompLambda->OnInitializedFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveEntity(Entity, Child);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});

					It("AddingToWorld", [this]()
					{
						CompLambda->OnAddedToSceneFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveEntity(Entity, Child);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});

					It("BeginningPlay", [this]()
					{
						CompLambda->OnBeginSimulationFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveEntity(Entity, Child);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});

					It("EndingPlay", [this]()
					{
						CompLambda->OnEndSimulationFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveEntity(Entity, Child);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						FEntityAutomationAccess::NotifyEndSimulation(Entity);
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});

					It("RemovingFromWorld", [this]()
					{
						CompLambda->OnRemovingFromSceneFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveEntity(Entity, Child);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						FEntityAutomationAccess::NotifyEndSimulation(Entity);
						FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});

					It("Uninitializing", [this]()
					{
						CompLambda->OnUninitializingFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveEntity(Entity, Child);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						FEntityAutomationAccess::NotifyEndSimulation(Entity);
						FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
						FEntityAutomationAccess::NotifyUninitialize(Entity, World);
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});
				});

				Describe("ComponentOnChildOfChild", [this]()
				{
					BeforeEach([this]
					{
						Child2 = FEntityAutomationAccess::CreateEntity(Child);
						check(Child2);
						CompLambda = FEntityAutomationAccess::CreateComponent<verse::lambda_test_component>(Child2);
						check(CompLambda);
					});

					It("Initializing", [this]()
					{
						CompLambda->OnInitializedFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveEntity(Entity, Child);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});

					It("AddingToWorld", [this]()
					{
						CompLambda->OnAddedToSceneFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveEntity(Entity, Child);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});

					It("BeginningPlay", [this]()
					{
						CompLambda->OnBeginSimulationFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveEntity(Entity, Child);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});

					It("EndingPlay", [this]()
					{
						CompLambda->OnEndSimulationFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveEntity(Entity, Child);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						FEntityAutomationAccess::NotifyEndSimulation(Entity);
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});

					It("RemovingFromWorld", [this]()
					{
						CompLambda->OnRemovingFromSceneFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveEntity(Entity, Child);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						FEntityAutomationAccess::NotifyEndSimulation(Entity);
						FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});

					It("Uninitializing", [this]()
					{
						CompLambda->OnUninitializingFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveEntity(Entity, Child);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						FEntityAutomationAccess::NotifyEndSimulation(Entity);
						FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
						FEntityAutomationAccess::NotifyUninitialize(Entity, World);
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});
				});

				It("Remove one valid and one invalid child", [this]()
					{
						Child = FEntityAutomationAccess::CreateEntity(Entity);
						Child2 = FEntityAutomationAccess::CreateEntity(Entity2);
						check(Child && Child2);

						verse::lambda_test_component* Component = FEntityAutomationAccess::CreateComponent<verse::lambda_test_component>(Entity);
						check(Component);
						Component->OnInitializedFunc = [this]()
							{
								bOperationSucceeded = FEntityAutomationAccess::RemoveEntities(Entity, { Child, Child2 });
							};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyInitialize(Entity2, World);

						ENTITY_TEST_FALSE(TEXT("Expecting the operation to return false"), bOperationSucceeded); // Result should be false, because it was queued.
						ENTITY_TEST_NULL(TEXT("Expecting the entity to be parented correctly"), Child->GetParentNative());
						ENTITY_TEST_FALSE(TEXT("Expecting the entity to not own the child"), Entity->GetEntities().Contains(TNonNullPtr<verse::entity>(Child)));
					});


				It("Remove invalid child", [this]()
				{
					verse::lambda_test_component* Component = FEntityAutomationAccess::CreateComponent<verse::lambda_test_component>(Entity);
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the component to be created"), Component);

					Component->OnInitializedFunc = [this]()
					{
						// This would be false even otherwise as the operation doesn't succeed but gets queued.
						// No way to tell if the operation was rejected because it was queued or if the child is invalid.
						// Hence the test checks the parent for the Child and ensures that it is still unaffected by this invalid operation.
						FEntityAutomationAccess::RemoveEntity(Entity2,  Child);
					};
					FEntityAutomationAccess::NotifyInitialize(Entity, World);

					ENTITY_TEST_EQUAL(TEXT("Child should still have Entity as parent"), Child->GetParentNative(), Entity);
					ENTITY_TEST_TRUE(TEXT("Entity should still have Child as owned entity"), Entity->ContainsEntity(Child));
				});
			});

			Describe("DuringNotification_AlreadyNotified", [this]()
			{
				Describe("ComponentOnSelf", [this]()
				{
					BeforeEach([this]
					{
						CompLambda = FEntityAutomationAccess::ConstructComponent<verse::lambda_test_component>(Entity);
						check(CompLambda);
					});

					It("Initializing", [this]()
					{
						CompLambda->OnInitializedFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveEntity(Entity, Child);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						Entity->AddComponentsNative({CompLambda});
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});

					It("AddingToWorld", [this]()
					{
						CompLambda->OnAddedToSceneFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveEntity(Entity, Child);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						Entity->AddComponentsNative({CompLambda});
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});

					It("BeginningPlay", [this]()
					{
						CompLambda->OnBeginSimulationFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveEntity(Entity, Child);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						Entity->AddComponentsNative({CompLambda});
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});

					It("EndingPlay", [this]()
					{
						CompLambda->OnEndSimulationFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveEntity(Entity, Child);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						Entity->AddComponentsNative({CompLambda});
						CompLambda->RemoveFromEntity();
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});

					It("RemovingFromWorld", [this]()
					{
						CompLambda->OnRemovingFromSceneFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveEntity(Entity, Child);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						Entity->AddComponentsNative({CompLambda});
						CompLambda->RemoveFromEntity();
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});

					It("Uninitializing", [this]()
					{
						CompLambda->OnUninitializingFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveEntity(Entity, Child);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						Entity->AddComponentsNative({CompLambda});
						CompLambda->RemoveFromEntity();
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});
				});

				Describe("ComponentOnSibling", [this]()
				{
					BeforeEach([this]
					{
						Child2 = FEntityAutomationAccess::CreateEntity(Entity);
						check(Child2);
						CompLambda = FEntityAutomationAccess::ConstructComponent<verse::lambda_test_component>(Child);
						check(CompLambda);
					});

					It("Initializing", [this]()
					{
						CompLambda->OnInitializedFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveEntity(Entity, Child2);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						Child->AddComponentsNative({CompLambda});
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child2), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 1);
					});

					It("AddingToWorld", [this]()
					{
						CompLambda->OnAddedToSceneFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveEntity(Entity, Child2);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						Child->AddComponentsNative({CompLambda});
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child2), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 1);
					});

					It("BeginningPlay", [this]()
					{
						CompLambda->OnBeginSimulationFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveEntity(Entity, Child2);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						Child->AddComponentsNative({CompLambda});
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child2), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 1);
					});

					It("EndingPlay", [this]()
					{
						CompLambda->OnEndSimulationFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveEntity(Entity, Child2);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						Child->AddComponentsNative({CompLambda});
						CompLambda->RemoveFromEntity();
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child2), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 1);
					});

					It("RemovingFromWorld", [this]()
					{
						CompLambda->OnRemovingFromSceneFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveEntity(Entity, Child2);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						Child->AddComponentsNative({CompLambda});
						CompLambda->RemoveFromEntity();
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child2), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 1);
					});

					It("Uninitializing", [this]()
					{
						CompLambda->OnUninitializingFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveEntity(Entity, Child2);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						Child->AddComponentsNative({CompLambda});
						CompLambda->RemoveFromEntity();
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child2), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 1);
					});
				});

				Describe("ComponentOnChild", [this]()
				{
					BeforeEach([this]
					{
						CompLambda = FEntityAutomationAccess::ConstructComponent<verse::lambda_test_component>(Child);
						check(CompLambda);
					});

					It("Initializing", [this]()
					{
						CompLambda->OnInitializedFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveEntity(Entity, Child);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						Child->AddComponentsNative({CompLambda});
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});

					It("AddingToWorld", [this]()
					{
						CompLambda->OnAddedToSceneFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveEntity(Entity, Child);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						Child->AddComponentsNative({CompLambda});
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});

					It("BeginningPlay", [this]()
					{
						CompLambda->OnBeginSimulationFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveEntity(Entity, Child);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						Child->AddComponentsNative({CompLambda});
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});

					It("EndingPlay", [this]()
					{
						CompLambda->OnEndSimulationFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveEntity(Entity, Child);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						Child->AddComponentsNative({CompLambda});
						CompLambda->RemoveFromEntity();
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});

					It("RemovingFromWorld", [this]()
					{
						CompLambda->OnRemovingFromSceneFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveEntity(Entity, Child);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						Child->AddComponentsNative({CompLambda});
						CompLambda->RemoveFromEntity();
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});

					It("Uninitializing", [this]()
					{
						CompLambda->OnUninitializingFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveEntity(Entity, Child);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						Child->AddComponentsNative({CompLambda});
						CompLambda->RemoveFromEntity();
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});
				});

				Describe("ComponentOnChildOfChild", [this]()
				{
					BeforeEach([this]
					{
						Child2 = FEntityAutomationAccess::CreateEntity(Child);
						check(Child2);
						CompLambda = FEntityAutomationAccess::ConstructComponent<verse::lambda_test_component>(Child2);
						check(CompLambda);
					});

					It("Initializing", [this]()
					{
						CompLambda->OnInitializedFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveEntity(Entity, Child);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						Child2->AddComponentsNative({CompLambda});
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});

					It("AddingToWorld", [this]()
					{
						CompLambda->OnAddedToSceneFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveEntity(Entity, Child);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						Child2->AddComponentsNative({CompLambda});
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});

					It("BeginningPlay", [this]()
					{
						CompLambda->OnBeginSimulationFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveEntity(Entity, Child);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						Child2->AddComponentsNative({CompLambda});
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});

					It("EndingPlay", [this]()
					{
						CompLambda->OnEndSimulationFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveEntity(Entity, Child);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						Child2->AddComponentsNative({CompLambda});
						CompLambda->RemoveFromEntity();
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});

					It("RemovingFromWorld", [this]()
					{
						CompLambda->OnRemovingFromSceneFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveEntity(Entity, Child);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						Child2->AddComponentsNative({CompLambda});
						CompLambda->RemoveFromEntity();
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});

					It("Uninitializing", [this]()
					{
						CompLambda->OnUninitializingFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveEntity(Entity, Child);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						Child2->AddComponentsNative({CompLambda});
						CompLambda->RemoveFromEntity();
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});
				});
			});
		});

		Describe("MoveEntity", [this]()
		{
			BeforeEach([this]()
			{
				Child = FEntityAutomationAccess::CreateEntity(Entity);
				ENTITY_TEST_NOT_NULL(TEXT("Expecting the a child entity to be created"), Child);

				ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 1);
				ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have no child"), FEntityAutomationAccess::GetNumOwnedEntities(Entity2), 0);
			});

			Describe("FromInvalidParent", [this]()
			{
				BeforeEach([this]()
				{
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to be created"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Created);

					// Recreates the state left behind when the parent's level is streamed out before the child is initialized: the parent still
					// lists the child as owned, but GetParentNative() reports no parent for an uninitialized entity whose outer is not valid.
					// Callers therefore treat the child as unparented, and the add has to reconcile the stale entry before reparenting it.
					Entity->MarkAsGarbage();
					ENTITY_TEST_TRUE(TEXT("Expecting the invalid parent to still list the child as owned"), Entity->ContainsEntity(Child));
					ENTITY_TEST_NULL(TEXT("Expecting the uninitialized child to report no parent while its parent is invalid"), Child->GetParentNative());
				});

				AfterEach([this]()
				{
					// Restore the entities so the fixture can shut them down normally.
					Entity->ClearGarbage();
					Child->ClearGarbage();
				});

				It("InvalidParent", [this]()
				{
					const bool bAdded = Entity2->AddEntitiesNative({Child});
					ENTITY_TEST_TRUE(TEXT("Expecting the child to be added to the new parent"), bAdded);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child to be parented to the new parent"), Child->GetParentNative(), Entity2);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child to be outered to the new parent"), Child->GetOuter(), static_cast<UObject*>(Entity2));
					ENTITY_TEST_TRUE(TEXT("Expecting the new parent to own the child"), Entity2->ContainsEntity(Child));
					ENTITY_TEST_FALSE(TEXT("Expecting the invalid parent to no longer list the child as owned"), Entity->ContainsEntity(Child));
				});

				It("InvalidParentAndChild", [this]()
				{
					// Same package as the parent, so a level stream-out invalidates both.
					Child->MarkAsGarbage();

					AddExpectedErrorPlain(TEXT("because it is not valid"), EAutomationExpectedErrorFlags::Contains, 1);
					const bool bAdded = Entity2->AddEntitiesNative({Child});
					ENTITY_TEST_FALSE(TEXT("Expecting an invalid child to be rejected"), bAdded);
					ENTITY_TEST_FALSE(TEXT("Expecting the new parent to not own the child"), Entity2->ContainsEntity(Child));
					ENTITY_TEST_EQUAL(TEXT("Expecting the child to stay outered to its invalid parent"), Child->GetOuter(), static_cast<UObject*>(Entity));
				});
			});

			Describe("BetweenNotification", [this]()
			{
				It("BeforeInitialize", [this]()
				{
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to be initialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Created);
					Entity2->AddEntitiesNative({Child});
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have no child"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child"), FEntityAutomationAccess::GetNumOwnedEntities(Entity2), 1);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to be initialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Created);
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyInitialize(Entity2, World);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to be initialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Initialized);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity2, World);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to be added to world"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::AddedToScene);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity2);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to have began play"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::BeganSimulation);
					FEntityAutomationAccess::NotifyEndSimulation(Entity);
					FEntityAutomationAccess::NotifyEndSimulation(Entity2);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to have ended play"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::EndedSimulation);
					FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
					FEntityAutomationAccess::NotifyRemovingFromScene(Entity2, World);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to be removed from world"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::RemovedFromScene);
					FEntityAutomationAccess::NotifyUninitialize(Entity, World);
					FEntityAutomationAccess::NotifyUninitialize(Entity2, World);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
				});

				It("Initialized", [this]()
				{
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyInitialize(Entity2, World);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to be initialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Initialized);
					Entity2->AddEntitiesNative({Child});
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have no child"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child"), FEntityAutomationAccess::GetNumOwnedEntities(Entity2), 1);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to be initialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Initialized);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity2, World);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to be added to world"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::AddedToScene);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity2);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to have began play"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::BeganSimulation);
					FEntityAutomationAccess::NotifyEndSimulation(Entity);
					FEntityAutomationAccess::NotifyEndSimulation(Entity2);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to have ended play"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::EndedSimulation);
					FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
					FEntityAutomationAccess::NotifyRemovingFromScene(Entity2, World);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to be removed from world"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::RemovedFromScene);
					FEntityAutomationAccess::NotifyUninitialize(Entity, World);
					FEntityAutomationAccess::NotifyUninitialize(Entity2, World);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
				});

				It("AddedToWorld", [this]()
				{
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyInitialize(Entity2, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity2, World);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to be added to world"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::AddedToScene);
					Entity2->AddEntitiesNative({Child});
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have no child"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child"), FEntityAutomationAccess::GetNumOwnedEntities(Entity2), 1);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to be added to world"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::AddedToScene);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity2);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to have began play"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::BeganSimulation);
					FEntityAutomationAccess::NotifyEndSimulation(Entity);
					FEntityAutomationAccess::NotifyEndSimulation(Entity2);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to have ended play"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::EndedSimulation);
					FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
					FEntityAutomationAccess::NotifyRemovingFromScene(Entity2, World);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to be removed from world"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::RemovedFromScene);
					FEntityAutomationAccess::NotifyUninitialize(Entity, World);
					FEntityAutomationAccess::NotifyUninitialize(Entity2, World);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
				});

				It("BeganPlay", [this]()
				{
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyInitialize(Entity2, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity2, World);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity2);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to have began play"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::BeganSimulation);
					Entity2->AddEntitiesNative({Child});
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have no child"), FEntityAutomationAccess::GetNumOwnedEntities(Entity2), 1);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to have began play"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::BeganSimulation);
					FEntityAutomationAccess::NotifyEndSimulation(Entity);
					FEntityAutomationAccess::NotifyEndSimulation(Entity2);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to have ended play"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::EndedSimulation);
					FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
					FEntityAutomationAccess::NotifyRemovingFromScene(Entity2, World);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to be removed from world"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::RemovedFromScene);
					FEntityAutomationAccess::NotifyUninitialize(Entity, World);
					FEntityAutomationAccess::NotifyUninitialize(Entity2, World);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
				});

				It("EndedPlay", [this]()
				{
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyInitialize(Entity2, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity2, World);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity2);
					FEntityAutomationAccess::NotifyEndSimulation(Entity);
					FEntityAutomationAccess::NotifyEndSimulation(Entity2);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to have ended play"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::EndedSimulation);
					Entity2->AddEntitiesNative({Child});
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have no child"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child"), FEntityAutomationAccess::GetNumOwnedEntities(Entity2), 1);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to have ended play"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::AddedToScene);
					FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
					FEntityAutomationAccess::NotifyRemovingFromScene(Entity2, World);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to be removed from world"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::RemovedFromScene);
					FEntityAutomationAccess::NotifyUninitialize(Entity, World);
					FEntityAutomationAccess::NotifyUninitialize(Entity2, World);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
				});

				It("RemovedFromWorld", [this]()
				{
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyInitialize(Entity2, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity2, World);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity2);
					FEntityAutomationAccess::NotifyEndSimulation(Entity);
					FEntityAutomationAccess::NotifyEndSimulation(Entity2);
					FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
					FEntityAutomationAccess::NotifyRemovingFromScene(Entity2, World);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to be removed from world"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::RemovedFromScene);
					Entity2->AddEntitiesNative({Child});
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have no child"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child"), FEntityAutomationAccess::GetNumOwnedEntities(Entity2), 1);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to be removed from world"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Initialized);
					FEntityAutomationAccess::NotifyUninitialize(Entity, World);
					FEntityAutomationAccess::NotifyUninitialize(Entity2, World);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
				});

				It("Uninitialized", [this]()
				{
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyInitialize(Entity2, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity2, World);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity2);
					FEntityAutomationAccess::NotifyEndSimulation(Entity);
					FEntityAutomationAccess::NotifyEndSimulation(Entity2);
					FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
					FEntityAutomationAccess::NotifyRemovingFromScene(Entity2, World);
					FEntityAutomationAccess::NotifyUninitialize(Entity, World);
					FEntityAutomationAccess::NotifyUninitialize(Entity2, World);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
					Entity2->AddEntitiesNative({Child});
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have no child"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child"), FEntityAutomationAccess::GetNumOwnedEntities(Entity2), 1);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
				});
			});

			Describe({"DuringNotification", "DuringOtherNotification"}, [this](int32 Iterator)
			{
				BeforeEach( [this, Iterator]
				{
					CompLambda = FEntityAutomationAccess::CreateComponent<verse::lambda_test_component>(Iterator == 0 ? Entity : Entity2);
					check(CompLambda);
				});
				It("Initializing", [this]()
				{
					CompLambda->OnInitializedFunc = [this]()
					{
						Entity2->AddEntitiesNative({Child});
					};
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyInitialize(Entity2, World);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have no child"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child"), FEntityAutomationAccess::GetNumOwnedEntities(Entity2), 1);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to be initialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Initialized);
				});

				It("AddingToWorld", [this]()
				{
					CompLambda->OnAddedToSceneFunc = [this]()
					{
						Entity2->AddEntitiesNative({Child});
					};
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyInitialize(Entity2, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity2, World);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have no child"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child"), FEntityAutomationAccess::GetNumOwnedEntities(Entity2), 1);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to be added to world"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::AddedToScene);
				});

				It("BeginningPlay", [this]()
				{
					CompLambda->OnBeginSimulationFunc = [this]()
					{
						Entity2->AddEntitiesNative({Child});
					};
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyInitialize(Entity2, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity2, World);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity2);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have no child"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child"), FEntityAutomationAccess::GetNumOwnedEntities(Entity2), 1);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to have began play"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::BeganSimulation);
				});

				It("EndingPlay", [this]()
				{
					CompLambda->OnEndSimulationFunc = [this]()
					{
						Entity2->AddEntitiesNative({Child});
					};
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyInitialize(Entity2, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity2, World);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity2);
					FEntityAutomationAccess::NotifyEndSimulation(Entity2);
					FEntityAutomationAccess::NotifyEndSimulation(Entity);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have no child"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child"), FEntityAutomationAccess::GetNumOwnedEntities(Entity2), 1);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to be added to world"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::AddedToScene);
				});

				It("RemovingFromWorld", [this]()
				{
					CompLambda->OnRemovingFromSceneFunc = [this]()
					{
						Entity2->AddEntitiesNative({Child});
					};
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyInitialize(Entity2, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity2, World);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity2);
					FEntityAutomationAccess::NotifyEndSimulation(Entity);
					FEntityAutomationAccess::NotifyEndSimulation(Entity2);
					FEntityAutomationAccess::NotifyRemovingFromScene(Entity2, World);
					FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have no child"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child"), FEntityAutomationAccess::GetNumOwnedEntities(Entity2), 1);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to be initialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Initialized);
				});

				It("Uninitializing", [this]()
				{
					CompLambda->OnUninitializingFunc = [this]()
					{
						Entity2->AddEntitiesNative({Child});
					};
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyInitialize(Entity2, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity2, World);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity2);
					FEntityAutomationAccess::NotifyEndSimulation(Entity);
					FEntityAutomationAccess::NotifyEndSimulation(Entity2);
					FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
					FEntityAutomationAccess::NotifyRemovingFromScene(Entity2, World);
					FEntityAutomationAccess::NotifyUninitialize(Entity2, World);
					FEntityAutomationAccess::NotifyUninitialize(Entity, World);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have no child"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child"), FEntityAutomationAccess::GetNumOwnedEntities(Entity2), 1);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to be created"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
				});
			});

			Describe({"DuringNotification_AlreadyNotified", "DuringOtherNotification_AlreadyNotified"}, [this](int32 Iterator)
			{
				BeforeEach( [this, Iterator]
				{
					CompLambda = FEntityAutomationAccess::ConstructComponent<verse::lambda_test_component>(Iterator == 0 ? Entity : Entity2);
					check(CompLambda);
				});

				It("Initializing", [this, Iterator]()
				{
					CompLambda->OnInitializedFunc = [this]()
					{
						Entity2->AddEntitiesNative({Child});
					};
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyInitialize(Entity2, World);
					(Iterator == 0 ? Entity : Entity2)->AddComponentsNative({CompLambda});
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have no child"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child"), FEntityAutomationAccess::GetNumOwnedEntities(Entity2), 1);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to be initialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Initialized);
				});

				It("AddingToWorld", [this, Iterator]()
				{
					CompLambda->OnAddedToSceneFunc = [this]()
					{
						Entity2->AddEntitiesNative({Child});
					};
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyInitialize(Entity2, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity2, World);
					(Iterator == 0 ? Entity : Entity2)->AddComponentsNative({CompLambda});
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have no child"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child"), FEntityAutomationAccess::GetNumOwnedEntities(Entity2), 1);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to be added to world"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::AddedToScene);
				});

				It("BeginningPlay", [this, Iterator]()
				{
					CompLambda->OnBeginSimulationFunc = [this]()
					{
						Entity2->AddEntitiesNative({Child});
					};
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyInitialize(Entity2, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity2, World);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity2);
					(Iterator == 0 ? Entity : Entity2)->AddComponentsNative({CompLambda});
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have no child"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child"), FEntityAutomationAccess::GetNumOwnedEntities(Entity2), 1);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to have began play"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::BeganSimulation);
				});

				It("EndingPlay", [this, Iterator]()
				{
					CompLambda->OnEndSimulationFunc = [this]()
					{
						Entity2->AddEntitiesNative({Child});
					};
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyInitialize(Entity2, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity2, World);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity2);
					(Iterator == 0 ? Entity : Entity2)->AddComponentsNative({CompLambda});
					CompLambda->RemoveFromEntity();
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have no child"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child"), FEntityAutomationAccess::GetNumOwnedEntities(Entity2), 1);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to be added to world"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::BeganSimulation);
				});

				It("RemovingFromWorld", [this, Iterator]()
				{
					CompLambda->OnRemovingFromSceneFunc = [this]()
					{
						Entity2->AddEntitiesNative({Child});
					};
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyInitialize(Entity2, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity2, World);
					(Iterator == 0 ? Entity : Entity2)->AddComponentsNative({CompLambda});
					CompLambda->RemoveFromEntity();
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have no child"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child"), FEntityAutomationAccess::GetNumOwnedEntities(Entity2), 1);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to be initialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::AddedToScene);
				});

				It("Uninitializing", [this, Iterator]()
				{
					CompLambda->OnUninitializingFunc = [this]()
					{
						Entity2->AddEntitiesNative({Child});
					};
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyInitialize(Entity2, World);
					(Iterator == 0 ? Entity : Entity2)->AddComponentsNative({CompLambda});
					CompLambda->RemoveFromEntity();
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have no child"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child"), FEntityAutomationAccess::GetNumOwnedEntities(Entity2), 1);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to be created"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Initialized);
				});
			});
		});

		Describe("RemoveFromParent", [this]()
		{
			BeforeEach([this]
			{
				Child = FEntityAutomationAccess::CreateEntity(Entity);
				check(Child);
			});

			Describe("BetweenNotification", [this]()
			{
				BeforeEach([this]
				{
					SubChild = FEntityAutomationAccess::CreateEntity(Child);
					check(SubChild);
				});
				It("Created", [this]()
				{
					SubChild->RemoveFromParent();
					const bool bSubChildRemoved = Child->GetEntities().Find(SubChild) == INDEX_NONE;
					ENTITY_TEST_TRUE(TEXT("Expecting the sub child to be removed succesfully"), bSubChildRemoved);
					ENTITY_TEST_EQUAL(TEXT("Expecting the sub child to be created"), FEntityAutomationAccess::GetNotificationState(SubChild), EEntityNotificationState::Created);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Child), 0);
					Child->RemoveFromParent();
					const bool bChildRemoved = Entity->GetEntities().Find(Child) == INDEX_NONE;
					ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bChildRemoved);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child to be created"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Created);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
				});
				It("Initialized", [this]()
				{
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					SubChild->RemoveFromParent();
					const bool bSubChildRemoved = Child->GetEntities().Find(SubChild) == INDEX_NONE;
					ENTITY_TEST_TRUE(TEXT("Expecting the sub child to be removed succesfully"), bSubChildRemoved);
					ENTITY_TEST_EQUAL(TEXT("Expecting the sub child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(SubChild), EEntityNotificationState::Uninitialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Child), 0);
					const bool bChildRemoved = FEntityAutomationAccess::RemoveEntity(Entity, Child);
					ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bChildRemoved);
					ENTITY_TEST_TRUE(TEXT("Expecting the sub child to be removed succesfully"), Child->GetParentNative() == nullptr);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
				});
				It("AddedToWorld", [this]()
				{
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					SubChild->RemoveFromParent();
					const bool bSubChildRemoved = Child->GetEntities().Find(SubChild) == INDEX_NONE;
					ENTITY_TEST_TRUE(TEXT("Expecting the sub child to be removed succesfully"), bSubChildRemoved);
					ENTITY_TEST_EQUAL(TEXT("Expecting the sub child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(SubChild), EEntityNotificationState::Uninitialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Child), 0);
					const bool bChildRemoved = FEntityAutomationAccess::RemoveEntity(Entity, Child);
					ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bChildRemoved);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
				});
				It("BeganPlay", [this]()
				{
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity);
					SubChild->RemoveFromParent();
					const bool bSubChildRemoved = Child->GetEntities().Find(SubChild) == INDEX_NONE;
					ENTITY_TEST_TRUE(TEXT("Expecting the sub child to be removed succesfully"), bSubChildRemoved);
					ENTITY_TEST_EQUAL(TEXT("Expecting the sub child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(SubChild), EEntityNotificationState::Uninitialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Child), 0);
					const bool bChildRemoved = FEntityAutomationAccess::RemoveEntity(Entity, Child);
					ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bChildRemoved);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
				});
				It("EndedPlay", [this]()
				{
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity);
					FEntityAutomationAccess::NotifyEndSimulation(Entity);
					SubChild->RemoveFromParent();
					const bool bSubChildRemoved = Child->GetEntities().Find(SubChild) == INDEX_NONE;
					ENTITY_TEST_TRUE(TEXT("Expecting the sub child to be removed succesfully"), bSubChildRemoved);
					ENTITY_TEST_EQUAL(TEXT("Expecting the sub child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(SubChild), EEntityNotificationState::Uninitialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Child), 0);
					const bool bChildRemoved = FEntityAutomationAccess::RemoveEntity(Entity, Child);
					ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bChildRemoved);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
				});
				It("RemovedFromWorld", [this]()
				{
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity);
					FEntityAutomationAccess::NotifyEndSimulation(Entity);
					FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
					SubChild->RemoveFromParent();
					const bool bSubChildRemoved = Child->GetEntities().Find(SubChild) == INDEX_NONE;
					ENTITY_TEST_TRUE(TEXT("Expecting the sub child to be removed succesfully"), bSubChildRemoved);
					ENTITY_TEST_EQUAL(TEXT("Expecting the sub child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(SubChild), EEntityNotificationState::Uninitialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Child), 0);
					const bool bChildRemoved = FEntityAutomationAccess::RemoveEntity(Entity, Child);
					ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bChildRemoved);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
				});
				It("Uninitialized", [this]()
				{
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity);
					FEntityAutomationAccess::NotifyEndSimulation(Entity);
					FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
					FEntityAutomationAccess::NotifyUninitialize(Entity, World);
					SubChild->RemoveFromParent();
					const bool bSubChildRemoved = Child->GetEntities().Find(SubChild) == INDEX_NONE;
					ENTITY_TEST_TRUE(TEXT("Expecting the sub child to be removed succesfully"), bSubChildRemoved);
					ENTITY_TEST_EQUAL(TEXT("Expecting the sub child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(SubChild), EEntityNotificationState::Uninitialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Child), 0);
					const bool bChildRemoved = FEntityAutomationAccess::RemoveEntity(Entity, Child);
					ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bChildRemoved);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
				});
			});

			Describe("DuringNotification", [this]()
			{
				Describe("ComponentOnSelf", [this]()
				{
					BeforeEach([this]
					{
						CompLambda = FEntityAutomationAccess::CreateComponent<verse::lambda_test_component>(Entity);
						check(CompLambda);
					});
					It("Initializing", [this]()
					{
						CompLambda->OnInitializedFunc = [this]()
						{
							Child->RemoveFromParent();
							bOperationSucceeded = Entity->GetEntities().Find(Child) == INDEX_NONE;
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});
					It("AddingToWorld", [this]()
					{
						CompLambda->OnAddedToSceneFunc = [this]()
						{
							Child->RemoveFromParent();
							bOperationSucceeded = Entity->GetEntities().Find(Child) == INDEX_NONE;
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});
					It("BeginningPlay", [this]()
					{
						CompLambda->OnBeginSimulationFunc = [this]()
						{
							Child->RemoveFromParent();
							bOperationSucceeded = Entity->GetEntities().Find(Child) == INDEX_NONE;
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});
					It("EndingPlay", [this]()
					{
						CompLambda->OnEndSimulationFunc = [this]()
						{
							Child->RemoveFromParent();
							bOperationSucceeded = Entity->GetEntities().Find(Child) == INDEX_NONE;
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						FEntityAutomationAccess::NotifyEndSimulation(Entity);
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});
					It("RemovingFromWorld", [this]()
					{
						CompLambda->OnRemovingFromSceneFunc = [this]()
						{
							Child->RemoveFromParent();
							bOperationSucceeded = Entity->GetEntities().Find(Child) == INDEX_NONE;
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						FEntityAutomationAccess::NotifyEndSimulation(Entity);
						FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});
					It("Uninitializing", [this]()
					{
						CompLambda->OnUninitializingFunc = [this]()
						{
							Child->RemoveFromParent();
							bOperationSucceeded = Entity->GetEntities().Find(Child) == INDEX_NONE;
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						FEntityAutomationAccess::NotifyEndSimulation(Entity);
						FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
						FEntityAutomationAccess::NotifyUninitialize(Entity, World);
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});
				});

				Describe("ComponentOnSiblingBefore", [this]()
				{
					BeforeEach([this]
					{
						Child2 = FEntityAutomationAccess::CreateEntity(Entity);
						check(Child2);
						CompLambda = FEntityAutomationAccess::CreateComponent<verse::lambda_test_component>(Child);
						check(CompLambda);
					});
					It("Initializing", [this]()
					{
						CompLambda->OnInitializedFunc = [this]()
						{
							Child2->RemoveFromParent();
							bOperationSucceeded = Entity->GetEntities().Find(Child2) == INDEX_NONE;
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child2), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 1);
					});
					It("AddingToWorld", [this]()
					{
						CompLambda->OnAddedToSceneFunc = [this]()
						{
							Child2->RemoveFromParent();
							bOperationSucceeded = Entity->GetEntities().Find(Child2) == INDEX_NONE;
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child2), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 1);
					});
					It("BeginningPlay", [this]()
					{
						CompLambda->OnBeginSimulationFunc = [this]()
						{
							Child2->RemoveFromParent();
							bOperationSucceeded = Entity->GetEntities().Find(Child2) == INDEX_NONE;
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child2), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 1);
					});
					It("EndingPlay", [this]()
					{
						CompLambda->OnEndSimulationFunc = [this]()
						{
							Child2->RemoveFromParent();
							bOperationSucceeded = Entity->GetEntities().Find(Child2) == INDEX_NONE;
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						FEntityAutomationAccess::NotifyEndSimulation(Entity);
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child2), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 1);
					});
					It("RemovingFromWorld", [this]()
					{
						CompLambda->OnRemovingFromSceneFunc = [this]()
						{
							Child2->RemoveFromParent();
							bOperationSucceeded = Entity->GetEntities().Find(Child2) == INDEX_NONE;
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						FEntityAutomationAccess::NotifyEndSimulation(Entity);
						FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child2), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 1);
					});
					It("Uninitializing", [this]()
					{
						CompLambda->OnUninitializingFunc = [this]()
						{
							Child2->RemoveFromParent();
							bOperationSucceeded = Entity->GetEntities().Find(Child2) == INDEX_NONE;
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						FEntityAutomationAccess::NotifyEndSimulation(Entity);
						FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
						FEntityAutomationAccess::NotifyUninitialize(Entity, World);
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child2), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 1);
					});
				});

				Describe("ComponentOnSiblingAfter", [this]()
				{
					BeforeEach([this]
					{
						Child2 = FEntityAutomationAccess::CreateEntity(Entity);
						check(Child2);
						CompLambda = FEntityAutomationAccess::CreateComponent<verse::lambda_test_component>(Child2);
						check(CompLambda);
					});
					It("Initializing", [this]()
					{
						CompLambda->OnInitializedFunc = [this]()
						{
							Child->RemoveFromParent();
							bOperationSucceeded = Entity->GetEntities().Find(Child) == INDEX_NONE;
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 1);
					});
					It("AddingToWorld", [this]()
					{
						CompLambda->OnAddedToSceneFunc = [this]()
						{
							Child->RemoveFromParent();
							bOperationSucceeded = Entity->GetEntities().Find(Child) == INDEX_NONE;
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 1);
					});
					It("BeginningPlay", [this]()
					{
						CompLambda->OnBeginSimulationFunc = [this]()
						{
							Child->RemoveFromParent();
							bOperationSucceeded = Entity->GetEntities().Find(Child) == INDEX_NONE;
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 1);
					});
					It("EndingPlay", [this]()
					{
						CompLambda->OnEndSimulationFunc = [this]()
						{
							Child->RemoveFromParent();
							bOperationSucceeded = Entity->GetEntities().Find(Child) == INDEX_NONE;
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						FEntityAutomationAccess::NotifyEndSimulation(Entity);
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 1);
					});
					It("RemovingFromWorld", [this]()
					{
						CompLambda->OnRemovingFromSceneFunc = [this]()
						{
							Child->RemoveFromParent();
							bOperationSucceeded = Entity->GetEntities().Find(Child) == INDEX_NONE;
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						FEntityAutomationAccess::NotifyEndSimulation(Entity);
						FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 1);
					});
					It("Uninitializing", [this]()
					{
						CompLambda->OnUninitializingFunc = [this]()
						{
							Child->RemoveFromParent();
							bOperationSucceeded = Entity->GetEntities().Find(Child) == INDEX_NONE;
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						FEntityAutomationAccess::NotifyEndSimulation(Entity);
						FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
						FEntityAutomationAccess::NotifyUninitialize(Entity, World);
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 1);
					});
				});

				Describe("ComponentOnChild", [this]()
				{
					BeforeEach([this]
					{
						CompLambda = FEntityAutomationAccess::CreateComponent<verse::lambda_test_component>(Child);
						check(CompLambda);
					});
					It("Initializing", [this]()
					{
						CompLambda->OnInitializedFunc = [this]()
						{
							Child->RemoveFromParent();
							bOperationSucceeded = Entity->GetEntities().Find(Child) == INDEX_NONE;
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});
					It("AddingToWorld", [this]()
					{
						CompLambda->OnAddedToSceneFunc = [this]()
						{
							Child->RemoveFromParent();
							bOperationSucceeded = Entity->GetEntities().Find(Child) == INDEX_NONE;
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});
					It("BeginningPlay", [this]()
					{
						CompLambda->OnBeginSimulationFunc = [this]()
						{
							Child->RemoveFromParent();
							bOperationSucceeded = Entity->GetEntities().Find(Child) == INDEX_NONE;
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});
					It("EndingPlay", [this]()
					{
						CompLambda->OnEndSimulationFunc = [this]()
						{
							Child->RemoveFromParent();
							bOperationSucceeded = Entity->GetEntities().Find(Child) == INDEX_NONE;
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						FEntityAutomationAccess::NotifyEndSimulation(Entity);
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});
					It("RemovingFromWorld", [this]()
					{
						CompLambda->OnRemovingFromSceneFunc = [this]()
						{
							Child->RemoveFromParent();
							bOperationSucceeded = Entity->GetEntities().Find(Child) == INDEX_NONE;
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						FEntityAutomationAccess::NotifyEndSimulation(Entity);
						FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});
					It("Uninitializing", [this]()
					{
						CompLambda->OnUninitializingFunc = [this]()
						{
							Child->RemoveFromParent();
							bOperationSucceeded = Entity->GetEntities().Find(Child) == INDEX_NONE;
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						FEntityAutomationAccess::NotifyEndSimulation(Entity);
						FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
						FEntityAutomationAccess::NotifyUninitialize(Entity, World);
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});
				});

				Describe("ComponentOnChildOfChild", [this]()
				{
					BeforeEach([this]
					{
						Child2 = FEntityAutomationAccess::CreateEntity(Child);
						check(Child2);
						CompLambda = FEntityAutomationAccess::CreateComponent<verse::lambda_test_component>(Child2);
						check(CompLambda);
					});
					It("Initializing", [this]()
					{
						CompLambda->OnInitializedFunc = [this]()
						{
							Child->RemoveFromParent();
							bOperationSucceeded = Entity->GetEntities().Find(Child) == INDEX_NONE;
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});
					It("AddingToWorld", [this]()
					{
						CompLambda->OnAddedToSceneFunc = [this]()
						{
							Child->RemoveFromParent();
							bOperationSucceeded = Entity->GetEntities().Find(Child) == INDEX_NONE;
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});
					It("BeginningPlay", [this]()
					{
						CompLambda->OnBeginSimulationFunc = [this]()
						{
							Child->RemoveFromParent();
							bOperationSucceeded = Entity->GetEntities().Find(Child) == INDEX_NONE;
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});
					It("EndingPlay", [this]()
					{
						CompLambda->OnEndSimulationFunc = [this]()
						{
							Child->RemoveFromParent();
							bOperationSucceeded = Entity->GetEntities().Find(Child) == INDEX_NONE;
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						FEntityAutomationAccess::NotifyEndSimulation(Entity);
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});
					It("RemovingFromWorld", [this]()
					{
						CompLambda->OnRemovingFromSceneFunc = [this]()
						{
							Child->RemoveFromParent();
							bOperationSucceeded = Entity->GetEntities().Find(Child) == INDEX_NONE;
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						FEntityAutomationAccess::NotifyEndSimulation(Entity);
						FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});
					It("Uninitializing", [this]()
					{
						CompLambda->OnUninitializingFunc = [this]()
						{
							Child->RemoveFromParent();
							bOperationSucceeded = Entity->GetEntities().Find(Child) == INDEX_NONE;
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						FEntityAutomationAccess::NotifyEndSimulation(Entity);
						FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
						FEntityAutomationAccess::NotifyUninitialize(Entity, World);
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});
				});
			});

			Describe("DuringNotification_AlreadyNotified", [this]()
			{
				Describe("ComponentOnSelf", [this]()
				{
					BeforeEach([this]
					{
						CompLambda = FEntityAutomationAccess::ConstructComponent<verse::lambda_test_component>(Entity);
						check(CompLambda);
					});
					It("Initializing", [this]()
					{
						CompLambda->OnInitializedFunc = [this]()
						{
							Child->RemoveFromParent();
							bOperationSucceeded = Entity->GetEntities().Find(Child) == INDEX_NONE;
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						Entity->AddComponentsNative({CompLambda});
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});
					It("AddingToWorld", [this]()
					{
						CompLambda->OnAddedToSceneFunc = [this]()
						{
							Child->RemoveFromParent();
							bOperationSucceeded = Entity->GetEntities().Find(Child) == INDEX_NONE;
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						Entity->AddComponentsNative({CompLambda});
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});
					It("BeginningPlay", [this]()
					{
						CompLambda->OnBeginSimulationFunc = [this]()
						{
							Child->RemoveFromParent();
							bOperationSucceeded = Entity->GetEntities().Find(Child) == INDEX_NONE;
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						Entity->AddComponentsNative({CompLambda});
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});
					It("EndingPlay", [this]()
					{
						CompLambda->OnEndSimulationFunc = [this]()
						{
							Child->RemoveFromParent();
							bOperationSucceeded = Entity->GetEntities().Find(Child) == INDEX_NONE;
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						Entity->AddComponentsNative({CompLambda});
						CompLambda->RemoveFromEntity();
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});
					It("RemovingFromWorld", [this]()
					{
						CompLambda->OnRemovingFromSceneFunc = [this]()
						{
							Child->RemoveFromParent();
							bOperationSucceeded = Entity->GetEntities().Find(Child) == INDEX_NONE;
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						Entity->AddComponentsNative({CompLambda});
						CompLambda->RemoveFromEntity();
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});
					It("Uninitializing", [this]()
					{
						CompLambda->OnUninitializingFunc = [this]()
						{
							Child->RemoveFromParent();
							bOperationSucceeded = Entity->GetEntities().Find(Child) == INDEX_NONE;
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						Entity->AddComponentsNative({CompLambda});
						CompLambda->RemoveFromEntity();
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});
				});

				Describe("ComponentOnSibling", [this]()
				{
					BeforeEach([this]
					{
						Child2 = FEntityAutomationAccess::CreateEntity(Entity);
						check(Child2);
						CompLambda = FEntityAutomationAccess::ConstructComponent<verse::lambda_test_component>(Child);
						check(CompLambda);
					});
					It("Initializing", [this]()
					{
						CompLambda->OnInitializedFunc = [this]()
						{
							Child2->RemoveFromParent();
							bOperationSucceeded = Entity->GetEntities().Find(Child2) == INDEX_NONE;
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						Child->AddComponentsNative({CompLambda});
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child2), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 1);
					});
					It("AddingToWorld", [this]()
					{
						CompLambda->OnAddedToSceneFunc = [this]()
						{
							Child2->RemoveFromParent();
							bOperationSucceeded = Entity->GetEntities().Find(Child2) == INDEX_NONE;
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						Child->AddComponentsNative({CompLambda});
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child2), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 1);
					});
					It("BeginningPlay", [this]()
					{
						CompLambda->OnBeginSimulationFunc = [this]()
						{
							Child2->RemoveFromParent();
							bOperationSucceeded = Entity->GetEntities().Find(Child2) == INDEX_NONE;
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						Child->AddComponentsNative({CompLambda});
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child2), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 1);
					});
					It("EndingPlay", [this]()
					{
						CompLambda->OnEndSimulationFunc = [this]()
						{
							Child2->RemoveFromParent();
							bOperationSucceeded = Entity->GetEntities().Find(Child2) == INDEX_NONE;
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						Child->AddComponentsNative({CompLambda});
						CompLambda->RemoveFromEntity();
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child2), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 1);
					});
					It("RemovingFromWorld", [this]()
					{
						CompLambda->OnRemovingFromSceneFunc = [this]()
						{
							Child2->RemoveFromParent();
							bOperationSucceeded = Entity->GetEntities().Find(Child2) == INDEX_NONE;
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						Child->AddComponentsNative({CompLambda});
						CompLambda->RemoveFromEntity();
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child2), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 1);
					});
					It("Uninitializing", [this]()
					{
						CompLambda->OnUninitializingFunc = [this]()
						{
							Child2->RemoveFromParent();
							bOperationSucceeded = Entity->GetEntities().Find(Child2) == INDEX_NONE;
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						Child->AddComponentsNative({CompLambda});
						CompLambda->RemoveFromEntity();
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child2), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 1);
					});

				});

				Describe("ComponentOnChild", [this]()
				{
					BeforeEach([this]
					{
						CompLambda = FEntityAutomationAccess::ConstructComponent<verse::lambda_test_component>(Child);
						check(CompLambda);
					});
					It("Initializing", [this]()
					{
						CompLambda->OnInitializedFunc = [this]()
						{
							Child->RemoveFromParent();
							bOperationSucceeded = Entity->GetEntities().Find(Child) == INDEX_NONE;
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						Child->AddComponentsNative({CompLambda});
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});
					It("AddingToWorld", [this]()
					{
						CompLambda->OnAddedToSceneFunc = [this]()
						{
							Child->RemoveFromParent();
							bOperationSucceeded = Entity->GetEntities().Find(Child) == INDEX_NONE;
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						Child->AddComponentsNative({CompLambda});
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});
					It("BeginningPlay", [this]()
					{
						CompLambda->OnBeginSimulationFunc = [this]()
						{
							Child->RemoveFromParent();
							bOperationSucceeded = Entity->GetEntities().Find(Child) == INDEX_NONE;
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						Child->AddComponentsNative({CompLambda});
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});
					It("EndingPlay", [this]()
					{
						CompLambda->OnEndSimulationFunc = [this]()
						{
							Child->RemoveFromParent();
							bOperationSucceeded = Entity->GetEntities().Find(Child) == INDEX_NONE;
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						Child->AddComponentsNative({CompLambda});
						CompLambda->RemoveFromEntity();
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});
					It("RemovingFromWorld", [this]()
					{
						CompLambda->OnRemovingFromSceneFunc = [this]()
						{
							Child->RemoveFromParent();
							bOperationSucceeded = Entity->GetEntities().Find(Child) == INDEX_NONE;
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						Child->AddComponentsNative({CompLambda});
						CompLambda->RemoveFromEntity();
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});
					It("Uninitializing", [this]()
					{
						CompLambda->OnUninitializingFunc = [this]()
						{
							Child->RemoveFromParent();
							bOperationSucceeded = Entity->GetEntities().Find(Child) == INDEX_NONE;
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						Child->AddComponentsNative({CompLambda});
						CompLambda->RemoveFromEntity();
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});

				});

				Describe("ComponentOnChildOfChild", [this]()
				{
					BeforeEach([this]
					{
						Child2 = FEntityAutomationAccess::CreateEntity(Child);
						check(Child2);
						CompLambda = FEntityAutomationAccess::ConstructComponent<verse::lambda_test_component>(Child2);
						check(CompLambda);
					});
					It("Initializing", [this]()
					{
						CompLambda->OnInitializedFunc = [this]()
						{
							Child->RemoveFromParent();
							bOperationSucceeded = Entity->GetEntities().Find(Child) == INDEX_NONE;
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						Child2->AddComponentsNative({CompLambda});
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});
					It("AddingToWorld", [this]()
					{
						CompLambda->OnAddedToSceneFunc = [this]()
						{
							Child->RemoveFromParent();
							bOperationSucceeded = Entity->GetEntities().Find(Child) == INDEX_NONE;
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						Child2->AddComponentsNative({CompLambda});
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});
					It("BeginningPlay", [this]()
					{
						CompLambda->OnBeginSimulationFunc = [this]()
						{
							Child->RemoveFromParent();
							bOperationSucceeded = Entity->GetEntities().Find(Child) == INDEX_NONE;
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						Child2->AddComponentsNative({CompLambda});
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});
					It("EndingPlay", [this]()
					{
						CompLambda->OnEndSimulationFunc = [this]()
						{
							Child->RemoveFromParent();
							bOperationSucceeded = Entity->GetEntities().Find(Child) == INDEX_NONE;
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						Child2->AddComponentsNative({CompLambda});
						CompLambda->RemoveFromEntity();
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});
					It("RemovingFromWorld", [this]()
					{
						CompLambda->OnRemovingFromSceneFunc = [this]()
						{
							Child->RemoveFromParent();
							bOperationSucceeded = Entity->GetEntities().Find(Child) == INDEX_NONE;
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						Child2->AddComponentsNative({CompLambda});
						CompLambda->RemoveFromEntity();
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});
					It("Uninitializing", [this]()
					{
						CompLambda->OnUninitializingFunc = [this]()
						{
							Child->RemoveFromParent();
							bOperationSucceeded = Entity->GetEntities().Find(Child) == INDEX_NONE;
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						Child2->AddComponentsNative({CompLambda});
						CompLambda->RemoveFromEntity();
						ENTITY_TEST_TRUE(TEXT("Expecting the child to be removed succesfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the child to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the entity to not have any child entity"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), 0);
					});

				});
			});
		});

		Describe("CreateComponent", [this]()
		{
			Describe("BetweenNotification", [this]()
			{
				It("Created.NotifyAll", [this]()
				{
					Comp = FEntityAutomationAccess::CreateComponent<verse::test_component>(Entity);
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the component to be created"), Comp);
					bOperationSucceeded = Entity->GetComponentByType<verse::test_component>() != nullptr;
					ENTITY_TEST_TRUE(TEXT("Expecting the get component by type to return the newly created component"), bOperationSucceeded);

					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					ENTITY_TEST_EQUAL(TEXT("Expecting the component to be initialized"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Initialized);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					ENTITY_TEST_EQUAL(TEXT("Expecting the component to be added to world"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::AddedToScene);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity);
					ENTITY_TEST_EQUAL(TEXT("Expecting the component to be added to world"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::BeganSimulation);
					FEntityAutomationAccess::NotifyEndSimulation(Entity);
					ENTITY_TEST_EQUAL(TEXT("Expecting the component to be added to world"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::EndedSimulation);
					FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
					ENTITY_TEST_EQUAL(TEXT("Expecting the component to be removed from world"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::RemovedFromScene);
					FEntityAutomationAccess::NotifyUninitialize(Entity, World);
					ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Uninitialized);
				});

				It("Created.WithoutBeginPlay", [this]()
				{
					Comp = FEntityAutomationAccess::CreateComponent<verse::test_component>(Entity);
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the component to be created"), Comp);
					bOperationSucceeded = Entity->GetComponentByType<verse::test_component>() != nullptr;
					ENTITY_TEST_TRUE(TEXT("Expecting the get component by type to return the newly created component"), bOperationSucceeded);

					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					ENTITY_TEST_EQUAL(TEXT("Expecting the component to be initialized"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Initialized);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					ENTITY_TEST_EQUAL(TEXT("Expecting the component to be added to world"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::AddedToScene);
					FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
					ENTITY_TEST_EQUAL(TEXT("Expecting the component to be removed from world"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::RemovedFromScene);
					FEntityAutomationAccess::NotifyUninitialize(Entity, World);
					ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Uninitialized);
				});

				It("Initialized", [this]()
				{
					FEntityAutomationAccess::NotifyInitialize(Entity, World);

					Comp = FEntityAutomationAccess::CreateComponent<verse::test_component>(Entity);
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the component to be created"), Comp);
					bOperationSucceeded = Entity->GetComponentByType<verse::test_component>() != nullptr;
					ENTITY_TEST_TRUE(TEXT("Expecting the get component by type to return the newly created component"), bOperationSucceeded);

					ENTITY_TEST_EQUAL(TEXT("Expecting the component to be initialized"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Initialized);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					ENTITY_TEST_EQUAL(TEXT("Expecting the component to be added to world"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::AddedToScene);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity);
					ENTITY_TEST_EQUAL(TEXT("Expecting the component to be added to world"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::BeganSimulation);
					FEntityAutomationAccess::NotifyEndSimulation(Entity);
					ENTITY_TEST_EQUAL(TEXT("Expecting the component to be added to world"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::EndedSimulation);
					FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
					ENTITY_TEST_EQUAL(TEXT("Expecting the component to be removed from world"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::RemovedFromScene);
					FEntityAutomationAccess::NotifyUninitialize(Entity, World);
					ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Uninitialized);
				});

				It("AddedToWorld", [this]()
				{
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);

					Comp = FEntityAutomationAccess::CreateComponent<verse::test_component>(Entity);
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the component to be created"), Comp);
					bOperationSucceeded = Entity->GetComponentByType<verse::test_component>() != nullptr;
					ENTITY_TEST_TRUE(TEXT("Expecting the get component by type to return the newly created component"), bOperationSucceeded);

					ENTITY_TEST_EQUAL(TEXT("Expecting the component to be added to world"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::AddedToScene);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity);
					ENTITY_TEST_EQUAL(TEXT("Expecting the component to be added to world"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::BeganSimulation);
					FEntityAutomationAccess::NotifyEndSimulation(Entity);
					ENTITY_TEST_EQUAL(TEXT("Expecting the component to be added to world"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::EndedSimulation);
					FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
					ENTITY_TEST_EQUAL(TEXT("Expecting the component to be removed from world"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::RemovedFromScene);
					FEntityAutomationAccess::NotifyUninitialize(Entity, World);
					ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Uninitialized);
				});

				It("BeganPlay", [this]()
				{
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity);

					Comp = FEntityAutomationAccess::CreateComponent<verse::test_component>(Entity);
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the component to be created"), Comp);
					bOperationSucceeded = Entity->GetComponentByType<verse::test_component>() != nullptr;
					ENTITY_TEST_TRUE(TEXT("Expecting the get component by type to return the newly created component"), bOperationSucceeded);

					ENTITY_TEST_EQUAL(TEXT("Expecting the component to be added to world"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::BeganSimulation);
					FEntityAutomationAccess::NotifyEndSimulation(Entity);
					ENTITY_TEST_EQUAL(TEXT("Expecting the component to be added to world"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::EndedSimulation);
					FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
					ENTITY_TEST_EQUAL(TEXT("Expecting the component to be removed from world"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::RemovedFromScene);
					FEntityAutomationAccess::NotifyUninitialize(Entity, World);
					ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Uninitialized);
				});

				It("EndedPlay", [this]()
				{
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity);
					FEntityAutomationAccess::NotifyEndSimulation(Entity);

					Comp = FEntityAutomationAccess::CreateComponent<verse::test_component>(Entity);
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the component to be created"), Comp);
					bOperationSucceeded = Entity->GetComponentByType<verse::test_component>() != nullptr;
					ENTITY_TEST_TRUE(TEXT("Expecting the get component by type to return the newly created component"), bOperationSucceeded);

					ENTITY_TEST_EQUAL(TEXT("Expecting the component to be added to world"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::AddedToScene);
					FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
					ENTITY_TEST_EQUAL(TEXT("Expecting the component to be removed from world"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::RemovedFromScene);
					FEntityAutomationAccess::NotifyUninitialize(Entity, World);
					ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Uninitialized);
				});

				It("RemovedFromWorld", [this]()
				{
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity);
					FEntityAutomationAccess::NotifyEndSimulation(Entity);
					FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);

					Comp = FEntityAutomationAccess::CreateComponent<verse::test_component>(Entity);
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the component to be created"), Comp);
					bOperationSucceeded = Entity->GetComponentByType<verse::test_component>() != nullptr;
					ENTITY_TEST_TRUE(TEXT("Expecting the get component by type to return the newly created component"), bOperationSucceeded);

					ENTITY_TEST_EQUAL(TEXT("Expecting the component to be added to world"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Initialized);
					FEntityAutomationAccess::NotifyUninitialize(Entity, World);
					ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Uninitialized);
				});

				It("Uninitialized", [this]()
				{
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity);
					FEntityAutomationAccess::NotifyEndSimulation(Entity);
					FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
					FEntityAutomationAccess::NotifyUninitialize(Entity, World);

					Comp = FEntityAutomationAccess::CreateComponent<verse::test_component>(Entity);
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the component to be created"), Comp);
					bOperationSucceeded = Entity->GetComponentByType<verse::test_component>() != nullptr;
					ENTITY_TEST_TRUE(TEXT("Expecting the get component by type to return the newly created component"), bOperationSucceeded);

					ENTITY_TEST_EQUAL(TEXT("Expecting the component to be added to world"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Created);
				});
			});

			Describe("DuringNotification", [this]()
			{
				BeforeEach([this]
				{
					CompLambda = FEntityAutomationAccess::CreateComponent<verse::lambda_test_component>(Entity);
					check(CompLambda);
				});
				It("Initializing", [this]()
				{
					CompLambda->OnInitializedFunc = [this]()
					{
						Comp = FEntityAutomationAccess::CreateComponent<verse::test_component>(CompLambda->GetEntity());
						bOperationSucceeded = CompLambda->GetEntity()->GetComponentByType<verse::test_component>() != nullptr;
					};
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the a component to be created"), Comp);
					ENTITY_TEST_EQUAL(TEXT("Expecting the component to be initialized"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Initialized);
					ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Expecting the entity to have at least 2 components"), FEntityAutomationAccess::GetNumEntityComponents(Entity), 2);
					ENTITY_TEST_TRUE(TEXT("Expecting the get component by type to return the newly created component"), bOperationSucceeded);
				});

				It("AddingToWorld", [this]()
				{
					CompLambda->OnAddedToSceneFunc = [this]()
					{
						Comp = FEntityAutomationAccess::CreateComponent<verse::test_component>(CompLambda->GetEntity());
						bOperationSucceeded = CompLambda->GetEntity()->GetComponentByType<verse::test_component>() != nullptr;
					};
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the a component to be created"), Comp);
					ENTITY_TEST_EQUAL(TEXT("Expecting the component to be added to world"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::AddedToScene);
					ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Expecting the entity to have at least 2 components"), FEntityAutomationAccess::GetNumEntityComponents(Entity), 2);
					ENTITY_TEST_TRUE(TEXT("Expecting the get component by type to return the newly created component"), bOperationSucceeded);
				});

				It("BeginningPlay", [this]()
				{
					CompLambda->OnBeginSimulationFunc = [this]()
					{
						Comp = FEntityAutomationAccess::CreateComponent<verse::test_component>(CompLambda->GetEntity());
						bOperationSucceeded = CompLambda->GetEntity()->GetComponentByType<verse::test_component>() != nullptr;
					};
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity);
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the a component to be created"), Comp);
					ENTITY_TEST_EQUAL(TEXT("Expecting the component to have begun play"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::BeganSimulation);
					ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Expecting the entity to have at least 2 components"), FEntityAutomationAccess::GetNumEntityComponents(Entity), 2);
					ENTITY_TEST_TRUE(TEXT("Expecting the get component by type to return the newly created component"), bOperationSucceeded);
				});

				It("EndingPlay", [this]()
				{
					CompLambda->OnEndSimulationFunc = [this]()
					{
						Comp = FEntityAutomationAccess::CreateComponent<verse::test_component>(CompLambda->GetEntity());
						bOperationSucceeded = CompLambda->GetEntity()->GetComponentByType<verse::test_component>() != nullptr;
					};
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity);
					FEntityAutomationAccess::NotifyEndSimulation(Entity);
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the a component to be created"), Comp);
					ENTITY_TEST_EQUAL(TEXT("Expecting the component to be added to world"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::AddedToScene);
					ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Expecting the entity to have at least 2 components"), FEntityAutomationAccess::GetNumEntityComponents(Entity), 2);
					ENTITY_TEST_TRUE(TEXT("Expecting the get component by type to return the newly created component"), bOperationSucceeded);
				});

				It("RemovingFromWorld", [this]()
				{
					CompLambda->OnRemovingFromSceneFunc = [this]()
					{
						Comp = FEntityAutomationAccess::CreateComponent<verse::test_component>(CompLambda->GetEntity());
						bOperationSucceeded = CompLambda->GetEntity()->GetComponentByType<verse::test_component>() != nullptr;
					};
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity);
					FEntityAutomationAccess::NotifyEndSimulation(Entity);
					FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the a component to be created"), Comp);
					ENTITY_TEST_EQUAL(TEXT("Expecting the component to be initialized"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Initialized);
					ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Expecting the entity to have at least 2 components"), FEntityAutomationAccess::GetNumEntityComponents(Entity), 2);
					ENTITY_TEST_TRUE(TEXT("Expecting the get component by type to return the newly created component"), bOperationSucceeded);
				});

				It("Uninitializing", [this]()
				{
					CompLambda->OnUninitializingFunc = [this]()
					{
						Comp = FEntityAutomationAccess::CreateComponent<verse::test_component>(CompLambda->GetEntity());
						bOperationSucceeded = CompLambda->GetEntity()->GetComponentByType<verse::test_component>() != nullptr;
					};
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity);
					FEntityAutomationAccess::NotifyEndSimulation(Entity);
					FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
					FEntityAutomationAccess::NotifyUninitialize(Entity, World);
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the a component to be created"), Comp);
					ENTITY_TEST_EQUAL(TEXT("Expecting the component to be created"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Created);
					ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Expecting the entity to have at least 2 components"), FEntityAutomationAccess::GetNumEntityComponents(Entity), 2);
					ENTITY_TEST_TRUE(TEXT("Expecting the get component by type to return the newly created component"), bOperationSucceeded);
				});
			});

			Describe("DuringNotification_AlreadyNotified", [this]()
			{
				BeforeEach([this]
				{
					CompLambda = FEntityAutomationAccess::ConstructComponent<verse::lambda_test_component>(Entity);
					check(CompLambda);
				});

				It("Initializing", [this]()
				{
					CompLambda->OnInitializedFunc = [this]()
					{
						Comp = FEntityAutomationAccess::CreateComponent<verse::test_component>(CompLambda->GetEntity());
						bOperationSucceeded = CompLambda->GetEntity()->GetComponentByType<verse::test_component>() != nullptr;
					};
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					Entity->AddComponentsNative({CompLambda});
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the a component to be created"), Comp);
					ENTITY_TEST_EQUAL(TEXT("Expecting the component to be initialized"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Initialized);
					ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Expecting the entity to have at least 2 components"), FEntityAutomationAccess::GetNumEntityComponents(Entity), 2);
					ENTITY_TEST_TRUE(TEXT("Expecting the get component by type to return the newly created component"), bOperationSucceeded);
				});

				It("AddingToWorld", [this]()
				{
					CompLambda->OnAddedToSceneFunc = [this]()
					{
						Comp = FEntityAutomationAccess::CreateComponent<verse::test_component>(CompLambda->GetEntity());
						bOperationSucceeded = CompLambda->GetEntity()->GetComponentByType<verse::test_component>() != nullptr;
					};
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					Entity->AddComponentsNative({CompLambda});
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the a component to be created"), Comp);
					ENTITY_TEST_EQUAL(TEXT("Expecting the component to be added to world"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::AddedToScene);
					ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Expecting the entity to have at least 2 components"), FEntityAutomationAccess::GetNumEntityComponents(Entity), 2);
					ENTITY_TEST_TRUE(TEXT("Expecting the get component by type to return the newly created component"), bOperationSucceeded);
				});

				It("BeginningPlay", [this]()
				{
					CompLambda->OnBeginSimulationFunc = [this]()
					{
						Comp = FEntityAutomationAccess::CreateComponent<verse::test_component>(CompLambda->GetEntity());
						bOperationSucceeded = CompLambda->GetEntity()->GetComponentByType<verse::test_component>() != nullptr;
					};
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity);
					Entity->AddComponentsNative({CompLambda});
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the a component to be created"), Comp);
					ENTITY_TEST_EQUAL(TEXT("Expecting the component to have begun play"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::BeganSimulation);
					ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Expecting the entity to have at least 2 components"), FEntityAutomationAccess::GetNumEntityComponents(Entity), 2);
					ENTITY_TEST_TRUE(TEXT("Expecting the get component by type to return the newly created component"), bOperationSucceeded);
				});

				It("EndingPlay", [this]()
				{
					CompLambda->OnEndSimulationFunc = [this]()
					{
						Comp = FEntityAutomationAccess::CreateComponent<verse::test_component>(CompLambda->GetEntity());
						bOperationSucceeded = CompLambda->GetEntity()->GetComponentByType<verse::test_component>() != nullptr;
					};
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity);
					Entity->AddComponentsNative({CompLambda});
					CompLambda->RemoveFromEntity();
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the a component to be created"), Comp);
					ENTITY_TEST_EQUAL(TEXT("Expecting the component to be added to world"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::BeganSimulation);
					ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Expecting the entity to have one component"), FEntityAutomationAccess::GetNumEntityComponents(Entity), 1);
					ENTITY_TEST_TRUE(TEXT("Expecting the get component by type to return the newly created component"), bOperationSucceeded);
				});

				It("RemovingFromWorld", [this]()
				{
					CompLambda->OnRemovingFromSceneFunc = [this]()
					{
						Comp = FEntityAutomationAccess::CreateComponent<verse::test_component>(CompLambda->GetEntity());
						bOperationSucceeded = CompLambda->GetEntity()->GetComponentByType<verse::test_component>() != nullptr;
					};
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					Entity->AddComponentsNative({CompLambda});
					CompLambda->RemoveFromEntity();
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the a component to be created"), Comp);
					ENTITY_TEST_EQUAL(TEXT("Expecting the component to be initialized"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::AddedToScene);
					ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Expecting the entity to have one component"), FEntityAutomationAccess::GetNumEntityComponents(Entity), 1);
					ENTITY_TEST_TRUE(TEXT("Expecting the get component by type to return the newly created component"), bOperationSucceeded);
				});

				It("Uninitializing", [this]()
				{
					CompLambda->OnUninitializingFunc = [this]()
					{
						Comp = FEntityAutomationAccess::CreateComponent<verse::test_component>(CompLambda->GetEntity());
						bOperationSucceeded = CompLambda->GetEntity()->GetComponentByType<verse::test_component>() != nullptr;
					};
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					Entity->AddComponentsNative({CompLambda});
					CompLambda->RemoveFromEntity();
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the a component to be created"), Comp);
					ENTITY_TEST_EQUAL(TEXT("Expecting the component to be created"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Initialized);
					ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Expecting the entity to have one component"), FEntityAutomationAccess::GetNumEntityComponents(Entity), 1);
					ENTITY_TEST_TRUE(TEXT("Expecting the get component by type to return the newly created component"), bOperationSucceeded);
				});
			});
		});

		Describe("RemoveComponent", [this]()
		{
			Describe("BetweenNotification", [this]()
			{
				BeforeEach([this]
				{
					Comp = FEntityAutomationAccess::CreateComponent<verse::test_component>(Entity);
					check(Comp);
					ENTITY_TEST_TRUE(TEXT("Expecting component to be considered in an entity"), Comp->IsInEntity());
				});

				It("Created", [this]()
				{
					const int CompCountBeforeRemoval = FEntityAutomationAccess::GetNumEntityComponents(Entity);
					const bool bCompRemoved = FEntityAutomationAccess::RemoveComponent(Entity, Comp);
					ENTITY_TEST_TRUE(TEXT("Expecting the component to be removed"), bCompRemoved);
					ENTITY_TEST_EQUAL(TEXT("Expecting the component to be created"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Created);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one less component after removal"), FEntityAutomationAccess::GetNumEntityComponents(Entity), CompCountBeforeRemoval - 1);
					ENTITY_TEST_FALSE(TEXT("Expecting component to not be considered in an entity"), Comp->IsInEntity());
				});

				It("Initialized", [this]()
				{
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					const int CompCountBeforeRemoval = FEntityAutomationAccess::GetNumEntityComponents(Entity);
					const bool bCompRemoved = FEntityAutomationAccess::RemoveComponent(Entity, Comp);
					ENTITY_TEST_TRUE(TEXT("Expecting the component to be removed"), bCompRemoved);
					ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Uninitialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one less component after removal"), FEntityAutomationAccess::GetNumEntityComponents(Entity), CompCountBeforeRemoval - 1);
					ENTITY_TEST_FALSE(TEXT("Expecting component to not be considered in an entity"), Comp->IsInEntity());
				});

				It("AddedToWorld", [this]()
				{
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					const int CompCountBeforeRemoval = FEntityAutomationAccess::GetNumEntityComponents(Entity);
					const bool bCompRemoved = FEntityAutomationAccess::RemoveComponent(Entity, Comp);
					ENTITY_TEST_TRUE(TEXT("Expecting the component to be removed"), bCompRemoved);
					ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Uninitialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one less component after removal"), FEntityAutomationAccess::GetNumEntityComponents(Entity), CompCountBeforeRemoval - 1);
					ENTITY_TEST_FALSE(TEXT("Expecting component to not be considered in an entity"), Comp->IsInEntity());
				});

				It("BeganPlay", [this]()
				{
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity);
					const int CompCountBeforeRemoval = FEntityAutomationAccess::GetNumEntityComponents(Entity);
					const bool bCompRemoved = FEntityAutomationAccess::RemoveComponent(Entity, Comp);
					ENTITY_TEST_TRUE(TEXT("Expecting the component to be removed"), bCompRemoved);
					ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Uninitialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one less component after removal"), FEntityAutomationAccess::GetNumEntityComponents(Entity), CompCountBeforeRemoval - 1);
					ENTITY_TEST_FALSE(TEXT("Expecting component to not be considered in an entity"), Comp->IsInEntity());
				});

				It("EndedPlay", [this]()
				{
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity);
					FEntityAutomationAccess::NotifyEndSimulation(Entity);
					const int CompCountBeforeRemoval = FEntityAutomationAccess::GetNumEntityComponents(Entity);
					const bool bCompRemoved = FEntityAutomationAccess::RemoveComponent(Entity, Comp);
					ENTITY_TEST_TRUE(TEXT("Expecting the component to be removed"), bCompRemoved);
					ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Uninitialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one less component after removal"), FEntityAutomationAccess::GetNumEntityComponents(Entity), CompCountBeforeRemoval - 1);
					ENTITY_TEST_FALSE(TEXT("Expecting component to not be considered in an entity"), Comp->IsInEntity());
				});

				It("RemovedFromWorld", [this]()
				{
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity);
					FEntityAutomationAccess::NotifyEndSimulation(Entity);
					FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
					const int CompCountBeforeRemoval = FEntityAutomationAccess::GetNumEntityComponents(Entity);
					const bool bCompRemoved = FEntityAutomationAccess::RemoveComponent(Entity, Comp);
					ENTITY_TEST_TRUE(TEXT("Expecting the component to be removed"), bCompRemoved);
					ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Uninitialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one less component after removal"), FEntityAutomationAccess::GetNumEntityComponents(Entity), CompCountBeforeRemoval - 1);
					ENTITY_TEST_FALSE(TEXT("Expecting component to not be considered in an entity"), Comp->IsInEntity());
				});

				It("Uninitialized", [this]()
				{
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity);
					FEntityAutomationAccess::NotifyEndSimulation(Entity);
					FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
					FEntityAutomationAccess::NotifyUninitialize(Entity, World);
					const int CompCountBeforeRemoval = FEntityAutomationAccess::GetNumEntityComponents(Entity);
					const bool bCompRemoved = FEntityAutomationAccess::RemoveComponent(Entity, Comp);
					ENTITY_TEST_TRUE( TEXT("Expecting the component to be removed"), bCompRemoved);
					ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Uninitialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one less component after removal"), FEntityAutomationAccess::GetNumEntityComponents(Entity), CompCountBeforeRemoval - 1);
					ENTITY_TEST_FALSE(TEXT("Expecting component to not be considered in an entity"), Comp->IsInEntity());
				});
			});

			Describe("DuringNotification", [this]()
			{
				Describe("ComponentOnSiblingBefore", [this]()
				{
					BeforeEach([this]
					{
						Comp = FEntityAutomationAccess::CreateComponent<verse::test_component>(Entity);
						check(Comp);
						CompLambda = FEntityAutomationAccess::CreateComponent<verse::lambda_test_component>(Entity);
						check(CompLambda);
					});

					It("Initializing", [this]()
					{
						CompLambda->OnInitializedFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveComponent(Entity, Comp);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Expecting the entity to have at least 1 component"), FEntityAutomationAccess::GetNumEntityComponents(Entity), 1);
						ENTITY_TEST_FALSE(TEXT("Expecting component to not be considered in an entity"), Comp->IsInEntity());
					});

					It("AddingToWorld", [this]()
					{
						CompLambda->OnAddedToSceneFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveComponent(Entity, Comp);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Expecting the entity to have at least 1 component"), FEntityAutomationAccess::GetNumEntityComponents(Entity), 1);
						ENTITY_TEST_FALSE(TEXT("Expecting component to not be considered in an entity"), Comp->IsInEntity());
					});

					It("BeginningPlay", [this]()
					{
						CompLambda->OnBeginSimulationFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveComponent(Entity, Comp);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Expecting the entity to have at least 1 component"), FEntityAutomationAccess::GetNumEntityComponents(Entity), 1);
						ENTITY_TEST_FALSE(TEXT("Expecting component to not be considered in an entity"), Comp->IsInEntity());
					});

					It("EndingPlay", [this]()
					{
						CompLambda->OnEndSimulationFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveComponent(Entity, Comp);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						FEntityAutomationAccess::NotifyEndSimulation(Entity);
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Expecting the entity to have at least 1 component"), FEntityAutomationAccess::GetNumEntityComponents(Entity), 1);
						ENTITY_TEST_FALSE(TEXT("Expecting component to not be considered in an entity"), Comp->IsInEntity());
					});

					It("RemovingFromWorld", [this]()
					{
						CompLambda->OnRemovingFromSceneFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveComponent(Entity, Comp);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						FEntityAutomationAccess::NotifyEndSimulation(Entity);
						FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Expecting the entity to have at least 1 component"), FEntityAutomationAccess::GetNumEntityComponents(Entity), 1);
						ENTITY_TEST_FALSE(TEXT("Expecting component to not be considered in an entity"), Comp->IsInEntity());
					});

					It("Uninitializing", [this]()
					{
						CompLambda->OnUninitializingFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveComponent(Entity, Comp);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						FEntityAutomationAccess::NotifyEndSimulation(Entity);
						FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
						FEntityAutomationAccess::NotifyUninitialize(Entity, World);
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Expecting the entity to have at least 1 component"), FEntityAutomationAccess::GetNumEntityComponents(Entity), 1);
						ENTITY_TEST_FALSE(TEXT("Expecting component to not be considered in an entity"), Comp->IsInEntity());
					});
				});

				Describe("ComponentOnSiblingAfter", [this]()
				{
					BeforeEach([this]
					{
						CompLambda = FEntityAutomationAccess::CreateComponent<verse::lambda_test_component>(Entity);
						check(CompLambda);
						Comp = FEntityAutomationAccess::CreateComponent<verse::test_component>(Entity);
						check(Comp);
					});

					It("Initializing", [this]()
					{
						CompLambda->OnInitializedFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveComponent(Entity, Comp);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Expecting the entity to have at least 1 component"), FEntityAutomationAccess::GetNumEntityComponents(Entity), 1);
						ENTITY_TEST_FALSE(TEXT("Expecting component to not be considered in an entity"), Comp->IsInEntity());
					});

					It("AddingToWorld", [this]()
					{
						CompLambda->OnAddedToSceneFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveComponent(Entity, Comp);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Expecting the entity to have at least 1 component"), FEntityAutomationAccess::GetNumEntityComponents(Entity), 1);
						ENTITY_TEST_FALSE(TEXT("Expecting component to not be considered in an entity"), Comp->IsInEntity());
					});

					It("BeginningPlay", [this]()
					{
						CompLambda->OnBeginSimulationFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveComponent(Entity, Comp);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Expecting the entity to have at least 1 component"), FEntityAutomationAccess::GetNumEntityComponents(Entity), 1);
						ENTITY_TEST_FALSE(TEXT("Expecting component to not be considered in an entity"), Comp->IsInEntity());
					});

					It("EndingPlay", [this]()
					{
						CompLambda->OnEndSimulationFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveComponent(Entity, Comp);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						FEntityAutomationAccess::NotifyEndSimulation(Entity);
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Expecting the entity to have at least 1 component"), FEntityAutomationAccess::GetNumEntityComponents(Entity), 1);
						ENTITY_TEST_FALSE(TEXT("Expecting component to not be considered in an entity"), Comp->IsInEntity());
					});

					It("RemovingFromWorld", [this]()
					{
						CompLambda->OnRemovingFromSceneFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveComponent(Entity, Comp);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						FEntityAutomationAccess::NotifyEndSimulation(Entity);
						FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Expecting the entity to have at least 1 component"), FEntityAutomationAccess::GetNumEntityComponents(Entity), 1);
						ENTITY_TEST_FALSE(TEXT("Expecting component to not be considered in an entity"), Comp->IsInEntity());
					});

					It("Uninitializing", [this]()
					{
						CompLambda->OnUninitializingFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveComponent(Entity, Comp);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						FEntityAutomationAccess::NotifyEndSimulation(Entity);
						FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
						FEntityAutomationAccess::NotifyUninitialize(Entity, World);
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Expecting the entity to have at least 1 component"), FEntityAutomationAccess::GetNumEntityComponents(Entity), 1);
						ENTITY_TEST_FALSE(TEXT("Expecting component to not be considered in an entity"), Comp->IsInEntity());
					});
				});

				Describe("ComponentOnSelf", [this]()
				{
					BeforeEach([this]
					{
						CompLambda = FEntityAutomationAccess::CreateComponent<verse::lambda_test_component>(Entity);
						check(CompLambda);
						ENTITY_TEST_TRUE(TEXT("Expecting component to be in an entity"), CompLambda->IsInEntity());
					});

					It("Initializing", [this]()
					{
						CompLambda->OnInitializedFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveComponent(Entity, CompLambda);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(CompLambda), EEntityNotificationState::Uninitialized);
						bOperationSucceeded = Entity->GetComponentByType<verse::lambda_test_component>() == nullptr;
						ENTITY_TEST_TRUE(TEXT("Expecting added component to be removed"), bOperationSucceeded);
						ENTITY_TEST_FALSE(TEXT("Expecting component to no longer be in an entity"), CompLambda->IsInEntity());

					});

					It("AddingToWorld", [this]()
					{
						CompLambda->OnAddedToSceneFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveComponent(Entity, CompLambda);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(CompLambda), EEntityNotificationState::Uninitialized);
						bOperationSucceeded = Entity->GetComponentByType<verse::lambda_test_component>() == nullptr;
						ENTITY_TEST_TRUE(TEXT("Expecting added component to be removed"), bOperationSucceeded);
						ENTITY_TEST_FALSE(TEXT("Expecting component to no longer be in an entity"), CompLambda->IsInEntity());
					});

					It("BeginningPlay", [this]()
					{
						CompLambda->OnBeginSimulationFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveComponent(Entity, CompLambda);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(CompLambda), EEntityNotificationState::Uninitialized);
						bOperationSucceeded = Entity->GetComponentByType<verse::lambda_test_component>() == nullptr;
						ENTITY_TEST_TRUE(TEXT("Expecting added component to be removed"), bOperationSucceeded);
						ENTITY_TEST_FALSE(TEXT("Expecting component to no longer be in an entity"), CompLambda->IsInEntity());
					});

					It("EndingPlay", [this]()
					{
						CompLambda->OnEndSimulationFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveComponent(Entity, CompLambda);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						FEntityAutomationAccess::NotifyEndSimulation(Entity);
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(CompLambda), EEntityNotificationState::Uninitialized);
						bOperationSucceeded = Entity->GetComponentByType<verse::lambda_test_component>() == nullptr;
						ENTITY_TEST_TRUE(TEXT("Expecting added component to be removed"), bOperationSucceeded);
						ENTITY_TEST_FALSE(TEXT("Expecting component to no longer be in an entity"), CompLambda->IsInEntity());
					});

					It("RemovingFromWorld", [this]()
					{
						CompLambda->OnRemovingFromSceneFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveComponent(Entity, CompLambda);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						FEntityAutomationAccess::NotifyEndSimulation(Entity);
						FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(CompLambda), EEntityNotificationState::Uninitialized);
						bOperationSucceeded = Entity->GetComponentByType<verse::lambda_test_component>() == nullptr;
						ENTITY_TEST_TRUE(TEXT("Expecting added component to be removed"), bOperationSucceeded);
						ENTITY_TEST_FALSE(TEXT("Expecting component to no longer be in an entity"), CompLambda->IsInEntity());
					});

					It("Reentrant RemoveFromParent from notif", [this]()
					{
						// Lambda to unset parent on all entities in the simulation except the specified one.
						auto ApplyToOtherEntitiesFunc = [](verse::entity* ReferenceEntity)
						{
							if (verse::simulation_entity* SimEntity = ASimulationEntity::GetRootSimulationEntity(ReferenceEntity->GetWorldChecked()))
							{
								FForEachEntityHelper::ForEachEntity(SimEntity, [ReferenceEntity](TNotNull<verse::entity*> OtherEntity)
								{
									if (OtherEntity != ReferenceEntity)
									{
										OtherEntity->RemoveFromParent();
									}
									return true;
								}, EEntityIterationFlags::IncludePending);
							}
						};
						constexpr int32 NumEntitiesToCreate = 3;
						TArray<TNotNull<verse::entity*>> AdditionalEntities;
						AdditionalEntities.Reserve(NumEntitiesToCreate);
						CompLambda->OnAddedToSceneFunc = [this, &ApplyToOtherEntitiesFunc, &AdditionalEntities]() //-V1047 - This lambda is cleared before routine exit
						{
							// When added to the scene, let's create a few entities using the same behavior that will
							// unset parent of other entities when removed from the scene. This would create reentrant
							// calls.
							for (int Index = 0; Index < NumEntitiesToCreate; ++Index)
							{
								if (verse::simulation_entity* SimEntity = ASimulationEntity::GetRootSimulationEntity(Entity->GetWorldChecked()))
								{
									verse::entity* OtherEntity = SimEntity->CreateEntityNative();
									AdditionalEntities.Add(OtherEntity);
									verse::lambda_test_component* Component = OtherEntity->CreateComponentNative<verse::lambda_test_component>();
									Component->OnRemovingFromSceneFunc = [OtherEntity, &ApplyToOtherEntitiesFunc]()
									{
										ApplyToOtherEntitiesFunc(OtherEntity);
									};
								}
							}
						};
						CompLambda->OnRemovingFromSceneFunc = [this, &ApplyToOtherEntitiesFunc]() //-V1047 - This lambda is cleared before routine exit
						{
							ApplyToOtherEntitiesFunc(Entity);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
						
						// Clear functors so code analysis won't complain about the lifetime of ApplyToOtherEntitiesFunc and AdditionalEntities
						for (TNotNull<verse::entity*> AdditionalEntity : AdditionalEntities)
						{
							ENTITY_TEST_EQUAL(TEXT("Expecting the entity to be uninitialized"), FEntityAutomationAccess::GetNotificationState(AdditionalEntity), EEntityNotificationState::Uninitialized);
							if (verse::lambda_test_component* Component = AdditionalEntity->GetComponentByType<verse::lambda_test_component>())
							{
								Component->OnRemovingFromSceneFunc = nullptr;
							}
						}

						CompLambda->OnAddedToSceneFunc = nullptr;
						CompLambda->OnRemovingFromSceneFunc = nullptr;
					});

					It("Uninitializing", [this]()
					{
						CompLambda->OnUninitializingFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveComponent(Entity, CompLambda);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						FEntityAutomationAccess::NotifyEndSimulation(Entity);
						FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
						FEntityAutomationAccess::NotifyUninitialize(Entity, World);
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(CompLambda), EEntityNotificationState::Uninitialized);
						bOperationSucceeded = Entity->GetComponentByType<verse::lambda_test_component>() == nullptr;
						ENTITY_TEST_TRUE(TEXT("Expecting added component to be removed"), bOperationSucceeded);
						ENTITY_TEST_FALSE(TEXT("Expecting component to no longer be in an entity"), CompLambda->IsInEntity());
					});
				});

				Describe("ReAdd", [this]()
				{
					BeforeEach([this]
					{
						Comp = FEntityAutomationAccess::CreateComponent<verse::test_component>(Entity);
						check(Comp);
						CompLambda = FEntityAutomationAccess::CreateComponent<verse::lambda_test_component>(Entity);
						check(CompLambda);
					});

					It("Initializing", [this]()
					{
						CompLambda->OnInitializedFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveComponent(Entity, Comp);
							Comp2 = FEntityAutomationAccess::CreateComponent<verse::test_component>(Entity);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be initialized"), FComponentAutomationAccess::GetNotificationState(Comp2), EEntityNotificationState::Initialized);
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Expecting the entity to have at least 2 components"), FEntityAutomationAccess::GetNumEntityComponents(Entity), 2);
					});

					It("AddingToWorld", [this]()
					{
						CompLambda->OnAddedToSceneFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveComponent(Entity, Comp);
							Comp2 = FEntityAutomationAccess::CreateComponent<verse::test_component>(Entity);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be added to world"), FComponentAutomationAccess::GetNotificationState(Comp2), EEntityNotificationState::AddedToScene);
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Expecting the entity to have at least 2 components"), FEntityAutomationAccess::GetNumEntityComponents(Entity), 2);
					});

					It("BeginningPlay", [this]()
					{
						CompLambda->OnBeginSimulationFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveComponent(Entity, Comp);
							Comp2 = FEntityAutomationAccess::CreateComponent<verse::test_component>(Entity);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be began play"), FComponentAutomationAccess::GetNotificationState(Comp2), EEntityNotificationState::BeganSimulation);
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Expecting the entity to have at least 2 components"), FEntityAutomationAccess::GetNumEntityComponents(Entity), 2);
					});

					It("EndingPlay", [this]()
					{
						CompLambda->OnEndSimulationFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveComponent(Entity, Comp);
							Comp2 = FEntityAutomationAccess::CreateComponent<verse::test_component>(Entity);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						FEntityAutomationAccess::NotifyEndSimulation(Entity);
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be added to world"), FComponentAutomationAccess::GetNotificationState(Comp2), EEntityNotificationState::AddedToScene);
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Expecting the entity to have at least 2 components"), FEntityAutomationAccess::GetNumEntityComponents(Entity), 2);
					});

					It("RemovingFromWorld", [this]()
					{
						CompLambda->OnRemovingFromSceneFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveComponent(Entity, Comp);
							Comp2 = FEntityAutomationAccess::CreateComponent<verse::test_component>(Entity);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						FEntityAutomationAccess::NotifyEndSimulation(Entity);
						FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be initialized"), FComponentAutomationAccess::GetNotificationState(Comp2), EEntityNotificationState::Initialized);
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Expecting the entity to have at least 2 components"), FEntityAutomationAccess::GetNumEntityComponents(Entity), 2);
					});

					It("Uninitializing", [this]()
					{
						CompLambda->OnUninitializingFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveComponent(Entity, Comp);
							Comp2 = FEntityAutomationAccess::CreateComponent<verse::test_component>(Entity);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						FEntityAutomationAccess::NotifyEndSimulation(Entity);
						FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
						FEntityAutomationAccess::NotifyUninitialize(Entity, World);
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be created"), FComponentAutomationAccess::GetNotificationState(Comp2), EEntityNotificationState::Created);
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Expecting the entity to have at least 2 components"), FEntityAutomationAccess::GetNumEntityComponents(Entity), 2);
					});
				});

				Describe("ReRemove", [this]()
				{
					BeforeEach([this]
					{
						Comp = FEntityAutomationAccess::CreateComponent<verse::test_component>(Entity);
						check(Comp);
						CompLambda = FEntityAutomationAccess::CreateComponent<verse::lambda_test_component>(Entity);
						check(CompLambda);
					});

					It("Initializing", [this]()
					{
						CompLambda->OnInitializedFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveComponent(Entity, Comp);
							Comp2 = FEntityAutomationAccess::CreateComponent<verse::test_component>(Entity);
							bOperationSucceeded2 = FEntityAutomationAccess::RemoveComponent(Entity, Comp2);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded2);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be initialized"), FComponentAutomationAccess::GetNotificationState(Comp2), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Expecting the entity to have at least 1 component"), FEntityAutomationAccess::GetNumEntityComponents(Entity), 1);
					});

					It("AddingToWorld", [this]()
					{
						CompLambda->OnAddedToSceneFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveComponent(Entity, Comp);
							Comp2 = FEntityAutomationAccess::CreateComponent<verse::test_component>(Entity);
							bOperationSucceeded2 = FEntityAutomationAccess::RemoveComponent(Entity, Comp2);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded2);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be initialized"), FComponentAutomationAccess::GetNotificationState(Comp2), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Expecting the entity to have at least 1 component"), FEntityAutomationAccess::GetNumEntityComponents(Entity), 1);
					});

					It("BeginningPlay", [this]()
					{
						CompLambda->OnBeginSimulationFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveComponent(Entity, Comp);
							Comp2 = FEntityAutomationAccess::CreateComponent<verse::test_component>(Entity);
							bOperationSucceeded2 = FEntityAutomationAccess::RemoveComponent(Entity, Comp2);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded2);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be initialized"), FComponentAutomationAccess::GetNotificationState(Comp2), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Expecting the entity to have at least 1 component"), FEntityAutomationAccess::GetNumEntityComponents(Entity), 1);
					});

					It("EndingPlay", [this]()
					{
						CompLambda->OnEndSimulationFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveComponent(Entity, Comp);
							Comp2 = FEntityAutomationAccess::CreateComponent<verse::test_component>(Entity);
							bOperationSucceeded2 = FEntityAutomationAccess::RemoveComponent(Entity, Comp2);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						FEntityAutomationAccess::NotifyEndSimulation(Entity);
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded2);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be initialized"), FComponentAutomationAccess::GetNotificationState(Comp2), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Expecting the entity to have at least 1 component"), FEntityAutomationAccess::GetNumEntityComponents(Entity), 1);
					});

					It("RemovingFromWorld", [this]()
					{
						CompLambda->OnRemovingFromSceneFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveComponent(Entity, Comp);
							Comp2 = FEntityAutomationAccess::CreateComponent<verse::test_component>(Entity);
							bOperationSucceeded2 = FEntityAutomationAccess::RemoveComponent(Entity, Comp2);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						FEntityAutomationAccess::NotifyEndSimulation(Entity);
						FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded2);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be initialized"), FComponentAutomationAccess::GetNotificationState(Comp2), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Expecting the entity to have at least 1 component"), FEntityAutomationAccess::GetNumEntityComponents(Entity), 1);
					});

					It("Uninitializing", [this]()
					{
						CompLambda->OnUninitializingFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveComponent(Entity, Comp);
							Comp2 = FEntityAutomationAccess::CreateComponent<verse::test_component>(Entity);
							bOperationSucceeded2 = FEntityAutomationAccess::RemoveComponent(Entity, Comp2);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						FEntityAutomationAccess::NotifyEndSimulation(Entity);
						FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
						FEntityAutomationAccess::NotifyUninitialize(Entity, World);
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded2);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be created"), FComponentAutomationAccess::GetNotificationState(Comp2), EEntityNotificationState::Created);
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Expecting the entity to have at least 1 component"), FEntityAutomationAccess::GetNumEntityComponents(Entity), 1);
					});
				});

			});

			Describe("DuringNotification_AlreadyNotified", [this]()
			{
				Describe("ComponentOnSibling", [this]()
				{
					BeforeEach([this]
					{
						Comp = FEntityAutomationAccess::CreateComponent<verse::test_component>(Entity);
						check(Comp);
						CompLambda = FEntityAutomationAccess::ConstructComponent<verse::lambda_test_component>(Entity);
						check(CompLambda);
					});

					It("Initializing", [this]()
					{
						CompLambda->OnInitializedFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveComponent(Entity, Comp);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						Entity->AddComponentsNative({CompLambda});
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Expecting the entity to have at least 1 component"), FEntityAutomationAccess::GetNumEntityComponents(Entity), 1);
					});

					It("AddingToWorld", [this]()
					{
						CompLambda->OnAddedToSceneFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveComponent(Entity, Comp);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						Entity->AddComponentsNative({CompLambda});
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Expecting the entity to have at least 1 component"), FEntityAutomationAccess::GetNumEntityComponents(Entity), 1);
					});

					It("BeginningPlay", [this]()
					{
						CompLambda->OnBeginSimulationFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveComponent(Entity, Comp);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						Entity->AddComponentsNative({CompLambda});
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Expecting the entity to have at least 1 component"), FEntityAutomationAccess::GetNumEntityComponents(Entity), 1);
					});

					It("EndingPlay", [this]()
					{
						CompLambda->OnEndSimulationFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveComponent(Entity, Comp);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						Entity->AddComponentsNative({CompLambda});
						CompLambda->RemoveFromEntity();
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Expecting the entity to not have any component"), FEntityAutomationAccess::GetNumEntityComponents(Entity), 0);
					});

					It("RemovingFromWorld", [this]()
					{
						CompLambda->OnRemovingFromSceneFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveComponent(Entity, Comp);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						Entity->AddComponentsNative({CompLambda});
						CompLambda->RemoveFromEntity();
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Expecting the entity to not have any component"), FEntityAutomationAccess::GetNumEntityComponents(Entity), 0);
					});

					It("Uninitializing", [this]()
					{
						CompLambda->OnUninitializingFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveComponent(Entity, Comp);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						Entity->AddComponentsNative({CompLambda});
						CompLambda->RemoveFromEntity();
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Expecting the entity to not have any component"), FEntityAutomationAccess::GetNumEntityComponents(Entity), 0);
					});
				});

				Describe("ComponentOnSelf", [this]()
				{
					BeforeEach([this]
					{
						CompLambda = FEntityAutomationAccess::ConstructComponent<verse::lambda_test_component>(Entity);
						check(CompLambda);
					});

					It("Initializing", [this]()
					{
						CompLambda->OnInitializedFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveComponent(Entity, CompLambda);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						Entity->AddComponentsNative({CompLambda});
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(CompLambda), EEntityNotificationState::Uninitialized);
						bOperationSucceeded = Entity->GetComponentByType<verse::lambda_test_component>() == nullptr;
						ENTITY_TEST_TRUE(TEXT("Expecting added component to be removed"), bOperationSucceeded);
					});

					It("AddingToWorld", [this]()
					{
						CompLambda->OnAddedToSceneFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveComponent(Entity, CompLambda);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						Entity->AddComponentsNative({CompLambda});
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(CompLambda), EEntityNotificationState::Uninitialized);
						bOperationSucceeded = Entity->GetComponentByType<verse::lambda_test_component>() == nullptr;
						ENTITY_TEST_TRUE(TEXT("Expecting added component to be removed"), bOperationSucceeded);
					});

					It("BeginningPlay", [this]()
					{
						CompLambda->OnBeginSimulationFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveComponent(Entity, CompLambda);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						Entity->AddComponentsNative({CompLambda});
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(CompLambda), EEntityNotificationState::Uninitialized);
						bOperationSucceeded = Entity->GetComponentByType<verse::lambda_test_component>() == nullptr;
						ENTITY_TEST_TRUE(TEXT("Expecting added component to be removed"), bOperationSucceeded);
					});

					It("EndingPlay", [this]()
					{
						CompLambda->OnEndSimulationFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveComponent(Entity, CompLambda);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						Entity->AddComponentsNative({CompLambda});
						CompLambda->RemoveFromEntity();
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(CompLambda), EEntityNotificationState::Uninitialized);
						bOperationSucceeded = Entity->GetComponentByType<verse::lambda_test_component>() == nullptr;
						ENTITY_TEST_TRUE(TEXT("Expecting added component to be removed"), bOperationSucceeded);
					});

					It("RemovingFromWorld", [this]()
					{
						CompLambda->OnRemovingFromSceneFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveComponent(Entity, CompLambda);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						Entity->AddComponentsNative({CompLambda});
						CompLambda->RemoveFromEntity();
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(CompLambda), EEntityNotificationState::Uninitialized);
						bOperationSucceeded = Entity->GetComponentByType<verse::lambda_test_component>() == nullptr;
						ENTITY_TEST_TRUE(TEXT("Expecting added component to be removed"), bOperationSucceeded);
					});

					It("Reentrant RemoveFromParent from notif", [this]()
					{
						// Lambda to unset parent on all entities in the simulation except the specified one.
						auto ApplyToOtherEntitiesFunc = [](verse::entity* ReferenceEntity)
						{
							if (verse::simulation_entity* SimEntity = ASimulationEntity::GetRootSimulationEntity(ReferenceEntity->GetWorldChecked()))
							{
								FForEachEntityHelper::ForEachEntity(SimEntity, [ReferenceEntity](TNotNull<verse::entity*> OtherEntity)
								{
									if (OtherEntity != ReferenceEntity)
									{
										OtherEntity->RemoveFromParent();
									}
									return true;
								}, EEntityIterationFlags::IncludePending);
							}
						};
						constexpr int32 NumEntitiesToCreate = 3;
						TArray<TNotNull<verse::entity*>> AdditionalEntities;
						AdditionalEntities.Reserve(NumEntitiesToCreate);
						CompLambda->OnAddedToSceneFunc = [this, &ApplyToOtherEntitiesFunc, &AdditionalEntities]() //-V1047 - This lambda is cleared before routine exit
						{
							// When added to the scene, let's create a few entities using the same behavior that will
							// unset parent of other entities when removed from the scene. This would create reentrant
							// calls.
							for (int Index = 0; Index < NumEntitiesToCreate; ++Index)
							{
								if (verse::simulation_entity* SimEntity = ASimulationEntity::GetRootSimulationEntity(Entity->GetWorldChecked()))
								{
									verse::entity* OtherEntity = SimEntity->CreateEntityNative();
									AdditionalEntities.Add(OtherEntity);
									verse::lambda_test_component* Component = OtherEntity->CreateComponentNative<verse::lambda_test_component>();
									Component->OnRemovingFromSceneFunc = [OtherEntity, &ApplyToOtherEntitiesFunc]()
									{
										ApplyToOtherEntitiesFunc(OtherEntity);
									};
								}
							}
						};
						CompLambda->OnRemovingFromSceneFunc = [this, &ApplyToOtherEntitiesFunc]() //-V1047 - This lambda is cleared before routine exit
						{
							ApplyToOtherEntitiesFunc(Entity);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						Entity->AddComponentsNative({CompLambda});
						CompLambda->RemoveFromEntity();
						
						// Clear functors so code analysis won't complain about the lifetime of ApplyToOtherEntitiesFunc and AdditionalEntities
						for (TNotNull<verse::entity*> AdditionalEntity : AdditionalEntities)
						{
							ENTITY_TEST_EQUAL(TEXT("Expecting the entity to be uninitialized"), FEntityAutomationAccess::GetNotificationState(AdditionalEntity), EEntityNotificationState::Uninitialized);
							if (verse::lambda_test_component* Component = AdditionalEntity->GetComponentByType<verse::lambda_test_component>())
							{
								Component->OnRemovingFromSceneFunc = nullptr;
							}
						}

						CompLambda->OnAddedToSceneFunc = nullptr;
						CompLambda->OnRemovingFromSceneFunc = nullptr;
					});

					It("Uninitializing", [this]()
					{
						CompLambda->OnUninitializingFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveComponent(Entity, CompLambda);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						Entity->AddComponentsNative({CompLambda});
						CompLambda->RemoveFromEntity();
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(CompLambda), EEntityNotificationState::Uninitialized);
						bOperationSucceeded = Entity->GetComponentByType<verse::lambda_test_component>() == nullptr;
						ENTITY_TEST_TRUE(TEXT("Expecting added component to be removed"), bOperationSucceeded);
					});
				});

				Describe("ReAdd", [this]()
				{
					BeforeEach([this]
					{
						Comp = FEntityAutomationAccess::CreateComponent<verse::test_component>(Entity);
						check(Comp);
						CompLambda = FEntityAutomationAccess::ConstructComponent<verse::lambda_test_component>(Entity);
						check(CompLambda);
					});

					It("Initializing", [this]()
					{
						CompLambda->OnInitializedFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveComponent(Entity, Comp);
							Comp2 = FEntityAutomationAccess::CreateComponent<verse::test_component>(Entity);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						Entity->AddComponentsNative({CompLambda});
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be initialized"), FComponentAutomationAccess::GetNotificationState(Comp2), EEntityNotificationState::Initialized);
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Expecting the entity to have at least 2 components"), FEntityAutomationAccess::GetNumEntityComponents(Entity), 2);
					});

					It("AddingToWorld", [this]()
					{
						CompLambda->OnAddedToSceneFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveComponent(Entity, Comp);
							Comp2 = FEntityAutomationAccess::CreateComponent<verse::test_component>(Entity);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						Entity->AddComponentsNative({CompLambda});
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be added to world"), FComponentAutomationAccess::GetNotificationState(Comp2), EEntityNotificationState::AddedToScene);
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Expecting the entity to have at least 2 components"), FEntityAutomationAccess::GetNumEntityComponents(Entity), 2);
					});

					It("BeginningPlay", [this]()
					{
						CompLambda->OnBeginSimulationFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveComponent(Entity, Comp);
							Comp2 = FEntityAutomationAccess::CreateComponent<verse::test_component>(Entity);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						Entity->AddComponentsNative({CompLambda});
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be began play"), FComponentAutomationAccess::GetNotificationState(Comp2), EEntityNotificationState::BeganSimulation);
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Expecting the entity to have at least 2 components"), FEntityAutomationAccess::GetNumEntityComponents(Entity), 2);
					});

					It("EndingPlay", [this]()
					{
						CompLambda->OnEndSimulationFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveComponent(Entity, Comp);
							Comp2 = FEntityAutomationAccess::CreateComponent<verse::test_component>(Entity);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						Entity->AddComponentsNative({CompLambda});
						CompLambda->RemoveFromEntity();
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be added to world"), FComponentAutomationAccess::GetNotificationState(Comp2), EEntityNotificationState::BeganSimulation);
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Expecting the entity to have one component"), FEntityAutomationAccess::GetNumEntityComponents(Entity), 1);
					});

					It("RemovingFromWorld", [this]()
					{
						CompLambda->OnRemovingFromSceneFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveComponent(Entity, Comp);
							Comp2 = FEntityAutomationAccess::CreateComponent<verse::test_component>(Entity);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						Entity->AddComponentsNative({CompLambda});
						CompLambda->RemoveFromEntity();
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be initialized"), FComponentAutomationAccess::GetNotificationState(Comp2), EEntityNotificationState::AddedToScene);
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Expecting the entity to have one component"), FEntityAutomationAccess::GetNumEntityComponents(Entity), 1);
					});

					It("Uninitializing", [this]()
					{
						CompLambda->OnUninitializingFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveComponent(Entity, Comp);
							Comp2 = FEntityAutomationAccess::CreateComponent<verse::test_component>(Entity);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						Entity->AddComponentsNative({CompLambda});
						CompLambda->RemoveFromEntity();
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be created"), FComponentAutomationAccess::GetNotificationState(Comp2), EEntityNotificationState::Initialized);
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Expecting the entity to have one component"), FEntityAutomationAccess::GetNumEntityComponents(Entity), 1);
					});
				});

				Describe("ReRemove", [this]()
				{
					BeforeEach([this]
					{
						Comp = FEntityAutomationAccess::CreateComponent<verse::test_component>(Entity);
						check(Comp);
						CompLambda = FEntityAutomationAccess::ConstructComponent<verse::lambda_test_component>(Entity);
						check(CompLambda);
					});

					It("Initializing", [this]()
					{
						CompLambda->OnInitializedFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveComponent(Entity, Comp);
							Comp2 = FEntityAutomationAccess::CreateComponent<verse::test_component>(Entity);
							bOperationSucceeded2 = FEntityAutomationAccess::RemoveComponent(Entity, Comp2);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						Entity->AddComponentsNative({CompLambda});
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded2);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be initialized"), FComponentAutomationAccess::GetNotificationState(Comp2), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Expecting the entity to have at least 1 component"), FEntityAutomationAccess::GetNumEntityComponents(Entity), 1);
					});

					It("AddingToWorld", [this]()
					{
						CompLambda->OnAddedToSceneFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveComponent(Entity, Comp);
							Comp2 = FEntityAutomationAccess::CreateComponent<verse::test_component>(Entity);
							bOperationSucceeded2 = FEntityAutomationAccess::RemoveComponent(Entity, Comp2);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						Entity->AddComponentsNative({CompLambda});
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded2);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be initialized"), FComponentAutomationAccess::GetNotificationState(Comp2), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Expecting the entity to have at least 1 component"), FEntityAutomationAccess::GetNumEntityComponents(Entity), 1);
					});

					It("BeginningPlay", [this]()
					{
						CompLambda->OnBeginSimulationFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveComponent(Entity, Comp);
							Comp2 = FEntityAutomationAccess::CreateComponent<verse::test_component>(Entity);
							bOperationSucceeded2 = FEntityAutomationAccess::RemoveComponent(Entity, Comp2);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						Entity->AddComponentsNative({CompLambda});
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded2);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be initialized"), FComponentAutomationAccess::GetNotificationState(Comp2), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Expecting the entity to have at least 1 component"), FEntityAutomationAccess::GetNumEntityComponents(Entity), 1);
					});

					It("EndingPlay", [this]()
					{
						CompLambda->OnEndSimulationFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveComponent(Entity, Comp);
							Comp2 = FEntityAutomationAccess::CreateComponent<verse::test_component>(Entity);
							bOperationSucceeded2 = FEntityAutomationAccess::RemoveComponent(Entity, Comp2);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						FEntityAutomationAccess::NotifyBeginSimulation(Entity);
						Entity->AddComponentsNative({CompLambda});
						CompLambda->RemoveFromEntity();
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded2);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be initialized"), FComponentAutomationAccess::GetNotificationState(Comp2), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Expecting the entity to not have any component"), FEntityAutomationAccess::GetNumEntityComponents(Entity), 0);
					});

					It("RemovingFromWorld", [this]()
					{
						CompLambda->OnRemovingFromSceneFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveComponent(Entity, Comp);
							Comp2 = FEntityAutomationAccess::CreateComponent<verse::test_component>(Entity);
							bOperationSucceeded2 = FEntityAutomationAccess::RemoveComponent(Entity, Comp2);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
						Entity->AddComponentsNative({CompLambda});
						CompLambda->RemoveFromEntity();
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded2);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be initialized"), FComponentAutomationAccess::GetNotificationState(Comp2), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Expecting the entity to not have any component"), FEntityAutomationAccess::GetNumEntityComponents(Entity), 0);
					});

					It("Uninitializing", [this]()
					{
						CompLambda->OnUninitializingFunc = [this]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveComponent(Entity, Comp);
							Comp2 = FEntityAutomationAccess::CreateComponent<verse::test_component>(Entity);
							bOperationSucceeded2 = FEntityAutomationAccess::RemoveComponent(Entity, Comp2);
						};
						FEntityAutomationAccess::NotifyInitialize(Entity, World);
						Entity->AddComponentsNative({CompLambda});
						CompLambda->RemoveFromEntity();
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_TRUE(TEXT("Expecting the a component to be removed successfully"), bOperationSucceeded2);
						ENTITY_TEST_EQUAL(TEXT("Expecting the component to be created"), FComponentAutomationAccess::GetNotificationState(Comp2), EEntityNotificationState::Uninitialized);
						ENTITY_TEST_LARGER_THAN_OR_EQUAL(TEXT("Expecting the entity to not have any component"), FEntityAutomationAccess::GetNumEntityComponents(Entity), 0);
					});
				});
			});

		});

		Describe("OneComponentOfAType", [this]()
		{
			Describe("CreateComponentOfTheSameType", [this]()
			{
				BeforeEach([this]
				{
					Comp = FEntityAutomationAccess::CreateComponent<verse::test_component>(Entity);
					check(Comp);
				});

				It("AddSecondSameType", [this]()
				{
					Comp2 = FEntityAutomationAccess::CreateComponent<verse::test_component>(Entity);
					ENTITY_TEST_NULL(TEXT("Expecting the component to be null as there is already one"), Comp2);
				});

				It("AddSecondDerivedType", [this]()
				{
					Comp2 = FEntityAutomationAccess::CreateComponent<verse::derived_test_component>(Entity);
					ENTITY_TEST_NULL(TEXT("Expecting the component to be null as there is already one"), Comp2);
				});
			});

			Describe("CreateComponentOfTheSameType (Pending)", [this]()
			{
				BeforeEach([this]
				{
					CompLambda = FEntityAutomationAccess::ConstructComponent<verse::lambda_test_component>(Entity);
					check(CompLambda);
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
				});

				It("Queue two components of the same type", [this]()
				{
					CompLambda->OnInitializedFunc = [&]()
						{
							Comp = FEntityAutomationAccess::CreateComponent<verse::test_component>(Entity);
							Comp2 = FEntityAutomationAccess::CreateComponent<verse::test_component>(Entity);
						};
					Entity->AddComponentsNative({CompLambda});
						
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the first component to be added"), Comp);
					ENTITY_TEST_NULL(TEXT("Expecting the component to be null as there is already one"), Comp2);
				});

				It("Queue two components of the same type with a pending remove in between", [this]()
				{
					CompLambda->OnInitializedFunc = [&]()
						{
							Comp = FEntityAutomationAccess::CreateComponent<verse::test_component>(Entity);
							bOperationSucceeded = FEntityAutomationAccess::RemoveComponent(Entity, Comp);
							Comp2 = FEntityAutomationAccess::CreateComponent<verse::test_component>(Entity);
						};
					Entity->AddComponentsNative({CompLambda});
					
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the first component to be added"), Comp);
					ENTITY_TEST_TRUE(TEXT("Expected the first component to be removed again"), bOperationSucceeded);
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the second component to be added"), Comp2);
				});

				It("Add one component, then queue its removal and another component of the same type", [this]()
				{
					Comp = FEntityAutomationAccess::CreateComponent<verse::test_component>(Entity);
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the first component to be added"), Comp);
					
					CompLambda->OnInitializedFunc = [&]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveComponent(Entity, Comp);
							Comp2 = FEntityAutomationAccess::CreateComponent<verse::test_component>(Entity);
						};
					Entity->AddComponentsNative({CompLambda});
					CompLambda->OnInitializedFunc = {};
					
					ENTITY_TEST_TRUE(TEXT("Expected the first component to be removed again"), bOperationSucceeded);
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the second component to be added"), Comp2);
				});

				It("Add one component, then queue its removal and two components of the same type", [this]()
				{
					Comp = FEntityAutomationAccess::CreateComponent<verse::test_component>(Entity);
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the first component to be added"), Comp);
						
					CompLambda->OnInitializedFunc = [&]()
						{
							bOperationSucceeded = FEntityAutomationAccess::RemoveComponent(Entity, Comp);
							Comp2 = FEntityAutomationAccess::CreateComponent<verse::test_component>(Entity);
							Comp3 = FEntityAutomationAccess::CreateComponent<verse::test_component>(Entity);
						};
					Entity->AddComponentsNative({CompLambda});
					
					ENTITY_TEST_TRUE(TEXT("Expected the first component to be removed again"), bOperationSucceeded);
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the second component to be added"), Comp2);
					ENTITY_TEST_NULL(TEXT("Expecting the third component to be null as there is already one"), Comp3);
				});
			});

			Describe("GetComponentOfTheSameType", [this]()
			{
				BeforeEach([this]
				{
					Comp = FEntityAutomationAccess::CreateComponent<verse::derived_test_component>(Entity);
					check(Comp);
				});

				It("GetBaseComponentType", [this]()
				{
					Comp2 = CastChecked<verse::test_component>(Entity->GetComponentByType(verse::test_component::StaticClass()), ECastCheckedType::NullAllowed);
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the component to not be null"), Comp2);
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the component to be right type"), Cast<verse::derived_test_component>(Comp2));
				});

				It("GetRightComponentType", [this]()
				{
					Comp2 = CastChecked<verse::test_component>(Entity->GetComponentByType(verse::derived_test_component::StaticClass()), ECastCheckedType::NullAllowed);
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the component to not be null"), Comp2);
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the component to be right type"), Cast<verse::derived_test_component>(Comp2));
				});

				It("GetSecondComponentType", [this]()
				{
					Comp2 = CastChecked<verse::test_component>(Entity->GetComponentByType(verse::second_derived_test_component::StaticClass()), ECastCheckedType::NullAllowed);
					ENTITY_TEST_NULL(TEXT("Expecting the component to be null as as it is not the right type"), Comp2);
				});
			});

			Describe("GetOrCreateComponentOfTheSameType", [this]()
			{
				BeforeEach([this]
				{
					Comp = FEntityAutomationAccess::CreateComponent<verse::derived_test_component>(Entity);
					check(Comp);
				});

				It("GetBaseComponentType", [this]()
				{
					Comp2 = CastChecked<verse::test_component>(Entity->GetOrCreateComponentByType(verse::test_component::StaticClass()), ECastCheckedType::NullAllowed);
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the component to not be null"), Comp2);
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the component to be right type"), Cast<verse::derived_test_component>(Comp2));
				});

				It("GetRightComponentType", [this]()
				{
					Comp2 = CastChecked<verse::test_component>(Entity->GetOrCreateComponentByType(verse::derived_test_component::StaticClass()), ECastCheckedType::NullAllowed);
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the component to not be null"), Comp2);
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the component to be right type"), Cast<verse::derived_test_component>(Comp2));
				});

				It("GetSecondComponentType", [this]()
				{
					Comp2 = CastChecked<verse::test_component>(Entity->GetOrCreateComponentByType(verse::second_derived_test_component::StaticClass()), ECastCheckedType::NullAllowed);
					ENTITY_TEST_NULL(TEXT("Expecting the component to be null as as it is not the right type"), Comp2);
				});
			});

		});

		Describe("DependentComponent", [this]()
		{
			BeforeEach([this]
			{
				CompLambda = FEntityAutomationAccess::CreateComponent<verse::lambda_test_component>(Entity);
				check(CompLambda);
			});

			Describe("Initializing", [this]()
			{
				It("NotExisting", [this]()
				{
					CompLambda->OnInitializedFunc = [this]()
					{
						verse::component* DepComp = Entity->GetComponentByType<verse::test_component>();
						ENTITY_TEST_NULL(TEXT("Expecting the dependant component to be nullptr"), DepComp);
					};

					FEntityAutomationAccess::NotifyInitialize(Entity, World);
				});

				It("Create", [this]()
				{
					CompLambda->OnInitializedFunc = [this]()
					{
						verse::component* DepComp = Entity->CreateComponentNative<verse::test_component>();
						ENTITY_TEST_NOT_NULL(TEXT("Expecting the dependant component to not be nullptr"), DepComp);
						ENTITY_TEST_EQUAL(TEXT("Expecting the dependant component to be initialized"), FComponentAutomationAccess::GetNotificationState(DepComp), EEntityNotificationState::Initialized);
					};

					FEntityAutomationAccess::NotifyInitialize(Entity, World);
				});

				It("Existing", [this]()
				{
					Comp = FEntityAutomationAccess::CreateComponent<verse::test_component>(Entity);
					check(Comp);

					CompLambda->OnInitializedFunc = [this]()
					{
						verse::component* DepComp = Entity->GetComponentByType<verse::test_component>();
						ENTITY_TEST_NOT_NULL(TEXT("Expecting the dependant component to not be nullptr"), DepComp);
						ENTITY_TEST_EQUAL(TEXT("Expecting the dependant component to still be in the created state"), FComponentAutomationAccess::GetNotificationState(DepComp), EEntityNotificationState::Created);
					};

					FEntityAutomationAccess::NotifyInitialize(Entity, World);
				});
			});

			Describe("AddingToScene", [this]()
			{
				It("NotExisting", [this]()
				{
					CompLambda->OnAddedToSceneFunc = [this]()
					{
						verse::component* DepComp = Entity->GetComponentByType<verse::test_component>();
						ENTITY_TEST_NULL(TEXT("Expecting the dependant component to be nullptr"), DepComp);
					};

					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
				});

				It("Create", [this]()
				{
					CompLambda->OnAddedToSceneFunc = [this]()
					{
						verse::component* DepComp = Entity->CreateComponentNative<verse::test_component>();
						ENTITY_TEST_NOT_NULL(TEXT("Expecting the dependant component to not be nullptr"), DepComp);
						ENTITY_TEST_EQUAL(TEXT("Expecting the dependant component to be initialized"), FComponentAutomationAccess::GetNotificationState(DepComp), EEntityNotificationState::AddedToScene);
					};

					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
				});

				It("Existing", [this]()
				{
					Comp = FEntityAutomationAccess::CreateComponent<verse::test_component>(Entity);
					check(Comp);

					CompLambda->OnAddedToSceneFunc = [this]()
					{
						verse::component* DepComp = Entity->GetComponentByType<verse::test_component>();
						ENTITY_TEST_NOT_NULL(TEXT("Expecting the dependant component to not be nullptr"), DepComp);
						ENTITY_TEST_EQUAL(TEXT("Component state should not change as a result of calling GetComponentByType"), FComponentAutomationAccess::GetNotificationState(DepComp), EEntityNotificationState::Initialized);
					};

					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
				});
			});

			Describe("BeginningSimulation", [this]()
			{
				It("NotExisting", [this]()
				{
					CompLambda->OnBeginSimulationFunc = [this]()
					{
						verse::component* DepComp = Entity->GetComponentByType<verse::test_component>();
						ENTITY_TEST_NULL(TEXT("Expecting the dependant component to be nullptr"), DepComp);
					};

					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity);
				});

				It("Create", [this]()
				{
					CompLambda->OnBeginSimulationFunc = [this]()
					{
						verse::component* DepComp = Entity->CreateComponentNative<verse::test_component>();
						ENTITY_TEST_NOT_NULL(TEXT("Expecting the dependant component to not be nullptr"), DepComp);
						ENTITY_TEST_EQUAL(TEXT("Expecting the dependant component to be initialized"), FComponentAutomationAccess::GetNotificationState(DepComp), EEntityNotificationState::BeganSimulation);
					};

					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity);
				});

				It("Existing", [this]()
				{
					Comp = FEntityAutomationAccess::CreateComponent<verse::test_component>(Entity);
					check(Comp);

					CompLambda->OnBeginSimulationFunc = [this]()
					{
						verse::component* DepComp = Entity->GetComponentByType<verse::test_component>();
						ENTITY_TEST_NOT_NULL(TEXT("Expecting the dependant component to not be nullptr"), DepComp);
						ENTITY_TEST_EQUAL(TEXT("Component state should not change as a result of calling GetComponentByType"), FComponentAutomationAccess::GetNotificationState(DepComp), EEntityNotificationState::AddedToScene);
					};

					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity);
				});
			});
		});

		Describe("GetComponentDuringLifetimeMethods", [this]()
		{
			It("OnInitializedWithSimulatingEntity", [this]()
			{
				verse::lambda_test_component* FirstComp = NewObject<verse::lambda_test_component>(Entity);
				verse::component* SecondComp = NewObject<verse::test_component>(Entity);

				FirstComp->OnInitializedFunc = [this, SecondComp = SecondComp]()
				{
					verse::component* DepComp = Entity->GetComponentByType<verse::test_component>();
					ENTITY_TEST_EQUAL(TEXT("Expecting the dependant component to be the one added by the user"), DepComp, SecondComp);
					ENTITY_TEST_EQUAL(TEXT("Component state should not change as a result of calling GetComponentByType"), FComponentAutomationAccess::GetNotificationState(DepComp), EEntityNotificationState::Created);
				};

				FEntityAutomationAccess::NotifyInitialize(Entity, World);
				FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
				FEntityAutomationAccess::NotifyBeginSimulation(Entity);

				// Add both components at once. We need to ensure that initialization happens in the order we expect.
				Entity->AddComponentsNative({ FirstComp, SecondComp });

				ENTITY_TEST_EQUAL(TEXT("Expecting the dependant component to be simulating"), FComponentAutomationAccess::GetNotificationState(FirstComp), EEntityNotificationState::BeganSimulation);
				ENTITY_TEST_EQUAL(TEXT("Expecting the dependant component to be simulating"), FComponentAutomationAccess::GetNotificationState(SecondComp), EEntityNotificationState::BeganSimulation);
			});

			It("DependencyInjectionDuringOnAddedToSceneWithSimulatingEntity", [this]()
			{
				verse::lambda_test_component* FirstComp = NewObject<verse::lambda_test_component>(Entity);
				verse::component* SecondComp = NewObject<verse::test_component>(Entity);

				FirstComp->OnAddedToSceneFunc = [this, SecondComp = SecondComp]()
				{
					verse::component* DepComp = Entity->GetComponentByType<verse::test_component>();
					ENTITY_TEST_EQUAL(TEXT("Expecting the dependant component to be the one added by the user"), DepComp, SecondComp);
					ENTITY_TEST_EQUAL(TEXT("Component state should not change as a result of calling GetComponentByType"), FComponentAutomationAccess::GetNotificationState(DepComp), EEntityNotificationState::Initialized);
				};

				FEntityAutomationAccess::NotifyInitialize(Entity, World);
				FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
				FEntityAutomationAccess::NotifyBeginSimulation(Entity);

				// Add both components at once. We need to ensure that initialization happens in the order we expect.
				Entity->AddComponentsNative({ FirstComp, SecondComp });

				ENTITY_TEST_EQUAL(TEXT("Expecting the dependant component to be simulating"), FComponentAutomationAccess::GetNotificationState(FirstComp), EEntityNotificationState::BeganSimulation);
				ENTITY_TEST_EQUAL(TEXT("Expecting the dependant component to be simulating"), FComponentAutomationAccess::GetNotificationState(SecondComp), EEntityNotificationState::BeganSimulation);
			});

			It("DependencyInjectionDuringOnBeginSimulationWithSimulatingEntity", [this]()
			{
				verse::lambda_test_component* FirstComp = NewObject<verse::lambda_test_component>(Entity);
				verse::component* SecondComp = NewObject<verse::test_component>(Entity);

				FirstComp->OnBeginSimulationFunc = [this, SecondComp = SecondComp]()
				{
					verse::component* DepComp = Entity->GetComponentByType<verse::test_component>();
					ENTITY_TEST_EQUAL(TEXT("Expecting the dependant component to be the one added by the user"), DepComp, SecondComp);
					ENTITY_TEST_EQUAL(TEXT("Component state should not change as a result of calling GetComponentByType"), FComponentAutomationAccess::GetNotificationState(DepComp), EEntityNotificationState::AddedToScene);
				};

				FEntityAutomationAccess::NotifyInitialize(Entity, World);
				FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
				FEntityAutomationAccess::NotifyBeginSimulation(Entity);

				// Add both components at once. We need to ensure that initialization happens in the order we expect.
				Entity->AddComponentsNative({ FirstComp, SecondComp });

				ENTITY_TEST_EQUAL(TEXT("Expecting the dependant component to be simulating"), FComponentAutomationAccess::GetNotificationState(FirstComp), EEntityNotificationState::BeganSimulation);
				ENTITY_TEST_EQUAL(TEXT("Expecting the dependant component to be simulating"), FComponentAutomationAccess::GetNotificationState(SecondComp), EEntityNotificationState::BeganSimulation);
			});
		});

		Describe("AddComponentsAdvanced", [this]()
		{
			It("DependencyInjectionDuringOnInitializedWithSimulatingEntity", [this]()
			{
				verse::lambda_test_component* FirstComp = NewObject<verse::lambda_test_component>(Entity);
				verse::component* SecondComp = NewObject<verse::test_component>(Entity);

				FirstComp->OnInitializedFunc = [this, SecondComp = SecondComp]()
				{
					Entity->AddComponentsNative({ SecondComp });
					ENTITY_TEST_EQUAL(TEXT("Expecting the dependant component to be initialized"), FComponentAutomationAccess::GetNotificationState(SecondComp), EEntityNotificationState::Initialized);
				};

				FEntityAutomationAccess::NotifyInitialize(Entity, World);
				FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
				FEntityAutomationAccess::NotifyBeginSimulation(Entity);

				// Add both components at once. We need to ensure that initialization happens in the order we expect.
				Entity->AddComponentsNative({ FirstComp });

				ENTITY_TEST_EQUAL(TEXT("Expecting the dependant component to be simulating"), FComponentAutomationAccess::GetNotificationState(FirstComp), EEntityNotificationState::BeganSimulation);
				ENTITY_TEST_EQUAL(TEXT("Expecting the dependant component to be simulating"), FComponentAutomationAccess::GetNotificationState(SecondComp), EEntityNotificationState::BeganSimulation);
			});

			It("DependencyInjectionDuringOnAddedToSceneWithSimulatingEntity", [this]()
			{
				verse::lambda_test_component* FirstComp = NewObject<verse::lambda_test_component>(Entity);
				verse::component* SecondComp = NewObject<verse::test_component>(Entity);

				FirstComp->OnAddedToSceneFunc = [this, SecondComp = SecondComp]()
				{
					Entity->AddComponentsNative({ SecondComp });
					ENTITY_TEST_EQUAL(TEXT("Fetching components should not affect their init state"), FComponentAutomationAccess::GetNotificationState(SecondComp), EEntityNotificationState::AddedToScene);
				};

				FEntityAutomationAccess::NotifyInitialize(Entity, World);
				FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
				FEntityAutomationAccess::NotifyBeginSimulation(Entity);

				// Add both components at once. We need to ensure that initialization happens in the order we expect.
				Entity->AddComponentsNative({ FirstComp });

				ENTITY_TEST_EQUAL(TEXT("Expecting the dependant component to be simulating"), FComponentAutomationAccess::GetNotificationState(FirstComp), EEntityNotificationState::BeganSimulation);
				ENTITY_TEST_EQUAL(TEXT("Expecting the dependant component to be simulating"), FComponentAutomationAccess::GetNotificationState(SecondComp), EEntityNotificationState::BeganSimulation);
			});

			It("DependencyInjectionDuringOnBeginSimulationWithSimulatingEntity", [this]()
			{
				verse::lambda_test_component* FirstComp = NewObject<verse::lambda_test_component>(Entity);
				verse::component* SecondComp = NewObject<verse::test_component>(Entity);

				FirstComp->OnBeginSimulationFunc = [this, SecondComp = SecondComp]()
				{
					Entity->AddComponentsNative({ SecondComp });
					ENTITY_TEST_EQUAL(TEXT("Fetching components should not affect their init state"), FComponentAutomationAccess::GetNotificationState(SecondComp), EEntityNotificationState::BeganSimulation);
				};

				FEntityAutomationAccess::NotifyInitialize(Entity, World);
				FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
				FEntityAutomationAccess::NotifyBeginSimulation(Entity);

				// Add both components at once. We need to ensure that initialization happens in the order we expect.
				Entity->AddComponentsNative({ FirstComp });

				ENTITY_TEST_EQUAL(TEXT("Expecting the dependant component to be simulating"), FComponentAutomationAccess::GetNotificationState(FirstComp), EEntityNotificationState::BeganSimulation);
				ENTITY_TEST_EQUAL(TEXT("Expecting the dependant component to be simulating"), FComponentAutomationAccess::GetNotificationState(SecondComp), EEntityNotificationState::BeganSimulation);
			});

			It("ChainedAddComponentsWithSimulatingEntity", [this]()
			{
				verse::lambda_test_component* FirstComp = NewObject<verse::lambda_test_component>(Entity);
				verse::lambda_test_component_2* SecondComp = NewObject<verse::lambda_test_component_2>(Entity);
				verse::component* ThirdComp = NewObject<verse::test_component>(Entity);

				FirstComp->OnAddedToSceneFunc = [this, SecondComp = SecondComp]()
				{
					Entity->AddComponentsNative({ SecondComp });
					ENTITY_TEST_EQUAL(TEXT("Expecting the dependant component to be in scene"), FComponentAutomationAccess::GetNotificationState(SecondComp), EEntityNotificationState::AddedToScene);
				};

				SecondComp->OnAddedToSceneFunc = [this, ThirdComp = ThirdComp]()
				{
					Entity->AddComponentsNative({ ThirdComp });
					ENTITY_TEST_EQUAL(TEXT("Expecting the dependant component to be in scene"), FComponentAutomationAccess::GetNotificationState(ThirdComp), EEntityNotificationState::AddedToScene);
				};

				FEntityAutomationAccess::NotifyInitialize(Entity, World);
				FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
				FEntityAutomationAccess::NotifyBeginSimulation(Entity);

				// Add both components at once. We need to ensure that initialization happens in the order we expect.
				Entity->AddComponentsNative({ FirstComp });

				ENTITY_TEST_EQUAL(TEXT("Missing nested added components"), FEntityAutomationAccess::GetNumEntityComponents(Entity), 3);
				ENTITY_TEST_EQUAL(TEXT("Expecting the dependant component to be simulating"), FComponentAutomationAccess::GetNotificationState(FirstComp), EEntityNotificationState::BeganSimulation);
				ENTITY_TEST_EQUAL(TEXT("Expecting the dependant component to be simulating"), FComponentAutomationAccess::GetNotificationState(SecondComp), EEntityNotificationState::BeganSimulation);
				ENTITY_TEST_EQUAL(TEXT("Expecting the dependant component to be simulating"), FComponentAutomationAccess::GetNotificationState(ThirdComp), EEntityNotificationState::BeganSimulation);
			});

			It("MultipleNestedAddComponentsAtDifferentLifetimesInReverse", [this]()
			{
				verse::lambda_test_component* FirstComp = NewObject<verse::lambda_test_component>(Entity);
				verse::lambda_test_component_2* SecondComp = NewObject<verse::lambda_test_component_2>(Entity);
				verse::component* ThirdComp = NewObject<verse::test_component>(Entity);

				FirstComp->OnBeginSimulationFunc = [this, SecondComp = SecondComp, ThirdComp = ThirdComp]()
				{
					SecondComp->OnInitializedFunc = [this, ThirdComp = ThirdComp]()
					{
						Entity->AddComponentsNative({ ThirdComp });
						ENTITY_TEST_EQUAL(TEXT("Expecting the dependant component to be initialized"), FComponentAutomationAccess::GetNotificationState(ThirdComp), EEntityNotificationState::Initialized);
					};

					Entity->AddComponentsNative({ SecondComp });
					ENTITY_TEST_EQUAL(TEXT("Expecting the dependant component to be simulating"), FComponentAutomationAccess::GetNotificationState(SecondComp), EEntityNotificationState::BeganSimulation);
				};

				FEntityAutomationAccess::NotifyInitialize(Entity, World);
				FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
				FEntityAutomationAccess::NotifyBeginSimulation(Entity);

				// Add both components at once. We need to ensure that initialization happens in the order we expect.
				Entity->AddComponentsNative({ FirstComp });

				ENTITY_TEST_EQUAL(TEXT("Missing nested added component"), FEntityAutomationAccess::GetNumEntityComponents(Entity), 3);
				ENTITY_TEST_EQUAL(TEXT("Expecting the dependant component to be simulating"), FComponentAutomationAccess::GetNotificationState(FirstComp), EEntityNotificationState::BeganSimulation);
				ENTITY_TEST_EQUAL(TEXT("Expecting the dependant component to be simulating"), FComponentAutomationAccess::GetNotificationState(SecondComp), EEntityNotificationState::BeganSimulation);
				ENTITY_TEST_EQUAL(TEXT("Expecting the dependant component to be simulating"), FComponentAutomationAccess::GetNotificationState(ThirdComp), EEntityNotificationState::BeganSimulation);
			});

			It("NestedAddsEnsureLifetimeFunctionsDontLeakBetweenComponents", [this]()
			{
				verse::lambda_test_component* FirstComp = NewObject<verse::lambda_test_component>(Entity);
				verse::lambda_test_component_2* SecondComp = NewObject<verse::lambda_test_component_2>(Entity);
				verse::component* ThirdComp = NewObject<verse::test_component>(Entity);

				FirstComp->OnBeginSimulationFunc = [this, SecondComp = SecondComp, ThirdComp = ThirdComp]()
				{
					Entity->AddComponentsNative({ ThirdComp });
					ENTITY_TEST_EQUAL(TEXT("Expecting the dependant component to be simulating"), FComponentAutomationAccess::GetNotificationState(ThirdComp), EEntityNotificationState::BeganSimulation);
					ENTITY_TEST_EQUAL(TEXT("Expecting the non-dependant component to not be simulating yet"), FComponentAutomationAccess::GetNotificationState(SecondComp), EEntityNotificationState::AddedToScene);
				};

				FEntityAutomationAccess::NotifyInitialize(Entity, World);
				FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
				FEntityAutomationAccess::NotifyBeginSimulation(Entity);

				// Add both components at once. We need to ensure that initialization happens in the order we expect.
				Entity->AddComponentsNative({ FirstComp, SecondComp });

				ENTITY_TEST_EQUAL(TEXT("Missing nested added component"), FEntityAutomationAccess::GetNumEntityComponents(Entity), 3);
				ENTITY_TEST_EQUAL(TEXT("Expecting the dependant component to be simulating"), FComponentAutomationAccess::GetNotificationState(FirstComp), EEntityNotificationState::BeganSimulation);
				ENTITY_TEST_EQUAL(TEXT("Expecting the dependant component to be simulating"), FComponentAutomationAccess::GetNotificationState(SecondComp), EEntityNotificationState::BeganSimulation);
				ENTITY_TEST_EQUAL(TEXT("Expecting the dependant component to be simulating"), FComponentAutomationAccess::GetNotificationState(ThirdComp), EEntityNotificationState::BeganSimulation);
			});
		});

		Describe("ParentEntityPtr", [this]()
		{
			It("EntityBackpointerSetOnCreation", [this]()
			{
				verse::lambda_test_component* C1 = FEntityAutomationAccess::CreateComponent<verse::lambda_test_component>(Entity);
				verse::lambda_test_component_2* C2 = FEntityAutomationAccess::CreateComponent<verse::lambda_test_component_2>(Entity);

				ENTITY_TEST_EQUAL(TEXT("Expecting Entity backpointer to be set for all components on add."), C1->GetEntity(), Entity);
				ENTITY_TEST_EQUAL(TEXT("Expecting Entity backpointer to be set for all components on add."), C2->GetEntity(), Entity);
			});
		});

		Describe("InitBatchAddDependentComponent", [this]()
		{
			It("Initializing", [this]()
			{
				CompLambda = NewObject<verse::lambda_test_component>(Entity);
				check(CompLambda);

				Comp = NewObject<verse::test_component>(Entity);
				check(Comp);

				CompLambda->OnInitializedFunc = [this]()
				{
					verse::component* DepComp = Entity->GetOrCreateComponentByType<verse::test_component>();
					ENTITY_TEST_EQUAL(TEXT("Expecting the dependant component to be initialized"), FComponentAutomationAccess::GetNotificationState(DepComp), EEntityNotificationState::Initialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the dependant component to be part of the batch"), DepComp, Comp);
				};

				FEntityAutomationAccess::NotifyInitialize(Entity, World);

				Entity->AddComponentsNative({ CompLambda, Comp });
			});
		});

		Describe("InitBatchAddDependentEntity", [this]()
		{
			It("Initializing", [this]()
			{
				CompLambda = NewObject<verse::lambda_test_component>(Entity);
				check(CompLambda);

				CompLambda->OnInitializedFunc = [this]()
				{
					Entity2 = Entity->CreateEntityNative();
				};

				FEntityAutomationAccess::NotifyInitialize(Entity, World);
				FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
				FEntityAutomationAccess::NotifyBeginSimulation(Entity);
				ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have began play"), FEntityAutomationAccess::GetNotificationState(Entity), EEntityNotificationState::BeganSimulation);

				Entity->AddComponentsNative({ CompLambda });
				ENTITY_TEST_EQUAL(TEXT("Expecting the component to be added to world"), FComponentAutomationAccess::GetNotificationState(CompLambda), EEntityNotificationState::BeganSimulation);
				ENTITY_TEST_EQUAL(TEXT("Expecting the dependent entity to have began play"), FEntityAutomationAccess::GetNotificationState(Entity2), EEntityNotificationState::BeganSimulation);
			});
		});

		Describe("VerseFieldImpl", [this]()
		{
			Describe( {"Members", "Optionals", "MembersInDerive", "OptionalsInDerive", "OverriddenMembers", "OverriddenOptionals"}, [this](int32 Iteration)
			{
				BeforeEach([this, Iteration]()
				{
					switch (Iteration)
					{
						case 0:
						{
							verse::test_entity* TestEntity = NewObject<verse::test_entity>(World);
							Entity = TestEntity;
							Child = TestEntity->Child;
							Comp = TestEntity->TestComponent;
							ExpectedCountOfEntity = 2;
							ExpectedCountOfComponentBeforeInitialize = 2;
							ExpectedCountOfComponentAfterInitialize = 2;
							break;
						}
						case 1:
						{
							verse::test_entity* TestEntity = NewObject<verse::test_entity>(World);
							Entity = TestEntity;
							Child = TestEntity->OptChild.Get().GetValue();
							Comp = TestEntity->OptTestComponent2.Get().GetValue();;
							ExpectedCountOfEntity = 2;
							ExpectedCountOfComponentBeforeInitialize = 2;
							ExpectedCountOfComponentAfterInitialize = 2;
							break;
						}
						case 2:
						{
							verse::derived_test_entity * DerivedTestEntity = NewObject<verse::derived_test_entity>(World);
							Entity = DerivedTestEntity;
							Child = DerivedTestEntity->ChildInDerived;
							Comp = DerivedTestEntity->TestComponentInDerived;
							ExpectedCountOfEntity = 4;
							ExpectedCountOfComponentBeforeInitialize = 4;
							ExpectedCountOfComponentAfterInitialize = 2;
							break;
						}
						case 3:
						{
							verse::derived_test_entity * DerivedTestEntity = NewObject<verse::derived_test_entity>(World);
							Entity = DerivedTestEntity;
							Child = DerivedTestEntity->OptChildInDerived.Get().GetValue();
							Comp = DerivedTestEntity->OptTestComponent2InDerived.Get().GetValue();;
							ExpectedCountOfEntity = 4;
							ExpectedCountOfComponentBeforeInitialize = 4;
							ExpectedCountOfComponentAfterInitialize = 2;
							break;
						}
						case 4:
						{
							verse::overridden_test_entity* OverriddenTestEntity = NewObject<verse::overridden_test_entity>(World);
							Entity = OverriddenTestEntity;
							Child = OverriddenTestEntity->Child;
							Comp = OverriddenTestEntity->TestComponent;
							ExpectedCountOfEntity = 2;
							ExpectedCountOfComponentBeforeInitialize = 2;
							ExpectedCountOfComponentAfterInitialize = 2;
							break;
						}
						case 5:
						{
							verse::overridden_test_entity* OverriddenTestEntity = NewObject<verse::overridden_test_entity>(World);
							Entity = OverriddenTestEntity;
							Child = OverriddenTestEntity->OptChild_2.Get().GetValue();
							Comp = OverriddenTestEntity->OptTestComponent2_2.Get().GetValue();;
							ExpectedCountOfEntity = 2;
							ExpectedCountOfComponentBeforeInitialize = 2;
							ExpectedCountOfComponentAfterInitialize = 2;
							break;
						}
					}
					check(Entity);
					check(Child);
					check(Comp);
				});

				It("", [this]()
				{
					ENTITY_TEST_TRUE(TEXT("Expecting the entity to have the child entity in its Entities"), Entity->GetEntities().Contains(Child));
					ENTITY_TEST_TRUE(TEXT("Expecting the entity to have the test component in its array of components"), Entity->GetComponents().Contains(Comp));
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), ExpectedCountOfEntity);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child"), FEntityAutomationAccess::GetNumEntityComponents(Entity), ExpectedCountOfComponentBeforeInitialize);

					SubChild = FEntityAutomationAccess::CreateEntity(Child);
					ENTITY_TEST_NOT_NULL(TEXT("Expecting the a child of the previously created child entity to be created"), SubChild);
					FEntityAutomationAccess::NotifyInitialize(Entity, World);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to be initialized"), FEntityAutomationAccess::GetNotificationState(Entity), EEntityNotificationState::Initialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to be initialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Initialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the sub child entity to be initialized"), FEntityAutomationAccess::GetNotificationState(SubChild), EEntityNotificationState::Initialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the component to be initialized"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Initialized);
					FEntityAutomationAccess::NotifyAddedToScene(Entity, World);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to be added to world"), FEntityAutomationAccess::GetNotificationState(Entity), EEntityNotificationState::AddedToScene);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to be added to world"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::AddedToScene);
					ENTITY_TEST_EQUAL(TEXT("Expecting the sub child entity to be added to world"), FEntityAutomationAccess::GetNotificationState(SubChild), EEntityNotificationState::AddedToScene);
					ENTITY_TEST_EQUAL(TEXT("Expecting the component to be added to world"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::AddedToScene);
					FEntityAutomationAccess::NotifyBeginSimulation(Entity);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have begin simulation"), FEntityAutomationAccess::GetNotificationState(Entity), EEntityNotificationState::BeganSimulation);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to have begin simulation"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::BeganSimulation);
					ENTITY_TEST_EQUAL(TEXT("Expecting the sub child entity to have begin simulation"), FEntityAutomationAccess::GetNotificationState(SubChild), EEntityNotificationState::BeganSimulation);
					ENTITY_TEST_EQUAL(TEXT("Expecting the component to have begin simulation"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::BeganSimulation);
					FEntityAutomationAccess::NotifyEndSimulation(Entity);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have ended simulation"), FEntityAutomationAccess::GetNotificationState(Entity), EEntityNotificationState::EndedSimulation);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to have ended simulation"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::EndedSimulation);
					ENTITY_TEST_EQUAL(TEXT("Expecting the sub child entity to have ended simulation"), FEntityAutomationAccess::GetNotificationState(SubChild), EEntityNotificationState::EndedSimulation);
					ENTITY_TEST_EQUAL(TEXT("Expecting the component to have ended simulation"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::EndedSimulation);
					FEntityAutomationAccess::NotifyRemovingFromScene(Entity, World);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to be removed from world"), FEntityAutomationAccess::GetNotificationState(Entity), EEntityNotificationState::RemovedFromScene);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to be removed from world"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::RemovedFromScene);
					ENTITY_TEST_EQUAL(TEXT("Expecting the sub child entity to be removed from world"), FEntityAutomationAccess::GetNotificationState(SubChild), EEntityNotificationState::RemovedFromScene);
					ENTITY_TEST_EQUAL(TEXT("Expecting the component to be removed from world"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::RemovedFromScene);
					FEntityAutomationAccess::NotifyUninitialize(Entity, World);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to be uninitialized"), FEntityAutomationAccess::GetNotificationState(Entity), EEntityNotificationState::Uninitialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child entity to uninitialized"), FEntityAutomationAccess::GetNotificationState(Child), EEntityNotificationState::Uninitialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the sub child entity to uninitialized"), FEntityAutomationAccess::GetNotificationState(SubChild), EEntityNotificationState::Uninitialized);
					ENTITY_TEST_EQUAL(TEXT("Expecting the component to be uninitialized"), FComponentAutomationAccess::GetNotificationState(Comp), EEntityNotificationState::Uninitialized);

					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child"), FEntityAutomationAccess::GetNumOwnedEntities(Entity), ExpectedCountOfEntity);
					ENTITY_TEST_EQUAL(TEXT("Expecting the entity to have one child"), FEntityAutomationAccess::GetNumEntityComponents(Entity), ExpectedCountOfComponentAfterInitialize);
					ENTITY_TEST_EQUAL(TEXT("Expecting the child to have one child"), FEntityAutomationAccess::GetNumOwnedEntities(Child), 1);
					ENTITY_TEST_EQUAL(TEXT("Expecting the sub child to have one child"), FEntityAutomationAccess::GetNumOwnedEntities(SubChild), 0);
				});
			});

			It("promotes with the access given to @field, public unless the attribute says otherwise", [this]()
			{
				verse::field_access_test_entity* TestEntity = NewObject<verse::field_access_test_entity>(World);
				Entity = TestEntity;
				verse::component* PublicComponent = TestEntity->PublicComponent;
				verse::component* HiddenComponent = TestEntity->HiddenComponent;
				verse::component* InternalComponent = TestEntity->InternalComponent;
				verse::component* ScopedComponent = TestEntity->ScopedComponent;
				ENTITY_TEST_EQUAL(TEXT("Expecting the four promoted components in the array of components"), TestEntity->GetComponents().Num(), 4);
				ENTITY_TEST_TRUE(TEXT("Expecting the public component in the array of components"), TestEntity->GetComponents().Contains(PublicComponent));
				ENTITY_TEST_TRUE(TEXT("Expecting the hidden component in the array of components"), TestEntity->GetComponents().Contains(HiddenComponent));
				ENTITY_TEST_TRUE(TEXT("Expecting the internal component in the array of components"), TestEntity->GetComponents().Contains(InternalComponent));
				ENTITY_TEST_TRUE(TEXT("Expecting the scoped component in the array of components"), TestEntity->GetComponents().Contains(ScopedComponent));
				FEntityAutomationAccess::NotifyInitialize(TestEntity, World);
				ENTITY_TEST_EQUAL(TEXT("Expecting the four promoted components to survive initialization"), TestEntity->GetComponents().Num(), 4);
				ENTITY_TEST_EQUAL(TEXT("Expecting @field(\"Components\") to promote as public"), UE::AccessSpecifier::GetOwningFieldAccessSpecifier(PublicComponent).GetAccess(), TOptional<EVerseAccessLevel>(EVerseAccessLevel::Public));
				ENTITY_TEST_EQUAL(TEXT("Expecting Access := \"epic_internal\" to promote as epic_internal"), UE::AccessSpecifier::GetOwningFieldAccessSpecifier(HiddenComponent).GetAccess(), TOptional<EVerseAccessLevel>(EVerseAccessLevel::EpicInternal));

				ENTITY_TEST_EQUAL(TEXT("Expecting Access := \"internal\" to promote as internal"), UE::AccessSpecifier::GetOwningFieldAccessSpecifier(InternalComponent).GetAccess(), TOptional<EVerseAccessLevel>(EVerseAccessLevel::Internal));

				const FVerseAccessSpecifier ScopedSpecifier = UE::AccessSpecifier::GetOwningFieldAccessSpecifier(ScopedComponent);
				ENTITY_TEST_EQUAL(TEXT("Expecting Access := \"scoped\" to promote as scoped"), ScopedSpecifier.GetAccess(), TOptional<EVerseAccessLevel>(EVerseAccessLevel::Scoped));
				const TConstArrayView<FString> ScopedPaths = ScopedSpecifier.GetAccessScopes();
				ENTITY_TEST_EQUAL(TEXT("Expecting the scoped value to carry only its authored scope path, since the registry grants the owning class' module"), ScopedPaths.Num(), 1);
				const bool bHasAuthoredScopePath = ScopedPaths.ContainsByPredicate([](const FString& Path) { return Path.Equals(TEXT("/Game/FieldAccessTestScope"), ESearchCase::CaseSensitive); });
				ENTITY_TEST_TRUE(TEXT("Expecting the scoped value to carry the authored scope path"), bHasAuthoredScopePath);
			});

			It("drops the declaring class of a promoted component added back with its own access", [this]()
			{
				verse::field_access_test_entity* TestEntity = NewObject<verse::field_access_test_entity>(World);
				Entity = TestEntity;
				verse::component* PublicComponent = TestEntity->PublicComponent;
				ENTITY_TEST_FALSE(TEXT("Expecting the promoted component to keep the class that declares its field"), GetDeclaringClassVersePath(PublicComponent).IsEmpty());

				TestEntity->RemoveComponentsNative({PublicComponent});
				ENTITY_TEST_TRUE(TEXT("Expecting the component to be added back"), TestEntity->AddComponentsNative({PublicComponent}, EVerseAccessLevel::EpicInternal));
				ENTITY_TEST_EQUAL(TEXT("Expecting the access the component was added with"), UE::AccessSpecifier::GetOwningFieldAccessSpecifier(PublicComponent).GetAccess(), TOptional<EVerseAccessLevel>(EVerseAccessLevel::EpicInternal));
				ENTITY_TEST_TRUE(TEXT("Expecting a component added with its own access to have no declaring class"), GetDeclaringClassVersePath(PublicComponent).IsEmpty());
			});

			It("keeps the declaring class of a promoted component added back without an access level", [this]()
			{
				verse::field_access_test_entity* TestEntity = NewObject<verse::field_access_test_entity>(World);
				Entity = TestEntity;
				verse::component* HiddenComponent = TestEntity->HiddenComponent;
				const FString DeclaringClass = GetDeclaringClassVersePath(HiddenComponent);
				ENTITY_TEST_FALSE(TEXT("Expecting the promoted component to keep the class that declares its field"), DeclaringClass.IsEmpty());

				TestEntity->RemoveComponentsNative({HiddenComponent});
				ENTITY_TEST_TRUE(TEXT("Expecting the component to be added back"), TestEntity->AddComponentsNative({HiddenComponent}));
				ENTITY_TEST_EQUAL(TEXT("Expecting the field's access to stay"), UE::AccessSpecifier::GetOwningFieldAccessSpecifier(HiddenComponent).GetAccess(), TOptional<EVerseAccessLevel>(EVerseAccessLevel::EpicInternal));
				ENTITY_TEST_EQUAL(TEXT("Expecting the declaring class to stay"), GetDeclaringClassVersePath(HiddenComponent), DeclaringClass);
			});

			It("drops the declaring class of an entity added with its own access", [this]()
			{
				const UE::Core::FStrongVersePath DeclaringClassPath(TEXT("/Game/FieldAccessTestScope/declaring_class"));
				Child = NewObject<verse::entity>(World);
				UE::AccessSpecifier::SetOwningFieldAccessSpecifier(Child, FVerseAccessSpecifier(EVerseAccessLevel::Public), DeclaringClassPath.ToWeak());
				ENTITY_TEST_FALSE(TEXT("Expecting the child to start with a declaring class"), GetDeclaringClassVersePath(Child).IsEmpty());

				ENTITY_TEST_TRUE(TEXT("Expecting the child to be added"), Entity->AddEntitiesNative({Child}, EVerseAccessLevel::EpicInternal));
				ENTITY_TEST_EQUAL(TEXT("Expecting the access the child was added with"), UE::AccessSpecifier::GetOwningFieldAccessSpecifier(Child).GetAccess(), TOptional<EVerseAccessLevel>(EVerseAccessLevel::EpicInternal));
				ENTITY_TEST_TRUE(TEXT("Expecting a child added with its own access to have no declaring class"), GetDeclaringClassVersePath(Child).IsEmpty());
			});

			It("keeps the declaring class of an entity added without an access level", [this]()
			{
				const UE::Core::FStrongVersePath DeclaringClassPath(TEXT("/Game/FieldAccessTestScope/declaring_class"));
				Child = NewObject<verse::entity>(World);
				UE::AccessSpecifier::SetOwningFieldAccessSpecifier(Child, FVerseAccessSpecifier(EVerseAccessLevel::Public), DeclaringClassPath.ToWeak());
				const FString DeclaringClass = GetDeclaringClassVersePath(Child);
				ENTITY_TEST_FALSE(TEXT("Expecting the child to start with a declaring class"), DeclaringClass.IsEmpty());

				ENTITY_TEST_TRUE(TEXT("Expecting the child to be added"), Entity->AddEntitiesNative({Child}));
				ENTITY_TEST_EQUAL(TEXT("Expecting the declaring class to stay"), GetDeclaringClassVersePath(Child), DeclaringClass);
			});
		});
	}

	BEGIN_DEFINE_SPEC(FEntityPreloadTestFixture, "SceneGraph.EntityPreloading", EAutomationTestFlags::EditorContext | EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProgramContext | EAutomationTestFlags::EngineFilter)
	FEntityTestHelpers::FEntityTestContext* TestContext = nullptr;
	UWorld* World = nullptr;
	TMap<FName, TWeakObjectPtr<verse::entity>> NamesToEntitiesMap; // Weak as we trigger GC for tests, will pin when we don't want them destroyed
	TWeakObjectPtr<verse::test_preload_component> PreloadComp = nullptr;

	TArray<FVerseTask> RunningTasks;

#if WITH_EDITOR
	bool bDoAssetsNeedLoad = false; // Assets are always loaded in editor
#else
	bool bDoAssetsNeedLoad = true;
#endif

	bool bGCDuringLoad = false;

	static constexpr int32 UpdateStateTickMax = 1; // Should only need one tick to update a task from running to finished
	static constexpr int32 CompletedStateTickMax = 0; // Should not need to tick if a task is already finished
	static constexpr float LoadStepTimeLimit = 5.f / 1000.f; // 5ms, same value EntityTestUtils uses
	static constexpr int32 MaxLoadTimeLimit = .1f / LoadStepTimeLimit; // Max 100ms, else warnings are triggered
	static constexpr bool bUseFullLoadTime = true;

	static inline const FName ParentKey = "parent";
	static inline const FName Child1Key = "one";
	static inline const FName Child2Key = "two";
	static inline const FName ClientKey = "client";
	static inline const FName BadKey    = "bad";

	void TickPreload()
	{
		if (bGCDuringLoad)
		{
			CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);
		}

		// This ticks the Async Loader
		ProcessAsyncLoading(true, bUseFullLoadTime, LoadStepTimeLimit);

		// Tick global systems not attached to any world so the FStreamableDelegateDelayHelper gets ticked
		FTickableGameObject::TickObjects(nullptr /*World*/, LEVELTICK_All, false /*IsPaused*/, LoadStepTimeLimit);
	}

	bool RunAsyncLoadingWithTestChecks_Internal(FVerseTask& PreloadTask, const FString& LineString, const FName TaskName = ParentKey, const int32 MaxTicks = MaxLoadTimeLimit, const bool bCheckingForFailure = false)
	{
		const FString& TaskString = TaskName.ToString();

		UTEST_TRUE(*FString::Format(TEXT("Preload Task '{0}' is running or finished, {1}"), { TaskString, LineString }), PreloadTask.Active().IsSet() || PreloadTask.Completed().IsSet());

		int32 CurrentTicks = 0;
		while (PreloadTask.Completed().IsSet() == false)
		{
			if (CurrentTicks >= MaxTicks) // Check here for '0' max ticks case
			{
				UTEST_TRUE(*FString::Format(TEXT("Preload Task '{0}' finished in time, {1}"), { TaskString, LineString }), false); // MaxTicks was exceeded
			}

			TickPreload();
			FTSTicker::GetCoreTicker().Tick(LoadStepTimeLimit); // Only verse needs this

			++CurrentTicks;
		}

		// One last tick just in case (preload is completed, but callbacks may still be waiting)
		TickPreload();
		FTSTicker::GetCoreTicker().Tick(LoadStepTimeLimit);

		if (!bCheckingForFailure)
		{
			UTEST_TRUE(*FString::Format(TEXT("Preload Task '{0}' did not error, {1}"), { TaskString, LineString }), PreloadTask.GetResult<bool>());

			TArray<TObjectPtr<UVerseAssetPtr>> AssetsToPreload;
			NamesToEntitiesMap[TaskName]->CollectReferencedAssets(AssetsToPreload, verse::Assets::EReferencedAssetsFlags::SkipClientOnly | verse::Assets::EReferencedAssetsFlags::SkipLoaded);

			UTEST_TRUE(*FString::Format(TEXT("Preloaded entity '{0}' loaded all assets, {1}"), { TaskString, LineString }), AssetsToPreload.IsEmpty());
		}
		else // Using TRUE tests for the log print string to make more sense on what's being tested
		{
			UTEST_TRUE(*FString::Format(TEXT("Preload Task '{0}' encountered an error, {1}"), { TaskString, LineString }), PreloadTask.GetResult<bool>() == false);

			if (bDoAssetsNeedLoad) // Assets are always loaded in editor, so this would always fail
			{
				TArray<TObjectPtr<UVerseAssetPtr>> AssetsToPreload;
				NamesToEntitiesMap[TaskName]->CollectReferencedAssets(AssetsToPreload, verse::Assets::EReferencedAssetsFlags::SkipClientOnly | verse::Assets::EReferencedAssetsFlags::SkipLoaded);

				UTEST_TRUE(*FString::Format(TEXT("Preload Task '{0}' still has assets to load, {1}"), { TaskString, LineString }), AssetsToPreload.IsEmpty() == false);
			}
		}

		return true;
	}

	// This runs the same GC check as the AfterEach, but we need it here since we clear the entities mid preload!
	bool RunNativeTests_Internal(TWeakObjectPtr<verse::entity> Entity, const TFunction<void()>& DestructionFunction, const FString& LineString)
	{
		// These tests won't run correctly if this is not true
		// And gating them behind it means nothing will be tested
		check(bDoAssetsNeedLoad);

		// We can't run the verse version if we GC, the task will get corrupted
		struct FLoadingStatusBools
		{
			bool bFinishedLoading = false;
			bool bSuccededLoading = false;
		};
		TSharedPtr<FLoadingStatusBools> SharedBools = MakeShared<FLoadingStatusBools>();

		const bool bIsPreloading = UE::SceneGraphAPI::PreloadEntityTest(Entity.Get(), verse::Assets::EReferencedAssetsFlags::SkipClientOnly,
			verse::Assets::FPreloadAssetsAsyncDelegate::CreateLambda([SharedBools](const EAsyncLoadingResult::Type Result)
			{
				SharedBools->bFinishedLoading = true;
				SharedBools->bSuccededLoading = (Result == EAsyncLoadingResult::Succeeded);
			})
		);

		UTEST_TRUE(*FString::Format(TEXT("The entities should be preloading assets, {0}"), { LineString }), bIsPreloading);

		TArray<FSoftObjectPath> AssetPaths;
		GetAssetPaths(Entity.Get(), verse::Assets::EReferencedAssetsFlags::SkipClientOnly, AssetPaths);

		if (DestructionFunction)
		{
			DestructionFunction();
		}

		int32 Ticks = 0;
		while (SharedBools->bFinishedLoading == false)
		{
			TickPreload();
			if (++Ticks >= MaxLoadTimeLimit)
			{
				UTEST_TRUE(*FString::Format(TEXT("The entities loaded in time, {0}"), { LineString }), false);
			}
		}

		UTEST_TRUE(FString::Format(TEXT("Preloading Succeded, {0}"), { LineString }), SharedBools->bSuccededLoading);

		FlushAsyncLoading();
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);

		if (DestructionFunction)
		{
			bool bSucceded = true;
			for (const FSoftObjectPath& AssetPath : AssetPaths)
			{
				bSucceded &= TestNull(FString::Format(TEXT("Resolving object for Asset {0}, {1}"), { AssetPath.ToString(), LineString }), AssetPath.ResolveObject());
			}

			return bSucceded;
		}

		// If no destruction, this should stay valid and its assets should not be GC
		if (ensure(Entity.IsValid()))
		{
			bool bSucceded = true;
			for (const FSoftObjectPath& AssetPath : AssetPaths)
			{
				bSucceded &= TestNotNull(FString::Format(TEXT("Resolving object for Asset {0}, {1}"), { AssetPath.ToString(), LineString }), AssetPath.ResolveObject());
			}

			if (!bSucceded)
			{
				return false;
			}

			// Running this again just to make sure the SkipLoaded works
			TArray<TObjectPtr<UVerseAssetPtr>> PreloadedAssets;
			Entity->CollectReferencedAssets(PreloadedAssets, verse::Assets::EReferencedAssetsFlags::SkipClientOnly | verse::Assets::EReferencedAssetsFlags::SkipLoaded);

			UTEST_TRUE(*FString::Format(TEXT("All assets should still be loaded, {0}"), { LineString }), PreloadedAssets.IsEmpty());
		}

		return true;
	}

	static void GetAssetPaths(const verse::entity *const Entity, const verse::Assets::EReferencedAssetsFlags Flags, TArray<FSoftObjectPath>& OutPaths)
	{
		TArray<TObjectPtr<UVerseAssetPtr>> CollectedAssets;
		Entity->CollectReferencedAssets(CollectedAssets, Flags);

		if (const int32 AssetCount = CollectedAssets.Num())
		{
			OutPaths.Reserve(AssetCount);
			for (UVerseAssetPtr *const Asset : CollectedAssets)
			{
				OutPaths.Emplace(Asset->GetSoftObjectPtr().ToSoftObjectPath());
			}
		}
	}
	END_DEFINE_SPEC(FEntityPreloadTestFixture)

#define LINE_STRING "LINE: " UE_STRINGIZE(__LINE__)
#define RunAsyncLoadingWithTestChecks(PreloadTask, ...) RunAsyncLoadingWithTestChecks_Internal(PreloadTask, LINE_STRING __VA_OPT__(,) __VA_ARGS__)
#define RunNativeTests(Entity, DestructionFunction) RunNativeTests_Internal(Entity, DestructionFunction, LINE_STRING)

	void FEntityPreloadTestFixture::Define()
	{
		BeforeEach([this]()
		{
			UE::SceneGraphUtil::SetIsTestingRuntimeFlow(true);
			UE::SceneGraphUtil::SetIsEnforcingOneComponentOfAType(true);

			TestContext = new FEntityTestHelpers::FEntityTestContext();
			World = TestContext->TestWorld;
			ENTITY_REQUIRES(World);

			// Test if the assets have not actually been loaded in WITH_EDITOR (HORDE)
			TWeakObjectPtr<verse::entity> Entity = NewObject<verse::entity>(World);
			if (Entity.IsValid())
			{
				TWeakObjectPtr<verse::test_preload_component> TempPreloadComp = FEntityAutomationAccess::CreateComponent<verse::test_preload_component>(Entity.Get());
				if (TempPreloadComp.IsValid())
				{
					UContentScopeRepository::FScopeGuard ScopeGuard{ UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), ASimulationEntity::GetEntityOwner(Entity.Get()) };

					TempPreloadComp->Initialize(verse::FExecutionContext::GetActiveContext());

					TArray<FSoftObjectPath> AssetPaths;
					GetAssetPaths(Entity.Get(), verse::Assets::EReferencedAssetsFlags::SkipClientOnly | verse::Assets::EReferencedAssetsFlags::SkipLoaded, AssetPaths);

					FEntityTestHelpers::RemoveTedsEntityData(Entity.Get());
					FEntityAutomationAccess::Shutdown(Entity.Get(), World);

					CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);

					bDoAssetsNeedLoad = AssetPaths.Num() > 0;
					if (bDoAssetsNeedLoad)
					{
						// Should be no loaded assets yet
						for (const FSoftObjectPath& AssetPath : AssetPaths)
						{
							TestNull(FString::Format(TEXT("Resolving object for Asset {0}, {1}"), { AssetPath.ToString(), LINE_STRING }), AssetPath.ResolveObject());
						}
					}
				}
				else
				{
					FEntityTestHelpers::RemoveTedsEntityData(Entity.Get());
					FEntityAutomationAccess::Shutdown(Entity.Get(), World);
				}
			}

			if (bDoAssetsNeedLoad)
			{
				AddInfo("Assets are unloaded, we will run the full preload test suite");
			}
			else
			{
#if WITH_EDITOR
				AddInfo("Assets have already been loaded before the preload tests ran, we will only test basic flows");
#else // If we don't have editor, ensure there are assets to load or the tests won't produce accurate results!
				ENTITY_TEST_TRUE(TEXT("Assets should not already be preloaded"), bDoAssetsNeedLoad);
#endif
			}

			Entity = NamesToEntitiesMap.Add(ParentKey, NewObject<verse::entity>(World));
			ENTITY_REQUIRES(Entity.Get());

			PreloadComp = FEntityAutomationAccess::CreateComponent<verse::test_preload_component>(Entity.Get());
			ENTITY_REQUIRES(PreloadComp.Get());
		});

		AfterEach([this]()
		{
			for (FVerseTask& PreloadTask : RunningTasks)
			{
				if (PreloadTask.Active().IsSet())
				{
					PreloadTask.Cancel(verse::FExecutionContext::GetActiveContext());
				}
			}
			RunningTasks.Empty();

			TArray<FSoftObjectPath> AssetPaths;
			if (NamesToEntitiesMap.Num())
			{
				if (verse::entity* Entity = NamesToEntitiesMap[ParentKey].Get())
				{
					GetAssetPaths(Entity, verse::Assets::EReferencedAssetsFlags::None, AssetPaths);
				}
			}

			// Flush any refs the async loader still has and run the ticker just in case (like when an error occurs)
			FlushAsyncLoading();
			FTSTicker::GetCoreTicker().Tick(LoadStepTimeLimit);

			for (auto& [Name, WeakEntity] : NamesToEntitiesMap)
			{
				if (verse::entity* Entity = WeakEntity.Get())
				{
					FEntityTestHelpers::RemoveTedsEntityData(Entity);
					FEntityAutomationAccess::Shutdown(Entity, World);
				}
			}
			NamesToEntitiesMap.Empty();
			PreloadComp = nullptr;

			// Clear the loaded assets for the next test!
			// Don't trigger if the Engine is keeping refs, it will falsely report
			if (bDoAssetsNeedLoad)
			{
				CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);

				const bool bNoErrors = !HasAnyErrors();
				for (const FSoftObjectPath& AssetPath : AssetPaths)
				{
					UObject* Obj = AssetPath.ResolveObject();
					if (bNoErrors)
					{
						// We don't want to return from this function, so use the base test
						TestNull(FString::Format(TEXT("Resolving object for Asset {0}, if this fails look in the logs for the ref chain, {1}"), { AssetPath.ToString(), LINE_STRING }), Obj);
					}

					// Print out any ref chains, just don't error if already printed errors
					if (Obj)
					{
						FReferenceChainSearch Search(Obj, EReferenceChainSearchMode::Shortest | EReferenceChainSearchMode::PrintResults);
					}
				}
			}

			delete TestContext;
			TestContext = nullptr;
			World = nullptr;

			UE::SceneGraphUtil::SetIsTestingRuntimeFlow(false);
			UE::SceneGraphUtil::RestoreIsEnforcingOneComponentOfATypeDefaults();
		});

		It("Verse.PreloadMissingAsset", [this]()
		{
			NamesToEntitiesMap.Add(BadKey, NamesToEntitiesMap[ParentKey]);

			UContentScopeRepository::FScopeGuard ScopeGuard{ UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), ASimulationEntity::GetEntityOwner(NamesToEntitiesMap[BadKey].Get()) };

			const verse::FExecutionContext& Context = verse::FExecutionContext::GetActiveContext();
			PreloadComp->BadInitialize(Context); // Add the bad component

			// We deliberately try to load an asset that does not exist, so suppress the one warning
			AddExpectedMessage(TEXT("/VerseEngineAssets/DoesNotExist"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, -1); // The warning only gets triggered once per asset, so this could trigger when the warning does not happen again.

			// Should cause a missing asset warning
			FVerseTask& BadPreloadTask = RunningTasks.Emplace_GetRef(PreloadComp->PreloadEntity(Context));
			RunAsyncLoadingWithTestChecks(BadPreloadTask, BadKey, MaxLoadTimeLimit, /* bCheckingForFailure */ true);
		});

		It("PreloadClientAssetOnServer", [this]()
		{
			NamesToEntitiesMap.Add(ClientKey, NamesToEntitiesMap[ParentKey]);

			UContentScopeRepository::FScopeGuard ScopeGuard{ UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), ASimulationEntity::GetEntityOwner(NamesToEntitiesMap[ClientKey].Get()) };

			const verse::FExecutionContext& Context = verse::FExecutionContext::GetActiveContext();
			PreloadComp->ClientInitialize(Context); // Add the client component

			TStrongObjectPtr<verse::entity> ParentEntity = NamesToEntitiesMap[ParentKey].Pin();

			// The client asset should not be loaded on the server, so there should be nothing to preload
			const bool bIsPreloading = UE::SceneGraphAPI::PreloadEntityTest(ParentEntity.Get(), verse::Assets::EReferencedAssetsFlags::SkipClientOnly,
				verse::Assets::FPreloadAssetsAsyncDelegate{}
			);
			ENTITY_TEST_TRUE(TEXT("The entities should not be preloading client assets on the server"), !bIsPreloading);
		});

		It("GC.PreloadClientAssetOnClient", [this]()
		{
			UContentScopeRepository::FScopeGuard ScopeGuard{ UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), ASimulationEntity::GetEntityOwner(NamesToEntitiesMap[ParentKey].Get()) };

			const verse::FExecutionContext& Context = verse::FExecutionContext::GetActiveContext();
			PreloadComp->ClientInitialize(Context); // Add the client component

			TStrongObjectPtr<verse::entity> ParentEntity = NamesToEntitiesMap[ParentKey].Pin();
			verse::entity* Entity = ParentEntity.Get();

			// We fake running on the client here (no SkipClientOnly)
			struct FLoadingStatusBools
			{
				bool bFinishedLoading = false;
				bool bSuccededLoading = false;
			};
			TSharedPtr<FLoadingStatusBools> SharedBools = MakeShared<FLoadingStatusBools>();

			const bool bIsPreloading = UE::SceneGraphAPI::PreloadEntityTest(Entity, verse::Assets::EReferencedAssetsFlags::None,
				verse::Assets::FPreloadAssetsAsyncDelegate::CreateLambda([SharedBools](EAsyncLoadingResult::Type Result)
				{
					SharedBools->bFinishedLoading = true;
					SharedBools->bSuccededLoading = (Result == EAsyncLoadingResult::Succeeded);
				})
			);

			if (bDoAssetsNeedLoad)
			{
				ENTITY_TEST_TRUE(TEXT("The entities should be preloading assets"), bIsPreloading);
			}

			int32 Ticks = 0;
			while (SharedBools->bFinishedLoading == false)
			{
				TickPreload();
				if (++Ticks >= MaxLoadTimeLimit)
				{
					ENTITY_TEST_TRUE(TEXT("The entities did not load in time"), false);
				}
			}

			ENTITY_TEST_TRUE(TEXT("Preloading Succeded"), SharedBools->bSuccededLoading);

			if (bDoAssetsNeedLoad)
			{
				TStrongObjectPtr<verse::entity> ClientEntity = NamesToEntitiesMap.Add(ClientKey, Entity->GetEntities()[0]).Pin();

				// Flush any refs the async loader still has
				FlushAsyncLoading();

				// Run once w/o GC, then again after GC just to make sure
				TArray<FSoftObjectPath> AssetPaths;
				for (int32 TestIteration = 0; TestIteration < 2; ++TestIteration)
				{
					GetAssetPaths(Entity, verse::Assets::EReferencedAssetsFlags::None,
						AssetPaths);

					bool bSucceded = true;
					for (const FSoftObjectPath& AssetPath : AssetPaths)
					{
						bSucceded &= TestNotNull(FString::Format(TEXT("Resolving object for Asset {0}, {1}"), { AssetPath.ToString(), LINE_STRING }), AssetPath.ResolveObject());
					}
					AssetPaths.Reset();

					// Running this again just to make sure the SkipLoaded works
					TArray<TObjectPtr<UVerseAssetPtr>> CheckLoadedAssets;
					Entity->CollectReferencedAssets(CheckLoadedAssets, verse::Assets::EReferencedAssetsFlags::SkipLoaded);

					// Don't want this to return, just report
					TestTrue(TEXT("Missmatch between direct soft object check and collector function"), CheckLoadedAssets.IsEmpty() == bSucceded);

					if (!bSucceded)
					{
						return;
					}

					ENTITY_TEST_TRUE(TEXT("All assets should still be loaded"), CheckLoadedAssets.IsEmpty());

					CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);
				}
			}
		});

		// For the tests that just need the default Initialize call
		Describe("", [this]()
		{
			BeforeEach([this]()
			{
				verse::entity* Entity = NamesToEntitiesMap[ParentKey].Get();
				UContentScopeRepository::FScopeGuard ScopeGuard{ UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), ASimulationEntity::GetEntityOwner(Entity) };

				PreloadComp->Initialize(verse::FExecutionContext::GetActiveContext());

				verse::entity* ChildEntity1 = NamesToEntitiesMap.Add(Child1Key, Entity->GetEntities()[0]).Get();
				NamesToEntitiesMap.Add(Child2Key, ChildEntity1->GetEntities()[0]);
			});

			// The verse versions eventually call the native version, so no need to duplicate these
			It("Verse.Basic", [this]()
			{
				UContentScopeRepository::FScopeGuard ScopeGuard{ UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), ASimulationEntity::GetEntityOwner(NamesToEntitiesMap[ParentKey].Get()) };

				const verse::FExecutionContext& Context = verse::FExecutionContext::GetActiveContext();

				FVerseTask& PreloadTask = RunningTasks.Emplace_GetRef(PreloadComp->PreloadEntity(Context));

				if (bDoAssetsNeedLoad)
				{
					ENTITY_TEST_TRUE(TEXT("Parent Preload Task created and active"), PreloadTask.Active().IsSet());
				}

				RunAsyncLoadingWithTestChecks(PreloadTask);
			});

			It("Verse.DuplicatePreloads", [this]()
			{
				UContentScopeRepository::FScopeGuard ScopeGuard{ UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), ASimulationEntity::GetEntityOwner(NamesToEntitiesMap[ParentKey].Get()) };

				const verse::FExecutionContext& Context = verse::FExecutionContext::GetActiveContext();

				FVerseTask& PreloadTask1 = RunningTasks.Emplace_GetRef(PreloadComp->PreloadEntity(Context));

				// If they don't need load, they won't be active
				// (They will be completed instead, which the RunAsyncLoadingWithTestChecks looks for)
				if (bDoAssetsNeedLoad)
				{
					ENTITY_TEST_TRUE(TEXT("Parent Preload Task created and active"), PreloadTask1.Active().IsSet());
				}

				// Preload the same entity again to emulate two different verse codes waiting on the preload
				FVerseTask& PreloadTask2 = RunningTasks.Emplace_GetRef(PreloadComp->PreloadEntity(Context));
				if (bDoAssetsNeedLoad)
				{
					ENTITY_TEST_TRUE(TEXT("Extra Preload Task created and active"), PreloadTask2.Active().IsSet());
				}

				if (!RunAsyncLoadingWithTestChecks(PreloadTask1))
				{
					return;
				}

				// The second should complete when the first does
				if (!RunAsyncLoadingWithTestChecks(PreloadTask2, ParentKey, UpdateStateTickMax)) // Max 1 tick to have it finish the callback
				{
					return;
				}
			
				// Third preload of the same entity should succeed without error and already be done (no work to do)
				FVerseTask& PreloadTask3 = RunningTasks.Emplace_GetRef(PreloadComp->PreloadEntity(Context));
				RunAsyncLoadingWithTestChecks(PreloadTask3, ParentKey, UpdateStateTickMax); // Max 1 ticks, should not need to load anything, just trigger callback
			});

			It("Verse.PreloadChildren.TopDown.BeforeLoadingAny", [this]()
			{
				UContentScopeRepository::FScopeGuard ScopeGuard{ UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), ASimulationEntity::GetEntityOwner(NamesToEntitiesMap[ParentKey].Get()) };

				const verse::FExecutionContext& Context = verse::FExecutionContext::GetActiveContext();

				FVerseTask& PreloadParentTask = RunningTasks.Emplace_GetRef(PreloadComp->PreloadEntity(Context));
				FVerseTask& PreloadChild1Task = RunningTasks.Emplace_GetRef(PreloadComp->PreloadChild1(Context));
				FVerseTask& PreloadChild2Task = RunningTasks.Emplace_GetRef(PreloadComp->PreloadChild2(Context));

				// When the last child finishes, the others should be done as well
				if (!RunAsyncLoadingWithTestChecks(PreloadChild2Task, Child2Key))
				{
					return;
				}

				if (!RunAsyncLoadingWithTestChecks(PreloadChild1Task, Child1Key, UpdateStateTickMax))
				{
					return;
				}

				RunAsyncLoadingWithTestChecks(PreloadParentTask, ParentKey, UpdateStateTickMax);
			});

			It("Verse.PreloadChildren.BottomUp.BeforeLoadingAny", [this]()
			{
				UContentScopeRepository::FScopeGuard ScopeGuard{ UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), ASimulationEntity::GetEntityOwner(NamesToEntitiesMap[ParentKey].Get()) };

				const verse::FExecutionContext& Context = verse::FExecutionContext::GetActiveContext();

				FVerseTask& PreloadChild2Task = RunningTasks.Emplace_GetRef(PreloadComp->PreloadChild2(Context));
				FVerseTask& PreloadChild1Task = RunningTasks.Emplace_GetRef(PreloadComp->PreloadChild1(Context));
				FVerseTask& PreloadParentTask = RunningTasks.Emplace_GetRef(PreloadComp->PreloadEntity(Context));

				// When the parent finishes, the others should be done as well
				if (!RunAsyncLoadingWithTestChecks(PreloadParentTask, ParentKey))
				{
					return;
				}

				if (!RunAsyncLoadingWithTestChecks(PreloadChild1Task, Child1Key, UpdateStateTickMax))
				{
					return;
				}

				RunAsyncLoadingWithTestChecks(PreloadChild2Task, Child2Key, UpdateStateTickMax);
			});

			It("Verse.PreloadChildren.TopDown.WhileLoading", [this]()
			{
				UContentScopeRepository::FScopeGuard ScopeGuard{ UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), ASimulationEntity::GetEntityOwner(NamesToEntitiesMap[ParentKey].Get()) };

				const verse::FExecutionContext& Context = verse::FExecutionContext::GetActiveContext();

				int32 ParentMaxPreloadTime = MaxLoadTimeLimit;
				FVerseTask& PreloadParentTask = RunningTasks.Emplace_GetRef(PreloadComp->PreloadEntity(Context));

				// If they don't need load, they won't be active
				// (They will be completed instead, which the RunAsyncLoadingWithTestChecks looks for)
				if (bDoAssetsNeedLoad)
				{
					ENTITY_TEST_TRUE(TEXT("Parent Preload Task created and active"), PreloadParentTask.Active().IsSet());
				}

				TickPreload();

				// The parent will be doing most/all of the loading, so just allow a single update tick
				int32 Child1MaxPreloadTime = UpdateStateTickMax;
				FVerseTask* PreloadChild1Task;
				if (bDoAssetsNeedLoad)
				{
					PreloadChild1Task = &(RunningTasks.Emplace_GetRef(PreloadComp->PreloadChild1(Context)));

					// Parents should load its children as well, so if it's completed, so they should be too
					if (PreloadParentTask.Completed().IsSet())
					{
						// Update the child state before checking completed
						if (!RunAsyncLoadingWithTestChecks(*PreloadChild1Task, Child1Key, UpdateStateTickMax))
						{
							return;
						}

						// When we check this again below, it should already be completed (It was updated above)
						Child1MaxPreloadTime = CompletedStateTickMax;
					}
					else if (PreloadChild1Task->Completed().IsSet())
					{
						Child1MaxPreloadTime = CompletedStateTickMax;

						// If child one completed, then so should the parent as they share the same asset
						if (!RunAsyncLoadingWithTestChecks(PreloadParentTask, ParentKey, UpdateStateTickMax))
						{
							return;
						}

						ParentMaxPreloadTime = CompletedStateTickMax;
					}
					else
					{
						ENTITY_TEST_TRUE(TEXT("Child 1 Preload Task active"), PreloadChild1Task->Active().IsSet());
					}
				}
				else
				{
					PreloadChild1Task = &(RunningTasks.Emplace_GetRef(PreloadComp->PreloadChild1(Context)));
				}

				TickPreload();

				// The parent will be doing most/all of the loading, so just allow a single update tick
				int32 Child2MaxPreloadTime = UpdateStateTickMax;
				FVerseTask* PreloadChild2Task;
				if (bDoAssetsNeedLoad)
				{
					PreloadChild2Task = &(RunningTasks.Emplace_GetRef(PreloadComp->PreloadChild2(Context)));

					// If Child 1 is completed so should Child 2
					if (PreloadChild1Task->Completed().IsSet() || PreloadChild2Task->Completed().IsSet())
					{
						// Update the child state before checking completed
						if (!RunAsyncLoadingWithTestChecks(*PreloadChild2Task, Child2Key, UpdateStateTickMax))
						{
							return;
						}

						// When we check this again below, it should already be completed (already updated it above)
						Child2MaxPreloadTime = CompletedStateTickMax;
					}
					else
					{
						ENTITY_TEST_TRUE(TEXT("Child 2 Preload Task active"), PreloadChild2Task->Active().IsSet());
					}
				}
				else
				{
					PreloadChild2Task = &(RunningTasks.Emplace_GetRef(PreloadComp->PreloadChild2(Context)));
				}

				// When the parent finishes, the others should be done as well
				if (!RunAsyncLoadingWithTestChecks(PreloadParentTask, ParentKey, ParentMaxPreloadTime))
				{
					return;
				}

				if (!RunAsyncLoadingWithTestChecks(*PreloadChild1Task, Child1Key, Child1MaxPreloadTime))
				{
					return;
				}

				RunAsyncLoadingWithTestChecks(*PreloadChild2Task, Child2Key, Child2MaxPreloadTime);
			});

			It("Verse.PreloadChildren.BottomUp.WhileLoading", [this]()
			{
				UContentScopeRepository::FScopeGuard ScopeGuard{ UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), ASimulationEntity::GetEntityOwner(NamesToEntitiesMap[ParentKey].Get()) };

				const verse::FExecutionContext& Context = verse::FExecutionContext::GetActiveContext();

				FVerseTask& PreloadChild2Task = RunningTasks.Emplace_GetRef(PreloadComp->PreloadChild2(Context));

				// If they don't need load, they won't be active
				// (They will be completed instead, which the RunAsyncLoadingWithTestChecks looks for)
				if (bDoAssetsNeedLoad)
				{
					ENTITY_TEST_TRUE(TEXT("Child 2 Preload Task running"), PreloadChild2Task.Active().IsSet());
				}

				TickPreload();

				FVerseTask* PreloadChild1Task;
				if (bDoAssetsNeedLoad)
				{
					PreloadChild1Task = &(RunningTasks.Emplace_GetRef(PreloadComp->PreloadChild1(Context)));

					ENTITY_TEST_TRUE(TEXT("Child 1 Preload Task running"), PreloadChild1Task->Active().IsSet());
				}
				else
				{
					PreloadChild1Task = &(RunningTasks.Emplace_GetRef(PreloadComp->PreloadChild1(Context)));
				}

				TickPreload();
				FVerseTask* PreloadParentTask;
				if (bDoAssetsNeedLoad)
				{
					PreloadParentTask = &(RunningTasks.Emplace_GetRef(PreloadComp->PreloadEntity(Context)));

					ENTITY_TEST_TRUE(TEXT("Parent Preload Task running"), PreloadParentTask->Active().IsSet());
				}
				else
				{
					PreloadParentTask = &(RunningTasks.Emplace_GetRef(PreloadComp->PreloadEntity(Context)));
				}

				// When the parent finishes, the others should be done as well
				if (!RunAsyncLoadingWithTestChecks(*PreloadParentTask, ParentKey))
				{
					return;
				}

				if (!RunAsyncLoadingWithTestChecks(*PreloadChild1Task, Child1Key, UpdateStateTickMax))
				{
					return;
				}

				RunAsyncLoadingWithTestChecks(PreloadChild2Task, Child2Key, UpdateStateTickMax);
			});

			It("Verse.PreloadChildren.BottomUp.AfterEachLoaded", [this]()
			{
				UContentScopeRepository::FScopeGuard ScopeGuard{ UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), ASimulationEntity::GetEntityOwner(NamesToEntitiesMap[ParentKey].Get()) };

				const verse::FExecutionContext& Context = verse::FExecutionContext::GetActiveContext();

				FVerseTask& PreloadChild2Task = RunningTasks.Emplace_GetRef(PreloadComp->PreloadChild2(Context));

				if (bDoAssetsNeedLoad)
				{
					ENTITY_TEST_TRUE(TEXT("Child 2 Preload Task running"), PreloadChild2Task.Active().IsSet());
				}

				if (!RunAsyncLoadingWithTestChecks(PreloadChild2Task, Child2Key))
				{
					return;
				}

				FVerseTask& PreloadChild1Task = RunningTasks.Emplace_GetRef(PreloadComp->PreloadChild1(Context));

				// If they don't need load, they won't be active
				// (They will be completed instead, which the RunAsyncLoadingWithTestChecks looks for)
				if (bDoAssetsNeedLoad)
				{
					ENTITY_TEST_TRUE(TEXT("Child 1 Preload Task running"), PreloadChild1Task.Active().IsSet());
				}

				// Check child 2 won't preload again
				FVerseTask& PreloadChild2Task2 = RunningTasks.Emplace_GetRef(PreloadComp->PreloadChild2(Context));
				if (!RunAsyncLoadingWithTestChecks(PreloadChild2Task2, Child2Key, UpdateStateTickMax))
				{
					return;
				}

				if (!RunAsyncLoadingWithTestChecks(PreloadChild1Task, Child1Key))
				{
					return;
				}

				// The Parent and Child 1 share the same asset, so the parent should not need to load anything, just an update tick
				FVerseTask& PreloadParentTask = RunningTasks.Emplace_GetRef(PreloadComp->PreloadEntity(Context));
				RunAsyncLoadingWithTestChecks(PreloadParentTask, ParentKey, UpdateStateTickMax);
			});

			// All tests run the GC after, but we want these to do both
			Describe({ "GC.AfterPreload", "GC.DuringPreload" }, [this](const int32 Iterator)
			{
				BeforeEach([this, Iterator]()
				{
					bGCDuringLoad = Iterator > 0;
				});

				AfterEach([this]()
				{
					bGCDuringLoad = false; // Reset this just in case
				});

				It("Basic", [this]()
				{
					if (!bDoAssetsNeedLoad)
					{
						AddInfo("Skipping GC tests, they require the assets to not already be loaded");
						return;
					}

					TStrongObjectPtr<verse::entity> ParentEntity = NamesToEntitiesMap[ParentKey].Pin();
					TStrongObjectPtr<verse::entity> Child1Entity = NamesToEntitiesMap[Child1Key].Pin();
					TStrongObjectPtr<verse::entity> Child2Entity = NamesToEntitiesMap[Child2Key].Pin();
					if (!RunNativeTests(ParentEntity.Get(), nullptr))
					{
						return;
					}

					TArray<FSoftObjectPath> AssetPaths;
					GetAssetPaths(ParentEntity.Get(), verse::Assets::EReferencedAssetsFlags::SkipClientOnly, AssetPaths);
					ENTITY_TEST_EQUAL(TEXT("There should be 3 referenced assets, one for each entity"), AssetPaths.Num(), 3); // Parent, Child1, Child2

					for (const FSoftObjectPath& AssetPath : AssetPaths)
					{
						TestNotNull(FString::Format(TEXT("Resolving object for Asset {0}"), { AssetPath.ToString() }), AssetPath.ResolveObject());
					}
				});

				It("EntityCleanup", [this]()
				{
					if (!bDoAssetsNeedLoad)
					{
						AddInfo("Skipping GC tests, they require the assets to not already be loaded");
						return;
					}

					// All the entities should be destroyed when the parent is
					auto DestructionFunction = [this]()
					{
						for (auto& [Name, OldEntity] : NamesToEntitiesMap)
						{
							FEntityTestHelpers::RemoveTedsEntityData(OldEntity.Get());
							FEntityAutomationAccess::Shutdown(OldEntity.Get(), World);
						}
						NamesToEntitiesMap.Reset();
					};

					RunNativeTests(NamesToEntitiesMap[ParentKey].Get(), DestructionFunction);
				});

				It("ComponentCleanup", [this]()
				{
					if (!bDoAssetsNeedLoad)
					{
						AddInfo("Skipping GC tests, they require the assets to not already be loaded");
						return;
					}

					auto DestructionFunction = [this]()
					{
						verse::entity* ChildEntity2 = NamesToEntitiesMap[Child2Key].Get();
						verse::component* Component = ChildEntity2->GetComponents()[0];
						FEntityAutomationAccess::RemoveComponent(ChildEntity2, Component);
					};

					TStrongObjectPtr<verse::entity> ParentEntity = NamesToEntitiesMap[ParentKey].Pin();
					TStrongObjectPtr<verse::entity> ChildEntity1 = NamesToEntitiesMap[Child1Key].Pin();
					TStrongObjectPtr<verse::entity> ChildEntity2 = NamesToEntitiesMap[Child2Key].Pin();
					RunNativeTests(ChildEntity2.Get(), DestructionFunction);
				});
			});
		});
	}
#undef RunNativeTests
#undef RunAsyncLoadingWithTestChecks
#undef LINE_STRING

} // FEntityComponentTest

#endif // WITH_AUTOMATION_WORKER

#undef LOCTEXT_NAMESPACE
