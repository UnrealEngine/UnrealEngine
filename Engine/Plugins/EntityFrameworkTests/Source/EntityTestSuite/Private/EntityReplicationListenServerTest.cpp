// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Component.h"
#include "Entity.h"
#include "EntityTestUtils.h"
#include "ReplicationEntityComponent.h"
#include "SceneGraphUtil.h"
#include "SimulationEntity.h"

#include "Engine/GameInstance.h"
#include "Engine/World.h"

#include "Iris/ReplicationSystem/ObjectReplicationBridge.h"

#include "Misc/AutomationTest.h"

#include "Tests/NetTestHelpers.h"

#if WITH_EDITOR
#if WITH_AUTOMATION_WORKER

namespace FEntityTest
{

/**
 * Tests a few problems when a standalone instance transforms into a listen server.
 * Note that the listen server flow for SceneGraph is not fully vetted so some problems should be expected in it.
 */
BEGIN_DEFINE_SPEC(FEntityReplicationListenServerFixture, "SceneGraph.Replication(EditorOnly).Basic.ListenServer", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	// Declared before the world instance so it is destroyed after it, since that teardown clears GWorld.
	TUniquePtr<UE::Net::FScopedNetTestPIERestoration> PIERestoration;
	TUniquePtr<FSetupEntityNetTests> SetupNetTests;
	TUniquePtr<UE::Net::FTestWorldInstance> StandaloneInstance;

END_DEFINE_SPEC(FEntityReplicationListenServerFixture)


void FEntityReplicationListenServerFixture::Define()
{
	BeforeEach([this]()
	{
		PIERestoration = MakeUnique<UE::Net::FScopedNetTestPIERestoration>();

		SetupNetTests = MakeUnique<FSetupEntityNetTests>(EReplicationSystem::Iris);
		SetupNetTests->BeforeEach();
	});

	AfterEach([this]()
	{
		StandaloneInstance.Reset();
		SetupNetTests->AfterEach();
		SetupNetTests.Reset();
		PIERestoration.Reset();
	});

	It("Validate Components Created While Standalone", [this]()
	{
		// Loaded here rather than in BeforeEach: the spec ticks between the two, and the late replication
		// paths that run on a tick change the state these checks look at.
		StandaloneInstance = MakeUnique<UE::Net::FTestWorldInstance>(UE::Net::FTestWorldInstance::CreateStandalone(TEXT("/Engine/Maps/Entry"), UE::Net::FTestWorldEngineParams(EReplicationSystem::Iris)));

		UWorld* StandaloneWorld = StandaloneInstance->GetWorld();
		ENTITY_TEST_NOT_NULL(TEXT("Standalone world should exist"), StandaloneWorld);
		ENTITY_TEST_TRUE(TEXT("Standalone world net mode should be standalone"), StandaloneWorld->GetNetMode() == NM_Standalone);

		verse::simulation_entity* StandaloneSimulation = ASimulationEntity::GetRootSimulationEntity(StandaloneWorld);

		ENTITY_TEST_NOT_NULL(TEXT("Standalone world has a root simulation entity"), StandaloneSimulation);

		// The root simulation entity is constructed with one so a client can build its stable ActorReplicator up front.
		ENTITY_TEST_NOT_NULL(TEXT("Standalone simulation already has a replication component"), StandaloneSimulation->GetComponentByType<verse::replication_component>());

		verse::test_component* TestComponent = UE::SceneGraphAPI::CreateComponent<verse::test_component>(StandaloneSimulation);
		ENTITY_TEST_NOT_NULL(TEXT("Test component was created while standalone"), TestComponent);

		verse::entity* ChildEntity = UE::SceneGraphAPI::CreateEntity(StandaloneSimulation);

		verse::test_component* ChildTestComponent = UE::SceneGraphAPI::CreateComponent<verse::test_component>(ChildEntity);
		ENTITY_TEST_NOT_NULL(TEXT("Child test component was created while standalone"), ChildTestComponent);
		ENTITY_TEST_NULL(TEXT("Child entity has no replication component while standalone"), ChildEntity->GetComponentByType<verse::replication_component>());

		TArray<verse::component*> NetworkedComponents;
		for (TNonNullPtr<verse::component> Component : StandaloneSimulation->GetComponents())
		{
			if (Component->IsSupportedForNetworking() && !Component->IsA<verse::replication_component>())
			{
				NetworkedComponents.Emplace(Component);
			}
		}

		ENTITY_TEST_FALSE(TEXT("Root simulation entity has networked components to check"), NetworkedComponents.IsEmpty());

		UGameInstance* GameInstance = StandaloneWorld->GetGameInstance();
		ENTITY_TEST_NOT_NULL(TEXT("Standalone world has a game instance"), GameInstance);

		const bool bListenStarted = GameInstance->EnableListenServer(true);
		ENTITY_TEST_TRUE(TEXT("Standalone world starts listening"), bListenStarted);
		ENTITY_TEST_TRUE(TEXT("Listening world net mode should be listen server"), StandaloneWorld->GetNetMode() == NM_ListenServer);

		verse::replication_component* ReplicationComponent = StandaloneSimulation->GetComponentByType<verse::replication_component>();
		ENTITY_TEST_NOT_NULL(TEXT("Root simulation entity has a replication component"), ReplicationComponent);

		verse::replication_component* ChildReplicationComponent = ChildEntity->GetComponentByType<verse::replication_component>();
		ENTITY_TEST_NOT_NULL(TEXT("Child entity gained a replication component once listening"), ChildReplicationComponent);
		ENTITY_TEST_TRUE(TEXT("Child test component was registered for replication"), ChildReplicationComponent->GetReplicatedSubObjects().IsRegistered(ChildTestComponent));

		const UE::Net::FTestWorldInstance::FContext Context = StandaloneInstance->GetTestContext();
		ENTITY_TEST_TRUE(TEXT("Listening world has a replication system and bridge"), Context.IsValid());

		// Registering a subobject and handing it to Iris are separate steps, so assert both.
		for (verse::component* Component : NetworkedComponents)
		{
			if (!ReplicationComponent->GetReplicatedSubObjects().IsRegistered(Component))
			{
				AddError(FString::Printf(TEXT("Component '%s' was not registered for replication"), *GetNameSafe(Component)));
			}

			if (Context.IsValid() && !Context.IrisRepBridge->GetReplicatedRefHandle(Component).IsValid())
			{
				AddError(FString::Printf(TEXT("Component '%s' was registered but never handed to Iris"), *GetNameSafe(Component)));
			}
		}

		if (Context.IsValid())
		{
			ENTITY_TEST_TRUE(TEXT("Child entity is replicating"), Context.IrisRepBridge->GetReplicatedRefHandle(ChildEntity).IsValid());
			ENTITY_TEST_TRUE(TEXT("Child test component is replicating"), Context.IrisRepBridge->GetReplicatedRefHandle(ChildTestComponent).IsValid());
		}
	});
}

}

#endif // WITH_AUTOMATION_WORKER
#endif // WITH_EDITOR
