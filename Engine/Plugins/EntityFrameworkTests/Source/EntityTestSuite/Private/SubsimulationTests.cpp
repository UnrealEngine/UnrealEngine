// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Needed here for the WITH_AUTOMATION_WORKER define
#include "Misc/AutomationTest.h"

#if WITH_EDITOR
#if WITH_AUTOMATION_WORKER
#include "Entity.h"
#include "EntityReplicationTestClasses.h"
#include "EntityTestUtils.h"
#include "EntityVerseEngineSubsystem.h"
#include "ReplicationEntityComponent.h"
#include "SubsimulationTestClasses.h"
#include "TransformEntityComponent.h"
#include "Utils/ContentScopeRepository.h"

namespace FEntityTest
{
BEGIN_DEFINE_SPEC(FEntityReplication_NestedSimulations, "SceneGraph.Replication(EditorOnly)", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

#define LINE_STRING "LINE: " UE_STRINGIZE(__LINE__)

	void FinishTestBasicSetup();

	FSetupEntityNetTests SetupNetTests;
	TSharedPtr<UE::Net::FTestWorlds> TestWorld;
	uint32 ClientId = 0;

	UE::Net::FTestWorldInstance::FContext ServerContext;
	UE::Net::FTestWorldInstance::FContext ClientContext;

	struct FTestEntity
	{
		// Strong ptr so they are not GC'ed when a new client connects
		TStrongObjectPtr<verse::entity> Entity = nullptr;
		TStrongObjectPtr<verse::test_stable_component> StableComponent = nullptr;
		TStrongObjectPtr<verse::test_replication_component> DynamicComponent = nullptr;
		TStrongObjectPtr<verse::transform_component> TransformComponent = nullptr;
	};

	struct FServerClientEntity
	{
		FTestEntity Server;
		FTestEntity Client;
	};

	struct FTestTask
	{
		FVerseTask Task;
		int32 Increment;
	};

	TStrongObjectPtr<verse::entity> CreateStableSimEntity(UObject* Outer, FName Name)
	{
		verse::simulation_entity* NewSimEntity = NewObject<verse::simulation_entity>(Outer, Name);
		NewSimEntity->ForceNetStable();
		return TStrongObjectPtr<verse::simulation_entity>{ NewSimEntity };
	}

	bool CreateDynamicSim(FServerClientEntity& DynamicServerClientEntity, verse::entity* ServerDynamicSimParent, verse::entity* ClientDynamicSimParent, const FString& CallingLine)
	{
		// NOTE: Using the UTests so they return from the function

		// Setup for the dynamic sim prefab
		// Only dynamic entities are valid for destruction right now
		verse::entity* NewServerEntity = nullptr;
		{
			NewServerEntity = NewObject<verse::simulation_entity>(ServerDynamicSimParent);
			UTEST_NOT_NULL(*FString::Format(TEXT("DynamicServerEntity must exist {0}"), { CallingLine }), NewServerEntity);

			DynamicServerClientEntity.Server.DynamicComponent = TStrongObjectPtr<verse::test_replication_component>{ NewServerEntity->GetOrCreateComponentByType<verse::test_replication_component>() };
			UTEST_NOT_NULL(*FString::Format(TEXT("DynamicServerEntity must have a replication component {0}"), { CallingLine }), DynamicServerClientEntity.Server.DynamicComponent.Get());

			ServerDynamicSimParent->AddEntities({ NewServerEntity });
			UTEST_TRUE(*FString::Format(TEXT("DynamicServerEntity must be simulating {0}"), { CallingLine }), NewServerEntity->IsSimulating());

			UTEST_TRUE(*FString::Format(TEXT("DynamicServerEntity's parent is set correctly {0}"), { CallingLine }), NewServerEntity->GetParentNative() == ServerDynamicSimParent);

			DynamicServerClientEntity.Server.Entity = TStrongObjectPtr<verse::entity>{ NewServerEntity };
		}

		TestWorld->TickAll();

		// Test the dynamic entity on the client
		{
			verse::entity* NewClientEntity = Cast<verse::entity>(TestWorld->FindReplicatedObjectOnClient(NewServerEntity, ClientId));
			UTEST_NOT_NULL(*FString::Format(TEXT("DynamicClientEntity was found on the client {0}"), { CallingLine }), NewClientEntity);

			UTEST_TRUE(*FString::Format(TEXT("DynamicClientEntity is parented correctly {0}"), { CallingLine }), NewClientEntity->GetParentNative() == ClientDynamicSimParent);

			DynamicServerClientEntity.Client.Entity = TStrongObjectPtr<verse::entity>{ NewClientEntity };
			DynamicServerClientEntity.Client.DynamicComponent = TStrongObjectPtr<verse::test_replication_component>{ NewClientEntity->GetComponentByType<verse::test_replication_component>() };
			UTEST_NOT_NULL(*FString::Format(TEXT("DynamicClientEntity should have a test rep component {0}"), { CallingLine }), DynamicServerClientEntity.Client.DynamicComponent.Get());

			UTEST_TRUE(*FString::Format(TEXT("Is the DynamicClientEntity in the scene {0}"), { CallingLine }), DynamicServerClientEntity.Client.DynamicComponent->IsInScene().IsSet());
		}

		return true;
	}

	bool CreateDynamicTestSim(FServerClientEntity& DynamicServerClientEntity, verse::entity* ServerDynamicSimParent, verse::entity* ClientDynamicSimParent, const FString& CallingLine)
	{
		// NOTE: Using the UTests so they return from the function

		// Setup for the dynamic sim prefab
		verse::test_sim_entity* NewServerEntity = nullptr;
		{
			NewServerEntity = CastChecked<verse::test_sim_entity>(NewObject<verse::test_sim_entity>(ServerDynamicSimParent));
			UTEST_NOT_NULL(*FString::Format(TEXT("DynamicServerTestSim must exist {0}"), { CallingLine }), NewServerEntity);

			DynamicServerClientEntity.Server.DynamicComponent = TStrongObjectPtr<verse::test_replication_component>{ NewServerEntity->GetOrCreateComponentByType<verse::test_replication_component>() };
			UTEST_NOT_NULL(*FString::Format(TEXT("DynamicServerTestSim must have a replication component {0}"), { CallingLine }), DynamicServerClientEntity.Server.DynamicComponent.Get());

			ServerDynamicSimParent->AddEntities({ NewServerEntity });
			UTEST_TRUE(*FString::Format(TEXT("DynamicServerTestSim must be simulating {0}"), { CallingLine }), NewServerEntity->IsSimulating());

			UTEST_TRUE(*FString::Format(TEXT("DynamicServerTestSim's parent is set correctly {0}"), { CallingLine }), NewServerEntity->GetParentNative() == ServerDynamicSimParent);

			// TODO FORT-1062534: Once the code goes in for this flow, uncomment and replace the line below it
			/*auto ScopeGuard = MakeContentScopeGuard(UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), Cast<verse::entity>(NewServerEntity));*/
			UContentScopeRepository::FScopeGuard ScopeGuard{ UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), ASimulationEntity::GetEntityOwner(NewServerEntity) };

			FTestTask& TestTask = TestTasks.Emplace(NewServerEntity, FTestTask{});

			// Start the task so we can make sure they are destroyed when the sim ends
			NewServerEntity->Increment = &(TestTask.Increment);
			TestTask.Task = NewServerEntity->RunningTask(verse::FExecutionContext::GetActiveContext());
			UTEST_TRUE(*FString::Format(TEXT("DynamicServer Task is running {0}"), { CallingLine }), TestTask.Task.IsValid() && TestTask.Task.Active().IsSet());

			DynamicServerClientEntity.Server.Entity = TStrongObjectPtr<verse::entity>{ NewServerEntity };
		}

		TestWorld->TickAll();

		// Test the dynamic entity on the client
		{
			verse::entity* NewClientEntity = Cast<verse::entity>(TestWorld->FindReplicatedObjectOnClient(NewServerEntity, ClientId));
			UTEST_NOT_NULL(*FString::Format(TEXT("DynamicClientEntity was found on the client {0}"), { CallingLine }), NewClientEntity);

			UTEST_TRUE(*FString::Format(TEXT("DynamicClientEntity is parented correctly {0}"), { CallingLine }), NewClientEntity->GetParentNative() == ClientDynamicSimParent);

			DynamicServerClientEntity.Client.Entity = TStrongObjectPtr<verse::entity>{ NewClientEntity };
			DynamicServerClientEntity.Client.DynamicComponent = TStrongObjectPtr<verse::test_replication_component>{ NewClientEntity->GetComponentByType<verse::test_replication_component>() };
			UTEST_NOT_NULL(*FString::Format(TEXT("DynamicClientEntity should have a test rep component {0}"), { CallingLine }), DynamicServerClientEntity.Client.DynamicComponent.Get());

			UTEST_TRUE(*FString::Format(TEXT("Is the DynamicClientEntity in the scene {0}"), { CallingLine }), DynamicServerClientEntity.Client.DynamicComponent->IsInScene().IsSet());
		}

		return true;
	}

	bool CreateTestTaskEntity(FServerClientEntity& ServerClientEntity, verse::entity* ServerTestEntityParent, verse::entity* ClientTestEntityParent, const FString& CallingLine)
	{
		// NOTE: Using the UTests so they return a bool from the function

		// Startup test_task_entity server entity
		verse::test_task_entity* NewServerEntity = nullptr;
		{
			NewServerEntity = NewObject<verse::test_task_entity>(ServerTestEntityParent);
			UTEST_NOT_NULL(*FString::Format(TEXT("ServerEntity must exist {0}"), { CallingLine }), NewServerEntity);

			ServerClientEntity.Server.DynamicComponent = TStrongObjectPtr<verse::test_replication_component>{ NewServerEntity->GetOrCreateComponentByType<verse::test_replication_component>() };
			UTEST_NOT_NULL(*FString::Format(TEXT("ServerEntity must have a replication component {0}"), { CallingLine }), ServerClientEntity.Server.DynamicComponent.Get());

			ServerTestEntityParent->AddEntities({ NewServerEntity });
			UTEST_TRUE(*FString::Format(TEXT("ServerEntity must be simulating {0}"), { CallingLine }), NewServerEntity->IsSimulating());

			UTEST_TRUE(*FString::Format(TEXT("ServerEntity's parent is set correctly {0}"), { CallingLine }), NewServerEntity->GetParentNative() == ServerTestEntityParent);

			// TODO FORT-1062534: Once the code goes in for this flow, uncomment and replace the line below it
			/*auto ScopeGuard = MakeContentScopeGuard(UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), Cast<verse::entity>(NewServerEntity));*/
			UContentScopeRepository::FScopeGuard ScopeGuard{ UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), ASimulationEntity::GetEntityOwner(NewServerEntity) };

			FTestTask& TestTask = TestTasks.Emplace(NewServerEntity, FTestTask{});

			// Start the task so we can make sure they are destroyed when the sim ends
			NewServerEntity->Increment = &(TestTask.Increment);
			TestTask.Task = NewServerEntity->RunningTask(verse::FExecutionContext::GetActiveContext());
			UTEST_TRUE(*FString::Format(TEXT("Server TestTaskEntity is running {0}"), { CallingLine }), TestTask.Task.IsValid() && TestTask.Task.Active().IsSet());

			ServerClientEntity.Server.Entity = TStrongObjectPtr<verse::entity>{ NewServerEntity };
		}

		TestWorld->TickAll();

		// Test the entity on the client
		{
			verse::entity* NewClientEntity = Cast<verse::entity>(TestWorld->FindReplicatedObjectOnClient(NewServerEntity, ClientId));
			UTEST_NOT_NULL(*FString::Format(TEXT("ClientEntity was not found on the client {0}"), { CallingLine }), NewClientEntity);

			UTEST_TRUE(*FString::Format(TEXT("ClientEntity is parented correctly {0}"), { CallingLine }), NewClientEntity->GetParentNative() == ClientTestEntityParent);

			ServerClientEntity.Client.Entity = TStrongObjectPtr<verse::entity>{ NewClientEntity };
			ServerClientEntity.Client.DynamicComponent = TStrongObjectPtr<verse::test_replication_component>{ NewClientEntity->GetComponentByType<verse::test_replication_component>() };
			UTEST_NOT_NULL(*FString::Format(TEXT("ClientEntity should have a test rep component {0}"), { CallingLine }), ServerClientEntity.Client.DynamicComponent.Get());

			UTEST_TRUE(*FString::Format(TEXT("Is the ClientEntity in the scene {0}"), { CallingLine }), ServerClientEntity.Client.DynamicComponent->IsInScene().IsSet());
		}

		return true;
	}

	bool CreateBasicEntity(FServerClientEntity& BasicEntity, verse::entity* ServerParent, verse::entity* ClientParent, const FString& CallingLine)
	{
		// NOTE: Using the UTests so they return a bool from the function

		verse::entity* NewServerEntity = nullptr;
		{
			NewServerEntity = NewObject<verse::entity>(ServerParent);
			UTEST_NOT_NULL(*FString::Format(TEXT("The new server entity must exist {0}"), { CallingLine }), NewServerEntity);

			BasicEntity.Server.DynamicComponent = TStrongObjectPtr<verse::test_replication_component>{ NewServerEntity->GetOrCreateComponentByType<verse::test_replication_component>() };
			UTEST_NOT_NULL(*FString::Format(TEXT("The new server entity must have a replication component {0}"), { CallingLine }), BasicEntity.Server.DynamicComponent.Get());

			ServerParent->AddEntities({ NewServerEntity });
			UTEST_TRUE(*FString::Format(TEXT("The new server entity must be simulating {0}"), { CallingLine }), NewServerEntity->IsSimulating());

			UTEST_TRUE(*FString::Format(TEXT("The new server entity's parent is set correctly {0}"), { CallingLine }), NewServerEntity->GetParentNative() == ServerParent);

			BasicEntity.Server.Entity = TStrongObjectPtr<verse::entity>{ NewServerEntity };
		}

		TestWorld->TickAll();

		{
			verse::entity* NewClientEntity = TestWorld->FindReplicatedObjectOnClient(NewServerEntity, ClientId);
			UTEST_NOT_NULL(*FString::Format(TEXT("The new client entity must exist {0}"), { CallingLine }), NewClientEntity);

			UTEST_TRUE(*FString::Format(TEXT("The new client entity is parented correctly {0}"), { CallingLine }), NewClientEntity->GetParentNative() == ClientParent);

			BasicEntity.Client.Entity = TStrongObjectPtr<verse::entity>{ NewClientEntity };
			BasicEntity.Client.DynamicComponent = TStrongObjectPtr<verse::test_replication_component>{ NewClientEntity->GetComponentByType<verse::test_replication_component>() };
			UTEST_NOT_NULL(*FString::Format(TEXT("The new client entity should have a test rep component {0}"), { CallingLine }), BasicEntity.Client.DynamicComponent.Get());

			UTEST_TRUE(*FString::Format(TEXT("The new client entity is in the scene {0}"), { CallingLine }), BasicEntity.Client.DynamicComponent->IsInScene().IsSet());
		}

		return true;
	}

	bool RemoveParentAndCheckResult(const TArray<int32>& EntitiesToCheck, verse::entity* ParentEntity, const FString& CallingLine)
	{
		// NOTE: Using the UTests so they return a bool from the function

		TArray<int32> CurrentIncrementValues;
		CurrentIncrementValues.Reserve(EntitiesToCheck.Num());

		for (const int32 EntityIndex : EntitiesToCheck)
		{
			if (const FTestTask* TestTask = TestTasks.Find(Entities[EntityIndex].Server.Entity.Get()))
			{
				UTEST_TRUE(*FString::Format(TEXT("TestTask at EntityIndex {0} is running {1}"), { EntityIndex, CallingLine }), TestTask->Increment > 0);
				CurrentIncrementValues.Emplace(TestTask->Increment);
			}
		}

		// Destroy the parent, should destroy all children and verse tasks on both client and server!
		// Will also make sure a dynamic sim having its parent removed also works
		UTEST_TRUE(*FString::Format(TEXT("Succeeded in removing parent {0}"), { CallingLine }), ParentEntity->RemoveFromParentNative());

		TestWorld->TickAll();

		// Make sure all the entities are gone
		for (const int32 EntityIndex : EntitiesToCheck)
		{
			FServerClientEntity& ServerClientEntity = Entities[EntityIndex];
			UTEST_FALSE(*FString::Format(TEXT("Is the ServerEntity at EntityIndex {0} still in the scene {1}"), { EntityIndex, CallingLine }), ServerClientEntity.Server.DynamicComponent->IsInScene().IsSet());
			UTEST_FALSE(*FString::Format(TEXT("Is the ClientEntity at EntityIndex {0} still in the scene {1}"), { EntityIndex, CallingLine }), ServerClientEntity.Client.DynamicComponent->IsInScene().IsSet());
		}

		TestWorld->TickAll();

		// The increment value should not have changed and the task not be active
		int32 TaskIndex = 0;
		for (const int32 EntityIndex : EntitiesToCheck)
		{
			if (const FTestTask* TestTask = TestTasks.Find(Entities[EntityIndex].Server.Entity.Get()))
			{
				UTEST_TRUE(*FString::Format(TEXT("TestTask at EntityIndex {0} should not be running {1}"), { EntityIndex, CallingLine }), TestTask->Increment == CurrentIncrementValues[TaskIndex]);

				UTEST_FALSE(*FString::Format(TEXT("TestTask at EntityIndex {0} should not be active {1}"), { EntityIndex, CallingLine }), TestTask->Task.Active().IsSet());

				++TaskIndex;
			}
		}

		return true;
	}

	bool CheckEntitiesStillRunning(const TArray<int32>& EntitiesToCheck, const FString& CallingLine)
	{
		// NOTE: Using the UTests so they return a bool from the function

		TArray<int32> CurrentIncrementValues;
		CurrentIncrementValues.Reserve(EntitiesToCheck.Num());

		for (const int32 EntityIndex : EntitiesToCheck)
		{
			if (const FTestTask* TestTask = TestTasks.Find(Entities[EntityIndex].Server.Entity.Get()))
			{
				UTEST_TRUE(*FString::Format(TEXT("TestTask at EntityIndex {0} is running {1}"), { EntityIndex, CallingLine }), TestTask->Increment > 0);
				CurrentIncrementValues.Emplace(TestTask->Increment);
			}
		}

		TestWorld->TickAll();

		// Make sure all the entities are still there
		for (const int32 EntityIndex : EntitiesToCheck)
		{
			FServerClientEntity& ServerClientEntity = Entities[EntityIndex];
			UTEST_TRUE(*FString::Format(TEXT("Is the ServerEntity at EntityIndex {0} still in the scene {1}"), { EntityIndex, CallingLine }), ServerClientEntity.Server.DynamicComponent->IsInScene().IsSet());
			UTEST_TRUE(*FString::Format(TEXT("Is the ClientEntity at EntityIndex {0} still in the scene {1}"), { EntityIndex, CallingLine }), ServerClientEntity.Client.DynamicComponent->IsInScene().IsSet());
		}

		TestWorld->TickAll();

		// The increment value should have changed and the task is active
		int32 TaskIndex = 0;
		for (const int32 EntityIndex : EntitiesToCheck)
		{
			if (const FTestTask* TestTask = TestTasks.Find(Entities[EntityIndex].Server.Entity.Get()))
			{
				UTEST_TRUE(*FString::Format(TEXT("TestTask at EntityIndex {0} should be running {1}"), { EntityIndex, CallingLine }), TestTask->Increment > CurrentIncrementValues[TaskIndex]);

				UTEST_TRUE(*FString::Format(TEXT("TestTask at EntityIndex {0} should be active {1}"), { EntityIndex, CallingLine }), TestTask->Task.Active().IsSet());

				++TaskIndex;
			}
		}

		return true;
	}

	TArray<FServerClientEntity> Entities;
	TMap<const verse::entity*, FTestTask> TestTasks; // Key is the task parent

	const FName BaseSimEntityName = TEXT("BaseSimEntity");
	const FName NestedSimEntityName = TEXT("NestedSimEntity");
	const FName BaseSimStableComponentName = TEXT("BaseSimComponent");
	const FName NestedSimStableComponentName = TEXT("NestedSimComponent");

	verse::simulation_entity* ServerRootSim = nullptr;
	verse::simulation_entity* ClientRootSim = nullptr;

	FTestEntity ServerBaseSimEntity;
	FTestEntity ServerNestedSimEntity;
	FTestEntity ClientBaseSimEntity;
	FTestEntity ClientNestedSimEntity;

	APawn* ServerPawn = nullptr;

END_DEFINE_SPEC(FEntityReplication_NestedSimulations)

void FEntityReplication_NestedSimulations::FinishTestBasicSetup()
{
	/* Connect a client */
	ClientId = TestWorld->ConnectNewClient();
	ClientContext = TestWorld->GetClientContext(ClientId);

	TestWorld->TickAll();

	/* Make sure the client entity was correctly bound */
	{
		verse::simulation_entity* FoundEntity = TestWorld->FindReplicatedObjectOnClient<verse::simulation_entity>(Cast<verse::simulation_entity>(ServerBaseSimEntity.Entity.Get()), ClientId);
		ENTITY_TEST_NOT_NULL(TEXT("Root entity should be replicated on the client"), FoundEntity);
		ENTITY_TEST_TRUE(TEXT("Client ReplicationSystem should bind the root entity correctly"), FoundEntity == ClientBaseSimEntity.Entity.Get());
	}

	/* Make sure the stable component was correctly bound */
	{
		verse::test_stable_component* FoundComponent = TestWorld->FindReplicatedObjectOnClient<verse::test_stable_component>(ServerBaseSimEntity.StableComponent.Get(), ClientId);
		ENTITY_TEST_NOT_NULL(TEXT("Root component should be replicated on the client"), FoundComponent);
		ENTITY_TEST_TRUE(TEXT("Client ReplicationSystem should bind the stable component correctly"), FoundComponent == ClientBaseSimEntity.StableComponent.Get());
	}

	/* Find the dynamic transform component */
	{
		ClientBaseSimEntity.TransformComponent = TStrongObjectPtr<verse::transform_component>{ ClientBaseSimEntity.Entity->GetComponentByType<verse::transform_component>() };
		ENTITY_TEST_NOT_NULL(TEXT("Client entity has a transform component"), ClientBaseSimEntity.TransformComponent.Get());
		ENTITY_TEST_TRUE(TEXT("Transform component matches the server one"), ClientBaseSimEntity.TransformComponent.Get() == TestWorld->FindReplicatedObjectOnClient(ServerBaseSimEntity.TransformComponent.Get(), ClientId));
	}

	/* Find the dynamic test component */
	{
		ClientBaseSimEntity.DynamicComponent = TStrongObjectPtr<verse::test_replication_component>{ ClientBaseSimEntity.Entity->GetComponentByType<verse::test_replication_component>() };
		ENTITY_TEST_NOT_NULL(TEXT("Client entity has a dynamic test component"), ClientBaseSimEntity.DynamicComponent.Get());
		ENTITY_TEST_TRUE(TEXT("Dynamic component matches the server one"), ClientBaseSimEntity.DynamicComponent.Get() == TestWorld->FindReplicatedObjectOnClient(ServerBaseSimEntity.DynamicComponent.Get(), ClientId));
	}
}

void FEntityReplication_NestedSimulations::Define()
{
	BeforeEach([this]()
	{
		SetupNetTests.BeforeEach();

		// Set up server World
		TestWorld = MakeShared<UE::Net::FTestWorlds, ESPMode::ThreadSafe>(EReplicationSystem::Iris);
		TestWorld->SetDescription(GetTestFullName());
		UE::Net::FTestWorlds* TestPtr = TestWorld.Get();
		SetupNetTests.OnTestWorldCreated(*TestPtr);

		ServerContext = TestWorld->Server.GetTestContext();

		// Change the netdriver relevant timeout from 5secs to 1 frame.
		ServerContext.NetDriver->RelevantTimeout = TestWorld->GetTickDeltaSeconds();
	});

	AfterEach([this]()
	{
		for (FServerClientEntity& ServerClientEntity : Entities)
		{
			if (ServerClientEntity.Server.Entity)
			{
				verse::entity* Entity = ServerClientEntity.Server.Entity.Get();
				FTestTask* TestTask = TestTasks.Find(Entity);
				if (TestTask && TestTask->Task.Active())
				{
					if (verse::test_task_entity* TestTaskEntity = Cast<verse::test_task_entity>(Entity))
					{
						TestTaskEntity->bShouldStopTask = true; // Stop the task just in case (Will get used on the next TickAll below if the Cancel fails for some reason)
					}
					else if (verse::test_sim_entity* TestSimEntity = Cast<verse::test_sim_entity>(Entity))
					{
						TestSimEntity->bShouldStopTask = true; // Stop the task just in case (Will get used on the next TickAll below if the Cancel fails for some reason)
					}

					TSharedRef<verse::FContentScope> ContentScope = verse::MakeContentScope(Entity);
					verse::FContentScopeGuard ContentScopeGuard{ ContentScope };

					TestTask->Task.Cancel(verse::FExecutionContext::GetActiveContext());
				}

				Entity->RemoveFromParent();
				FEntityTestHelpers::RemoveTedsEntityData(Entity);
			}
		}
		
		Entities.Empty();
		TestTasks.Empty();

		if (ServerBaseSimEntity.Entity)
		{
			ServerBaseSimEntity.Entity->RemoveFromParent();
			FEntityTestHelpers::RemoveTedsEntityData(ServerBaseSimEntity.Entity.Get());
			ServerBaseSimEntity = {};
		}

		ServerNestedSimEntity = {};

		if (ClientBaseSimEntity.Entity)
		{
			ClientBaseSimEntity.Entity->RemoveFromParent();
			FEntityTestHelpers::RemoveTedsEntityData(ClientBaseSimEntity.Entity.Get());
			ClientBaseSimEntity = {};
		}

		ClientNestedSimEntity = {};

		if (TestWorld.Get())
		{
			TestWorld->TickAll();
		}

		TestWorld = nullptr;

		SetupNetTests.AfterEach();
	});

	Describe("Simulation Entities", [this]()
	{
		Describe("Parenting Tests", [this]()
		{
			BeforeEach([this]()
			{
				ServerRootSim = ASimulationEntity::GetRootSimulationEntity(ServerContext.World);
				ENTITY_REQUIRES(ServerRootSim);
			});

			It("Both base and nested sim are stable, initial outer matches final parent", [this]()
			{
				using namespace UE::Net;

				// Create server root entity
				{
					ServerBaseSimEntity.Entity = CreateStableSimEntity(ServerRootSim, BaseSimEntityName);
					ServerBaseSimEntity.StableComponent = TStrongObjectPtr<verse::test_stable_component>{ NewObject<verse::test_stable_component>(ServerBaseSimEntity.Entity.Get(), BaseSimStableComponentName) };
					ServerBaseSimEntity.Entity->AddComponents({ ServerBaseSimEntity.StableComponent.Get() });
					ServerBaseSimEntity.TransformComponent = TStrongObjectPtr<verse::transform_component>{ ServerBaseSimEntity.Entity->CreateComponentNative<verse::transform_component>() }; // not stable
					ServerBaseSimEntity.DynamicComponent = TStrongObjectPtr<verse::test_replication_component>{ ServerBaseSimEntity.Entity->CreateComponentNative<verse::test_replication_component>() };

					ServerRootSim->AddEntitiesNative({ ServerBaseSimEntity.Entity.Get() });
				}

				// Create nested server root entity
				{
					ServerNestedSimEntity.Entity = CreateStableSimEntity(ServerBaseSimEntity.Entity.Get(), NestedSimEntityName);
					ServerNestedSimEntity.StableComponent = TStrongObjectPtr<verse::test_stable_component>{ NewObject<verse::test_stable_component>(ServerNestedSimEntity.Entity.Get(), NestedSimStableComponentName) };
					ServerNestedSimEntity.Entity->AddComponents({ ServerNestedSimEntity.StableComponent.Get() });
					ServerNestedSimEntity.TransformComponent = TStrongObjectPtr<verse::transform_component>{ ServerNestedSimEntity.Entity->CreateComponentNative<verse::transform_component>() }; // not stable
					ServerNestedSimEntity.DynamicComponent = TStrongObjectPtr<verse::test_replication_component>{ ServerNestedSimEntity.Entity->CreateComponentNative<verse::test_replication_component>() };

					ServerBaseSimEntity.Entity->AddEntitiesNative({ ServerNestedSimEntity.Entity.Get() });
				}

				// Set the client entities to be auto-built before connection finishes
				{
					auto CreateRootEntities = [this](UWorld* NewClientWorld, int32 NewClientId)
					{
						FTestEntity BaseSim;

						// Then build the client entity
						verse::simulation_entity* RootSim = ASimulationEntity::GetRootSimulationEntity(NewClientWorld);

						BaseSim.Entity = CreateStableSimEntity(RootSim, BaseSimEntityName);
						BaseSim.StableComponent = TStrongObjectPtr<verse::test_stable_component>{ NewObject<verse::test_stable_component>(BaseSim.Entity.Get(), BaseSimStableComponentName) };
						BaseSim.Entity->AddComponents({ BaseSim.StableComponent.Get() });

						RootSim->AddEntitiesNative({ BaseSim.Entity.Get() });

						// Cache the entities of the first client for quicker tests
						if (NewClientId == 0)
						{
							ClientBaseSimEntity = BaseSim;
						}

						// Create nested client root entity
						{
							ClientNestedSimEntity.Entity = CreateStableSimEntity(BaseSim.Entity.Get(), NestedSimEntityName);
							ClientNestedSimEntity.StableComponent = TStrongObjectPtr<verse::test_stable_component>{ NewObject<verse::test_stable_component>(ClientNestedSimEntity.Entity.Get(), NestedSimStableComponentName) };
							ClientNestedSimEntity.Entity->AddComponents({ ClientNestedSimEntity.StableComponent.Get() });

							BaseSim.Entity->AddEntitiesNative({ ClientNestedSimEntity.Entity.Get() });
						}
					};
					SetupNetTests.SetClientPostLoadMapFunctor(CreateRootEntities);
				}

				FinishTestBasicSetup();

				// Test property replication
				ServerBaseSimEntity.StableComponent->VarInt.Set(0xAAAA, ServerBaseSimEntity.StableComponent.Get());
				ServerNestedSimEntity.StableComponent->VarInt.Set(0xBBBB, ServerNestedSimEntity.StableComponent.Get());

				TestWorld->TickAll();

				ENTITY_TEST_TRUE(TEXT("Base sim entity's stable component replicated"), ClientBaseSimEntity.StableComponent->VarInt.Get() == 0xAAAA);
				ENTITY_TEST_TRUE(TEXT("Nested sim entity's stable component replicated"), ClientNestedSimEntity.StableComponent->VarInt.Get() == 0xBBBB);
				ENTITY_TEST_TRUE(TEXT("Client nested sim is parented to client base"), ClientNestedSimEntity.Entity->GetParentNative() == ClientBaseSimEntity.Entity.Get());
			});

			It("Both base and nested sim are stable, initial outer does not match final parent", [this]()
			{
				using namespace UE::Net;

				// Create server root entity
				{
					ServerBaseSimEntity.Entity = CreateStableSimEntity(ServerRootSim, BaseSimEntityName);
					ServerBaseSimEntity.StableComponent = TStrongObjectPtr<verse::test_stable_component>{ NewObject<verse::test_stable_component>(ServerBaseSimEntity.Entity.Get(), BaseSimStableComponentName) };
					ServerBaseSimEntity.Entity->AddComponents({ ServerBaseSimEntity.StableComponent.Get() });
					ServerBaseSimEntity.TransformComponent = TStrongObjectPtr<verse::transform_component>{ ServerBaseSimEntity.Entity->CreateComponentNative<verse::transform_component>() }; // not stable
					ServerBaseSimEntity.DynamicComponent = TStrongObjectPtr<verse::test_replication_component>{ ServerBaseSimEntity.Entity->CreateComponentNative<verse::test_replication_component>() };


					ServerRootSim->AddEntitiesNative({ ServerBaseSimEntity.Entity.Get() });
				}

				// Create nested server root entity
				{
					ServerNestedSimEntity.Entity = CreateStableSimEntity(ServerBaseSimEntity.Entity.Get(), NestedSimEntityName);
					ServerNestedSimEntity.StableComponent = TStrongObjectPtr<verse::test_stable_component>{ NewObject<verse::test_stable_component>(ServerNestedSimEntity.Entity.Get(), NestedSimStableComponentName) };
					ServerNestedSimEntity.Entity->AddComponents({ ServerNestedSimEntity.StableComponent.Get() });
					ServerNestedSimEntity.TransformComponent = TStrongObjectPtr<verse::transform_component>{ ServerNestedSimEntity.Entity->CreateComponentNative<verse::transform_component>() }; // not stable
					ServerNestedSimEntity.DynamicComponent = TStrongObjectPtr<verse::test_replication_component>{ ServerNestedSimEntity.Entity->CreateComponentNative<verse::test_replication_component>() };

					ServerBaseSimEntity.Entity->AddEntitiesNative({ ServerNestedSimEntity.Entity.Get() });
				}

				// Set the client entities to be auto-built before connection finishes
				{
					auto CreateRootEntities = [this](UWorld* NewClientWorld, int32 NewClientId)
					{
						FTestEntity BaseSim;

						// Then build the client entity
						verse::simulation_entity* RootSim = ASimulationEntity::GetRootSimulationEntity(NewClientWorld);

						BaseSim.Entity = CreateStableSimEntity(RootSim, BaseSimEntityName);
						BaseSim.StableComponent = TStrongObjectPtr<verse::test_stable_component>{ NewObject<verse::test_stable_component>(BaseSim.Entity.Get(), BaseSimStableComponentName) };
						BaseSim.Entity->AddComponents({ BaseSim.StableComponent.Get() });

						RootSim->AddEntitiesNative({ BaseSim.Entity.Get() });

						// Cache the entities of the first client for quicker tests
						if (NewClientId == 0)
						{
							ClientBaseSimEntity = BaseSim;
						}

						// Create nested client root entity
						{
							ClientNestedSimEntity.Entity = CreateStableSimEntity(BaseSim.Entity.Get(), NestedSimEntityName);
							ClientNestedSimEntity.StableComponent = TStrongObjectPtr<verse::test_stable_component>{ NewObject<verse::test_stable_component>(ClientNestedSimEntity.Entity.Get(), NestedSimStableComponentName) };
							ClientNestedSimEntity.Entity->AddComponents({ ClientNestedSimEntity.StableComponent.Get() });

							BaseSim.Entity->AddEntitiesNative({ ClientNestedSimEntity.Entity.Get() });
						}
					};
					SetupNetTests.SetClientPostLoadMapFunctor(CreateRootEntities);
				}

				FinishTestBasicSetup();

				// Test property replication
				ServerBaseSimEntity.StableComponent->VarInt.Set(0xAAAA, ServerBaseSimEntity.StableComponent.Get());
				ServerNestedSimEntity.StableComponent->VarInt.Set(0xBBBB, ServerNestedSimEntity.StableComponent.Get());

				TestWorld->TickAll();

				ENTITY_TEST_TRUE(TEXT("Base sim entity's stable component replicated"), ClientBaseSimEntity.StableComponent->VarInt.Get() == 0xAAAA);
				ENTITY_TEST_TRUE(TEXT("Nested sim entity's stable component replicated"), ClientNestedSimEntity.StableComponent->VarInt.Get() == 0xBBBB);
				ENTITY_TEST_TRUE(TEXT("Client nested sim is parented to client base"), ClientNestedSimEntity.Entity->GetParentNative() == ClientBaseSimEntity.Entity.Get());
			});

			It("Base sim is stable and nested sim is not, initial outer matches final parent", [this]()
			{
				using namespace UE::Net;

				// Create server root entity
				{
					ServerBaseSimEntity.Entity = CreateStableSimEntity(ServerRootSim, BaseSimEntityName);
					ENTITY_REQUIRES(ServerBaseSimEntity.Entity.Get());
					ServerBaseSimEntity.StableComponent = TStrongObjectPtr<verse::test_stable_component>{ NewObject<verse::test_stable_component>(ServerBaseSimEntity.Entity.Get(), BaseSimStableComponentName) };
					ENTITY_REQUIRES(ServerBaseSimEntity.StableComponent);
					ServerBaseSimEntity.Entity->AddComponents({ ServerBaseSimEntity.StableComponent.Get() });
					ServerBaseSimEntity.TransformComponent = TStrongObjectPtr<verse::transform_component>{ ServerBaseSimEntity.Entity->CreateComponentNative<verse::transform_component>() }; // not stable
					ServerBaseSimEntity.DynamicComponent = TStrongObjectPtr<verse::test_replication_component>{ ServerBaseSimEntity.Entity->CreateComponentNative<verse::test_replication_component>() };

					ServerRootSim->AddEntitiesNative({ ServerBaseSimEntity.Entity.Get() });
				}

				// Create nested server root entity
				{
					ServerNestedSimEntity.Entity = TStrongObjectPtr<verse::simulation_entity>{ NewObject<verse::simulation_entity>(ServerBaseSimEntity.Entity.Get(), NestedSimEntityName) };
					ENTITY_REQUIRES(ServerNestedSimEntity.Entity.Get());
					ServerNestedSimEntity.TransformComponent = TStrongObjectPtr<verse::transform_component>{ ServerNestedSimEntity.Entity->CreateComponentNative<verse::transform_component>() }; // not stable
					ServerNestedSimEntity.DynamicComponent = TStrongObjectPtr<verse::test_replication_component>{ ServerNestedSimEntity.Entity->CreateComponentNative<verse::test_replication_component>() };

					ServerBaseSimEntity.Entity->AddEntitiesNative({ ServerNestedSimEntity.Entity.Get() });
				}

				// Set the client entities to be auto-built before connection finishes
				{
					auto CreateRootEntities = [this](UWorld* NewClientWorld, int32 NewClientId)
					{
						FTestEntity RootEntity;

						// Then build the client entity
						verse::simulation_entity* RootSim = ASimulationEntity::GetRootSimulationEntity(NewClientWorld);
						ENTITY_REQUIRES(RootSim);

						RootEntity.Entity = CreateStableSimEntity(RootSim, BaseSimEntityName);
						ENTITY_REQUIRES(RootEntity.Entity.Get());
						RootEntity.StableComponent = TStrongObjectPtr<verse::test_stable_component>{ NewObject<verse::test_stable_component>(RootEntity.Entity.Get(), BaseSimStableComponentName) };
						RootEntity.Entity->AddComponents({ RootEntity.StableComponent.Get() });

						RootSim->AddEntitiesNative({ RootEntity.Entity.Get() });

						// Cache the entities of the first client for quicker tests
						if (NewClientId == 0)
						{
							ClientBaseSimEntity = RootEntity;
						}
					};
					SetupNetTests.SetClientPostLoadMapFunctor(CreateRootEntities);
				}

				FinishTestBasicSetup();

				// Test property replication
				ServerBaseSimEntity.StableComponent->VarInt.Set(0xAAAA, ServerBaseSimEntity.StableComponent.Get());

				TestWorld->TickAll();

				ClientNestedSimEntity.Entity = TStrongObjectPtr<verse::simulation_entity>{ Cast<verse::simulation_entity>(TestWorld->FindReplicatedObjectOnClient(ServerNestedSimEntity.Entity.Get(), ClientId)) };

				ENTITY_REQUIRES(ClientBaseSimEntity.StableComponent);
				ENTITY_TEST_TRUE(TEXT("Base sim entity's stable component replicated"), ClientBaseSimEntity.StableComponent->VarInt.Get() == 0xAAAA);
				ENTITY_TEST_TRUE(TEXT("Client nested sim is found on client"), ClientNestedSimEntity.Entity.IsValid());
				ENTITY_REQUIRES(ClientNestedSimEntity.Entity.Get());
				ENTITY_TEST_TRUE(TEXT("Client nested sim is parented to client base sim"), ClientNestedSimEntity.Entity->GetParentNative() == ClientBaseSimEntity.Entity.Get());
			});

			It("Base sim is stable and nested sim is not, initial outer does not match final parent", [this]()
			{
				using namespace UE::Net;

				// Create server root entity
				{
					ServerBaseSimEntity.Entity = CreateStableSimEntity(ServerRootSim, BaseSimEntityName);
					ENTITY_REQUIRES(ServerBaseSimEntity.Entity.Get());
					ServerBaseSimEntity.StableComponent = TStrongObjectPtr<verse::test_stable_component>{ NewObject<verse::test_stable_component>(ServerBaseSimEntity.Entity.Get(), BaseSimStableComponentName) };
					ENTITY_REQUIRES(ServerBaseSimEntity.StableComponent);
					ServerBaseSimEntity.Entity->AddComponents({ ServerBaseSimEntity.StableComponent.Get() });
					ServerBaseSimEntity.TransformComponent = TStrongObjectPtr<verse::transform_component>{ ServerBaseSimEntity.Entity->CreateComponentNative<verse::transform_component>() }; // not stable
					ServerBaseSimEntity.DynamicComponent = TStrongObjectPtr<verse::test_replication_component>{ ServerBaseSimEntity.Entity->CreateComponentNative<verse::test_replication_component>() };

					ServerRootSim->AddEntitiesNative({ ServerBaseSimEntity.Entity.Get() });
				}

				// Create nested server root entity
				{
					ServerNestedSimEntity.Entity = TStrongObjectPtr<verse::simulation_entity>{ NewObject<verse::simulation_entity>(ServerRootSim, NestedSimEntityName) };
					ENTITY_REQUIRES(ServerNestedSimEntity.Entity.Get());
					ServerNestedSimEntity.TransformComponent = TStrongObjectPtr<verse::transform_component>{ ServerNestedSimEntity.Entity->CreateComponentNative<verse::transform_component>() }; // not stable
					ServerNestedSimEntity.DynamicComponent = TStrongObjectPtr<verse::test_replication_component>{ ServerNestedSimEntity.Entity->CreateComponentNative<verse::test_replication_component>() };

					ServerBaseSimEntity.Entity->AddEntitiesNative({ ServerNestedSimEntity.Entity.Get() });
				}

				// Set the client entities to be auto-built before connection finishes
				{
					auto CreateRootEntities = [this](UWorld* NewClientWorld, int32 NewClientId)
					{
						FTestEntity RootEntity;

						// Then build the client entity
						verse::simulation_entity* RootSim = ASimulationEntity::GetRootSimulationEntity(NewClientWorld);
						ENTITY_REQUIRES(RootSim);

						RootEntity.Entity = CreateStableSimEntity(RootSim, BaseSimEntityName);
						ENTITY_REQUIRES(RootEntity.Entity.Get());
						RootEntity.StableComponent = TStrongObjectPtr<verse::test_stable_component>{ NewObject<verse::test_stable_component>(RootEntity.Entity.Get(), BaseSimStableComponentName) };
						RootEntity.Entity->AddComponents({ RootEntity.StableComponent.Get() });

						RootSim->AddEntitiesNative({ RootEntity.Entity.Get() });

						// Cache the entities of the first client for quicker tests
						if (NewClientId == 0)
						{
							ClientBaseSimEntity = RootEntity;
						}
					};
					SetupNetTests.SetClientPostLoadMapFunctor(CreateRootEntities);
				}

				FinishTestBasicSetup();

				// Test property replication
				ServerBaseSimEntity.StableComponent->VarInt.Set(0xAAAA, ServerBaseSimEntity.StableComponent.Get());

				TestWorld->TickAll();

				ClientNestedSimEntity.Entity = TStrongObjectPtr<verse::simulation_entity>{ Cast<verse::simulation_entity>(TestWorld->FindReplicatedObjectOnClient(ServerNestedSimEntity.Entity.Get(), ClientId)) };

				ENTITY_REQUIRES(ClientBaseSimEntity.StableComponent);
				ENTITY_TEST_TRUE(TEXT("Base sim entity's stable component replicated"), ClientBaseSimEntity.StableComponent->VarInt.Get() == 0xAAAA);
				ENTITY_TEST_TRUE(TEXT("Client nested sim is found on client"), ClientNestedSimEntity.Entity.IsValid());
				ENTITY_REQUIRES(ClientNestedSimEntity.Entity.Get());
				ENTITY_TEST_TRUE(TEXT("Client nested sim is parented to client base sim"), ClientNestedSimEntity.Entity->GetParentNative() == ClientBaseSimEntity.Entity.Get());
			});
		});

		Describe("Dynamic Sim Entity Destruction", [this]()
		{
			constexpr int32 LargestEntityCount = 4;
			
			BeforeEach([this]()
			{
				// Need to make sure we don't grow while having a reference to an entity struct
				Entities.Reserve(LargestEntityCount);
				TestTasks.Reserve(LargestEntityCount); // Set it to the same amount, just to be safe

				/* Connect a client */
				ClientId = TestWorld->ConnectNewClient();
				ClientContext = TestWorld->GetClientContext(ClientId);

				TestWorld->TickAll();

				ServerRootSim = ASimulationEntity::GetRootSimulationEntity(ServerContext.World);
				ENTITY_REQUIRES(ServerRootSim);

				ClientRootSim = ASimulationEntity::GetRootSimulationEntity(ClientContext.World);
				ENTITY_REQUIRES(ClientRootSim);
			});

			AfterEach([this]()
			{
				if (!HasAnyErrors())
				{
					checkf(Entities.Max() == LargestEntityCount, TEXT("The Entities array should not grow to avoid reference corruption, Capacity vs. Constant: %d/%d"), Entities.Max(), LargestEntityCount);
				}
			});

			It("Test DynamicSubsim removal using this basic tree: RootSim->DynamicSubsim(remove)->TestEntity", [this]()
			{
				const int32 DynamicServerClientEntityIndex = Entities.Num();
				FServerClientEntity& DynamicServerClientEntity = Entities.AddDefaulted_GetRef();
				if (!CreateDynamicSim(DynamicServerClientEntity, ServerRootSim, ClientRootSim, LINE_STRING))
				{
					return;
				}

				TestWorld->TickAll();

				verse::entity* ServerTestEntityParent = DynamicServerClientEntity.Server.Entity.Get();

				const int32 ServerClientEntityIndex = Entities.Num();
				FServerClientEntity& ServerClientEntity = Entities.AddDefaulted_GetRef();
				if (!CreateTestTaskEntity(ServerClientEntity, ServerTestEntityParent, DynamicServerClientEntity.Client.Entity.Get(), LINE_STRING))
				{
					return;
				}

				TestWorld->TickAll();

				if (!RemoveParentAndCheckResult(TArray{ DynamicServerClientEntityIndex, ServerClientEntityIndex }, ServerTestEntityParent, LINE_STRING))
				{
					return;
				}
			});

			It("Test DynamicSubsim removal using this tree: RootSim->Entity(remove)->DynamicSubsim->Entity->TestEntity", [this]()
			{
				// Create new basic entity to parent the dynamic sim
				FServerClientEntity& ParentServerClientEntity = Entities.AddDefaulted_GetRef();
				if (!CreateBasicEntity(ParentServerClientEntity, ServerRootSim, ClientRootSim, LINE_STRING))
				{
					return;
				}

				verse::entity* ServerDynamicSimParent = ParentServerClientEntity.Server.Entity.Get();

				const int32 DynamicServerClientEntityIndex = Entities.Num();
				FServerClientEntity& DynamicServerClientEntity = Entities.AddDefaulted_GetRef();
				if (!CreateDynamicSim(DynamicServerClientEntity, ServerDynamicSimParent, ParentServerClientEntity.Client.Entity.Get(), LINE_STRING))
				{
					return;
				}

				TestWorld->TickAll();

				// Create new basic entity to parent the test entity
				FServerClientEntity& ParentTestServerClientEntity = Entities.AddDefaulted_GetRef();
				if (!CreateBasicEntity(ParentTestServerClientEntity, DynamicServerClientEntity.Server.Entity.Get(), DynamicServerClientEntity.Client.Entity.Get(), LINE_STRING))
				{
					return;
				}

				TestWorld->TickAll();

				const int32 ServerClientEntityIndex = Entities.Num();
				if (!CreateTestTaskEntity(Entities.AddDefaulted_GetRef(), ParentTestServerClientEntity.Server.Entity.Get(), ParentTestServerClientEntity.Client.Entity.Get(), LINE_STRING))
				{
					return;
				}

				TestWorld->TickAll();

				if (!RemoveParentAndCheckResult(TArray{ DynamicServerClientEntityIndex, ServerClientEntityIndex }, ServerDynamicSimParent, LINE_STRING))
				{
					return;
				}
			});

			// Some things can't be tested w/o ticking, like the verse tasks or clients
			It("Construct the basic tree and then remove the DynamicSubsim before ticking (and thus replicating)", [this]()
			{
				FServerClientEntity& DynamicServerClientEntity = Entities.AddDefaulted_GetRef();
				verse::entity* NewDynamicServerEntity = nullptr;
				{
					NewDynamicServerEntity = NewObject<verse::simulation_entity>(ServerRootSim);
					ENTITY_TEST_NOT_NULL(TEXT("DynamicServerEntity must exist"), NewDynamicServerEntity);

					DynamicServerClientEntity.Server.DynamicComponent = TStrongObjectPtr<verse::test_replication_component>{ NewDynamicServerEntity->GetOrCreateComponentByType<verse::test_replication_component>() };
					ENTITY_TEST_NOT_NULL(TEXT("DynamicServerEntity must have a replication component"), DynamicServerClientEntity.Server.DynamicComponent.Get());

					ServerRootSim->AddEntities({ NewDynamicServerEntity });
					ENTITY_TEST_TRUE(TEXT("DynamicServerEntity must be simulating"), NewDynamicServerEntity->IsSimulating());

					ENTITY_TEST_TRUE(TEXT("DynamicServerEntity's parent is set correctly"), NewDynamicServerEntity->GetParentNative() == ServerRootSim);

					DynamicServerClientEntity.Server.Entity = TStrongObjectPtr<verse::entity>{ NewDynamicServerEntity };
				}

				verse::entity* ServerTestEntityParent = DynamicServerClientEntity.Server.Entity.Get();

				// Startup test_task_entity server entity
				FServerClientEntity& ServerClientEntity = Entities.AddDefaulted_GetRef();
				{
					verse::test_task_entity* NewServerEntity = NewObject<verse::test_task_entity>(ServerTestEntityParent);
					ENTITY_TEST_NOT_NULL(TEXT("ServerEntity must exist"), NewServerEntity);

					ServerClientEntity.Server.DynamicComponent = TStrongObjectPtr<verse::test_replication_component>{ NewServerEntity->GetOrCreateComponentByType<verse::test_replication_component>() };
					ENTITY_TEST_NOT_NULL(TEXT("ServerEntity must have a replication component"), ServerClientEntity.Server.DynamicComponent.Get());

					ServerTestEntityParent->AddEntities({ NewServerEntity });
					ENTITY_TEST_TRUE(TEXT("ServerEntity's parent is set correctly"), NewServerEntity->GetParentNative() == ServerTestEntityParent);

					ServerClientEntity.Server.Entity = TStrongObjectPtr<verse::entity>{ NewServerEntity };
				}

				// Destroy the parent before replicating
				ENTITY_TEST_TRUE(TEXT("Succeeded in removing parent"), NewDynamicServerEntity->RemoveFromParentNative());

				TestWorld->TickAll();

				// Make sure all the server entities are gone
				// Can't check the client if the server never replicated
				{
					ENTITY_TEST_FALSE(TEXT("Is the DynamicServerEntity still in the scene"), DynamicServerClientEntity.Server.DynamicComponent->IsInScene().IsSet());

					ENTITY_TEST_FALSE(TEXT("Is the ServerEntity still in the scene"), ServerClientEntity.Server.DynamicComponent->IsInScene().IsSet());
				}
			});

			It("Test removal with multiple verse tasks: RootSim->DynamicTestSubsim(remove)->TestEntity->TestEntity", [this]()
			{
				const int32 DynamicServerClientEntityIndex = Entities.Num();
				FServerClientEntity& DynamicServerClientEntity = Entities.AddDefaulted_GetRef();
				if (!CreateDynamicTestSim(DynamicServerClientEntity, ServerRootSim, ClientRootSim, LINE_STRING))
				{
					return;
				}

				TestWorld->TickAll();

				verse::entity* ServerTestEntityParent = DynamicServerClientEntity.Server.Entity.Get();

				const int32 FirstServerClientEntityIndex = Entities.Num();
				FServerClientEntity& FirstServerClientEntity = Entities.AddDefaulted_GetRef();
				if (!CreateTestTaskEntity(FirstServerClientEntity, ServerTestEntityParent, DynamicServerClientEntity.Client.Entity.Get(), LINE_STRING))
				{
					return;
				}

				TestWorld->TickAll();

				const int32 SecondServerClientEntityIndex = Entities.Num();
				FServerClientEntity& SecondServerClientEntity = Entities.AddDefaulted_GetRef();
				if (!CreateTestTaskEntity(SecondServerClientEntity, FirstServerClientEntity.Server.Entity.Get(), FirstServerClientEntity.Client.Entity.Get(), LINE_STRING))
				{
					return;
				}

				TestWorld->TickAll();

				if (!RemoveParentAndCheckResult({ DynamicServerClientEntityIndex, FirstServerClientEntityIndex, SecondServerClientEntityIndex }, ServerTestEntityParent, LINE_STRING))
				{
					return;
				}
			});

			It("Re-run the basic tree test, but connect another client after creation and then again after removal", [this]()
			{
				const int32 DynamicServerClientEntityIndex = Entities.Num();
				FServerClientEntity& DynamicServerClientEntity = Entities.AddDefaulted_GetRef();
				if (!CreateDynamicSim(DynamicServerClientEntity, ServerRootSim, ClientRootSim, LINE_STRING))
				{
					return;
				}

				TestWorld->TickAll();

				verse::entity* ServerTestEntityParent = DynamicServerClientEntity.Server.Entity.Get();

				const int32 TestServerClientEntityIndex = Entities.Num();
				if (!CreateTestTaskEntity(Entities.AddDefaulted_GetRef(), ServerTestEntityParent, DynamicServerClientEntity.Client.Entity.Get(), LINE_STRING))
				{
					return;
				}

				// Connect a second client
				ClientId = TestWorld->ConnectNewClient();
				ClientContext = TestWorld->Clients[ClientId].GetTestContext();

				TestWorld->TickAll();

				// Check that another version is replicated for the new client
				verse::test_replication_component* SecondClientDynamicComponent = nullptr;
				{
					verse::entity* SecondClientDynamicEntity = Cast<verse::entity>(TestWorld->FindReplicatedObjectOnClient(DynamicServerClientEntity.Server.Entity.Get(), ClientId));
					ENTITY_TEST_NOT_NULL(TEXT("SecondClientDynamicEntity was found on the client"), SecondClientDynamicEntity);

					ENTITY_TEST_TRUE(TEXT("SecondClientDynamicEntity is parented correctly"), SecondClientDynamicEntity->GetParentNative() == ASimulationEntity::GetRootSimulationEntity(ClientContext.World));

					SecondClientDynamicComponent = SecondClientDynamicEntity->GetComponentByType<verse::test_replication_component>();
					ENTITY_TEST_NOT_NULL(TEXT("SecondClientDynamicEntity should have a test rep component"), SecondClientDynamicComponent);

					ENTITY_TEST_TRUE(TEXT("Is the SecondClientDynamicEntity still in the scene"), SecondClientDynamicComponent->IsInScene().IsSet());
				}

				if (!RemoveParentAndCheckResult({ DynamicServerClientEntityIndex, TestServerClientEntityIndex }, ServerTestEntityParent, LINE_STRING))
				{
					return;
				}

				ENTITY_TEST_FALSE(TEXT("Is the SecondDynamicClientEntity still in the scene"), SecondClientDynamicComponent->IsInScene().IsSet());

				// Connect a third client and make sure nothing is remade
				{
					TestWorld->ConnectNewClient();

					TestWorld->TickAll();

					const int32 EntityCount = Entities.Num();
					for (int32 i = 0; i < EntityCount; ++i)
					{
						// ENTITY_ tests only take a string literal, and the U versions return a bool, so use the direct tests

						// The entities can sometimes get garbage collected after a client connects, so make sure the WeakPtr is still valid (If it's not, that works for the test too)
						FServerClientEntity& ServerClientEntity = Entities[i];
						if (ServerClientEntity.Server.Entity.IsValid())
						{
							if (!TestFalse(*FString::Format(TEXT("Is the ServerEntity at EntityIndex {0} still in the scene"), { i }), ServerClientEntity.Server.DynamicComponent->IsInScene().IsSet()))
							{
								return;
							}

							if (const FTestTask* TestTask = TestTasks.Find(ServerClientEntity.Server.Entity.Get()))
							{
								if (!TestFalse(*FString::Format(TEXT("TestTask at EntityIndex {0} should not be active"), { i }), TestTask->Task.Active().IsSet()))
								{
									return;
								}
							}
						}

						if (ServerClientEntity.Client.Entity.IsValid())
						{
							if (!TestFalse(*FString::Format(TEXT("Is the ClientEntity at EntityIndex {0} still in the scene"), { i }), ServerClientEntity.Client.DynamicComponent->IsInScene().IsSet()))
							{
								return;
							}
						}
					}
				}
			});
		});

		Describe("Multiple Dynamic Sim Entities Destruction", [this]()
		{
			constexpr int32 LargestEntityCount = 6;

			BeforeEach([this]()
			{
				// Need to make sure we don't grow while having a reference to an entity struct
				Entities.Reserve(LargestEntityCount);
				TestTasks.Reserve(LargestEntityCount); // Set it to the same amount, just to be safe

				/* Connect a client */
				ClientId = TestWorld->ConnectNewClient();
				ClientContext = TestWorld->GetClientContext(ClientId);

				TestWorld->TickAll();

				ServerRootSim = ASimulationEntity::GetRootSimulationEntity(ServerContext.World);
				ENTITY_REQUIRES(ServerRootSim);

				ClientRootSim = ASimulationEntity::GetRootSimulationEntity(ClientContext.World);
				ENTITY_REQUIRES(ClientRootSim);
			});

			AfterEach([this]()
			{
				if (!HasAnyErrors())
				{
					checkf(Entities.Max() == LargestEntityCount, TEXT("The Entities array should not grow to avoid reference corruption, Capacity vs. Constant: %d/%d"), Entities.Max(), LargestEntityCount);
				}
			});

			It("RootSim->DynamicSubsim1->TestEntity1, RootSim->DynamicSubsim2(remove)->TestEntity2, RootSim->DynamicSubsim3->TestEntity3", [this]()
			{
				for (int32 i = 0; i < 3; ++i)
				{
					FServerClientEntity& DynamicServerClientEntity = Entities.AddDefaulted_GetRef();
					if (!CreateDynamicSim(DynamicServerClientEntity, ServerRootSim, ClientRootSim, LINE_STRING))
					{
						return;
					}

					TestWorld->TickAll();

					if (!CreateTestTaskEntity(Entities.AddDefaulted_GetRef(), DynamicServerClientEntity.Server.Entity.Get(), DynamicServerClientEntity.Client.Entity.Get(), LINE_STRING))
					{
						return;
					}

					TestWorld->TickAll();
				}

				// Remove the second dynamic sim and test that its task is stopped
				if (!RemoveParentAndCheckResult({ 2, 3 }, Entities[2].Server.Entity.Get(), LINE_STRING))
				{
					return;
				}

				if (!CheckEntitiesStillRunning({ 0, 1, 4, 5 }, LINE_STRING))
				{
					return;
				}
			});

			It("RootSim->DynamicSubsim->DynamicSubsim(remove)->TestEntity", [this]()
			{
				const int32 TopDynamicServerClientEntityIndex = Entities.Num();
				FServerClientEntity& TopDynamicServerClientEntity = Entities.AddDefaulted_GetRef();
				if (!CreateDynamicSim(TopDynamicServerClientEntity, ServerRootSim, ClientRootSim, LINE_STRING))
				{
					return;
				}

				TestWorld->TickAll();

				const int32 BottomDynamicServerClientEntityIndex = Entities.Num();
				FServerClientEntity& BottomDynamicServerClientEntity = Entities.AddDefaulted_GetRef();
				if (!CreateDynamicSim(BottomDynamicServerClientEntity, TopDynamicServerClientEntity.Server.Entity.Get(), TopDynamicServerClientEntity.Client.Entity.Get(), LINE_STRING))
				{
					return;
				}

				TestWorld->TickAll();

				verse::entity* ServerTestEntityParent = BottomDynamicServerClientEntity.Server.Entity.Get();

				const int32 ServerClientEntityIndex = Entities.Num();
				FServerClientEntity& ServerClientEntity = Entities.AddDefaulted_GetRef();
				if (!CreateTestTaskEntity(ServerClientEntity, ServerTestEntityParent, BottomDynamicServerClientEntity.Client.Entity.Get(), LINE_STRING))
				{
					return;
				}

				TestWorld->TickAll();

				if (!RemoveParentAndCheckResult(TArray{ BottomDynamicServerClientEntityIndex, ServerClientEntityIndex }, ServerTestEntityParent, LINE_STRING))
				{
					return;
				}

				if (!CheckEntitiesStillRunning({ TopDynamicServerClientEntityIndex }, LINE_STRING))
				{
					return;
				}
			});

			It("RootSim->DynamicSubsim(remove)->DynamicSubsim->TestEntity", [this]()
			{
				const int32 TopDynamicServerClientEntityIndex = Entities.Num();
				FServerClientEntity& TopDynamicServerClientEntity = Entities.AddDefaulted_GetRef();
				if (!CreateDynamicSim(TopDynamicServerClientEntity, ServerRootSim, ClientRootSim, LINE_STRING))
				{
					return;
				}

				verse::entity* BottomServerDynamicSimParent = TopDynamicServerClientEntity.Server.Entity.Get();

				TestWorld->TickAll();

				const int32 BottomDynamicServerClientEntityIndex = Entities.Num();
				FServerClientEntity& BottomDynamicServerClientEntity = Entities.AddDefaulted_GetRef();
				if (!CreateDynamicSim(BottomDynamicServerClientEntity, BottomServerDynamicSimParent, TopDynamicServerClientEntity.Client.Entity.Get(), LINE_STRING))
				{
					return;
				}

				TestWorld->TickAll();

				const int32 ServerClientEntityIndex = Entities.Num();
				FServerClientEntity& ServerClientEntity = Entities.AddDefaulted_GetRef();
				if (!CreateTestTaskEntity(ServerClientEntity, BottomDynamicServerClientEntity.Server.Entity.Get(), BottomDynamicServerClientEntity.Client.Entity.Get(), LINE_STRING))
				{
					return;
				}

				TestWorld->TickAll();

				if (!RemoveParentAndCheckResult(TArray{ TopDynamicServerClientEntityIndex, BottomDynamicServerClientEntityIndex, ServerClientEntityIndex }, BottomServerDynamicSimParent, LINE_STRING))
				{
					return;
				}
			});

			It("RootSim->Entity(remove)->DynamicSubsim->Entity->DynamicSubsim->TestEntity", [this]()
			{
				// Create new basic entity to parent the top dynamic sim
				FServerClientEntity& ParentTopServerClientEntity = Entities.AddDefaulted_GetRef();
				if (!CreateBasicEntity(ParentTopServerClientEntity, ServerRootSim, ClientRootSim, LINE_STRING))
				{
					return;
				}

				verse::entity* TopServerDynamicSimParent = ParentTopServerClientEntity.Server.Entity.Get();

				const int32 TopDynamicServerClientEntityIndex = Entities.Num();
				FServerClientEntity& TopDynamicServerClientEntity = Entities.AddDefaulted_GetRef();
				if (!CreateDynamicSim(TopDynamicServerClientEntity, TopServerDynamicSimParent, ParentTopServerClientEntity.Client.Entity.Get(), LINE_STRING))
				{
					return;
				}

				// Create new basic entity to parent the bottom sim
				FServerClientEntity& ParentBottomServerClientEntity = Entities.AddDefaulted_GetRef();
				if (!CreateBasicEntity(ParentBottomServerClientEntity, TopDynamicServerClientEntity.Server.Entity.Get(), TopDynamicServerClientEntity.Client.Entity.Get(), LINE_STRING))
				{
					return;
				}

				TestWorld->TickAll();

				const int32 BottomDynamicServerClientEntityIndex = Entities.Num();
				FServerClientEntity& BottomDynamicServerClientEntity = Entities.AddDefaulted_GetRef();
				if (!CreateDynamicSim(BottomDynamicServerClientEntity, ParentBottomServerClientEntity.Server.Entity.Get(), ParentBottomServerClientEntity.Client.Entity.Get(), LINE_STRING))
				{
					return;
				}

				TestWorld->TickAll();

				const int32 ServerClientEntityIndex = Entities.Num();
				if (!CreateTestTaskEntity(Entities.AddDefaulted_GetRef(), BottomDynamicServerClientEntity.Server.Entity.Get(), BottomDynamicServerClientEntity.Client.Entity.Get(), LINE_STRING))
				{
					return;
				}

				TestWorld->TickAll();

				if (!RemoveParentAndCheckResult(TArray{ TopDynamicServerClientEntityIndex, BottomDynamicServerClientEntityIndex, ServerClientEntityIndex }, TopServerDynamicSimParent, LINE_STRING))
				{
					return;
				}
			});
		});
	});
}


BEGIN_DEFINE_SPEC(FEntityReplication_DynamicSimEntities, "SceneGraph.Replication(EditorOnly).Simulation Entities", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	FSetupEntityNetTests SetupNetTests;

	uint32 ClientId = 0;

	TSharedPtr<UE::Net::FTestWorlds> TestWorld;

	UE::Net::FTestWorldInstance::FContext ServerContext;
	UE::Net::FTestWorldInstance::FContext ClientContext;

	struct FStableSims
	{
		verse::simulation_entity* RootSimulation = nullptr;
		verse::simulation_entity* StableParent = nullptr;
		verse::simulation_entity* DynamicParent = nullptr;
		verse::simulation_entity* StableChild = nullptr;
	};

	FStableSims ServerSims;
	FStableSims ClientSims;

	// Keep a strong ref on the client child sim because it is created before anyone references him.
	TStrongObjectPtr<verse::simulation_entity> StrongClientSimRef;

	const FName NameStableParent = TEXT("StableParent");
	const FName NameStableChild = TEXT("StableChild");

END_DEFINE_SPEC(FEntityReplication_DynamicSimEntities)

void FEntityReplication_DynamicSimEntities::Define()
{
	BeforeEach([this]()
	{
		SetupNetTests.BeforeEach();

		// Set up server and client UWorlds. Just need an empty map so we can use Entry.
		TestWorld = MakeShared<UE::Net::FTestWorlds, ESPMode::ThreadSafe>(EReplicationSystem::Iris);
		TestWorld->SetDescription(GetTestFullName());
		UE::Net::FTestWorlds* TestPtr = TestWorld.Get();
		SetupNetTests.OnTestWorldCreated(*TestPtr);

		ServerContext = TestWorld->Server.GetTestContext();

		ServerSims.RootSimulation = ASimulationEntity::GetRootSimulationEntity(ServerContext.World);

		// Server sim tree: Root Sim -> Stable Parent Sim -> Dynamic Sim -> Stable Child Sim

		// Start by creating the stable sims
		ServerSims.StableParent = NewObject<verse::simulation_entity>(ServerSims.RootSimulation, NameStableParent);
		ServerSims.StableParent->ForceNetStable();
		ServerSims.StableParent->GetOrCreateComponentByType<verse::replication_component>();
		ENTITY_TEST_TRUE(TEXT("Stable Parent is considered stable"), ServerSims.StableParent->IsNameStableForNetworking());

		ServerSims.StableChild = NewObject<verse::simulation_entity>(ServerSims.RootSimulation, NameStableChild);
		ServerSims.StableChild->ForceNetStable();
		ServerSims.StableChild->GetOrCreateComponentByType<verse::replication_component>();
		ENTITY_TEST_TRUE(TEXT("Stable Child is considered stable"), ServerSims.StableChild->IsNameStableForNetworking());

		// Create the dynamic sim
		ServerSims.DynamicParent = NewObject<verse::simulation_entity>(ServerSims.StableParent);
		ServerSims.DynamicParent->GetOrCreateComponentByType<verse::replication_component>();
		ENTITY_TEST_FALSE(TEXT("Dynamic Sim is not stable"), ServerSims.DynamicParent->IsNameStableForNetworking());

		// Add the sims to their parent
		ServerSims.RootSimulation->AddEntitiesNative({ServerSims.StableParent});
		ServerSims.StableParent->AddEntitiesNative({ServerSims.DynamicParent});
		
		// This will change the StableChild's Outer from the RootSim to the DynamicParent. Also causing the object to no longer be considered stable.
		ServerSims.DynamicParent->AddEntitiesNative({ServerSims.StableChild});		
		ENTITY_TEST_FALSE(TEXT("Stable Child is no longer considered stable"), ServerSims.StableChild->IsNameStableForNetworking());
		
		// Have the clients auto-create the stable entities
		SetupNetTests.SetClientPostLoadMapFunctor([this](UWorld* NewClientWorld, int32 /*NewClientId*/)
		{
			ClientSims.RootSimulation = ASimulationEntity::GetRootSimulationEntity(NewClientWorld);
			
			ClientSims.StableParent = NewObject<verse::simulation_entity>(ClientSims.RootSimulation, NameStableParent);
			ClientSims.StableParent->ForceNetStable();
			ClientSims.RootSimulation->AddEntitiesNative({ClientSims.StableParent});

			ClientSims.StableChild = NewObject<verse::simulation_entity>(ClientSims.RootSimulation, NameStableChild);
			ClientSims.StableChild->ForceNetStable();
			// Don't add the sim to the entity since the parent doesn't exist yet.

			// Keep a ref so it doesn't get GC'd
			StrongClientSimRef.Reset(ClientSims.StableChild);
		});

		// Connect a client
		ClientId = TestWorld->ConnectNewClient();

		ClientContext = TestWorld->Clients[ClientId].GetTestContext();
	});

	AfterEach([this]()
	{
		StrongClientSimRef.Reset();

		if (TestWorld.Get())
		{
			TestWorld->TickAll();
		}

		TestWorld = nullptr;

		SetupNetTests.AfterEach();
	});

	Describe("Parenting Tests", [this]()
	{
		It("Stable simulation entity added to a dynamic parent", [this]()
		{
			TestWorld->TickAll();

			// Sim tree: Root Sim -> Stable Parent Sim -> Dynamic Sim -> Stable Child Sim

			// Test the server Sim setup
			{
				ENTITY_TEST_TRUE(TEXT("Server stable parent is stable"), ServerSims.StableParent->IsNameStableForNetworking());
				ENTITY_TEST_TRUE(TEXT("Server stable parent is fully stable"), ServerSims.StableParent->IsFullNameStableForNetworking());
				ENTITY_TEST_TRUE(TEXT("Server stable parent is simulating"), ServerSims.StableParent->IsSimulating());

				ENTITY_TEST_FALSE(TEXT("Server dynamic parent is NOT stable"), ServerSims.DynamicParent->IsNameStableForNetworking());
				ENTITY_TEST_FALSE(TEXT("Server dynamic parent is NOT fully stable"), ServerSims.DynamicParent->IsFullNameStableForNetworking());
				ENTITY_TEST_TRUE(TEXT("Server dynamic parent is simulating"), ServerSims.DynamicParent->IsSimulating());

				ENTITY_TEST_FALSE(TEXT("Server stable child is NOT stable anymore"), ServerSims.StableChild->IsNameStableForNetworking());
				ENTITY_TEST_FALSE(TEXT("Server stable child is NOT fully stable"), ServerSims.StableChild->IsFullNameStableForNetworking());
				ENTITY_TEST_TRUE(TEXT("Server stable child is simulating"), ServerSims.StableChild->IsSimulating());
			}

			// Test the client Sim setup
			{
				// Stable parent
				verse::simulation_entity* ReplicatedStableParent = TestWorld->FindReplicatedObjectOnClient(ServerSims.StableParent);
				ENTITY_TEST_TRUE(TEXT("Stable parent matches"), ClientSims.StableParent == ReplicatedStableParent);
				ENTITY_TEST_TRUE(TEXT("Stable parent is simulating on client"), ClientSims.StableParent->IsSimulating());

				// Dynamic parent
				ClientSims.DynamicParent = TestWorld->FindReplicatedObjectOnClient(ServerSims.DynamicParent);
				ENTITY_TEST_NOT_NULL(TEXT("Dynamic sim was replicated to the client"), ClientSims.DynamicParent);
				ENTITY_TEST_TRUE(TEXT("Dynamic sim is simulating on client"), ClientSims.DynamicParent->IsSimulating());

				// Replicated Stable child
				verse::simulation_entity* ReplicatedStableChild = TestWorld->FindReplicatedObjectOnClient(ServerSims.StableChild);
				ENTITY_TEST_FALSE(TEXT("The replicated (dynamic) Stable child WILL NOT MATCH the stable version"), ClientSims.StableChild == ReplicatedStableChild);
				ENTITY_TEST_TRUE(TEXT("The replicated (dynamic) Stable child is simulating on client"), ReplicatedStableChild->IsSimulating());
				ENTITY_TEST_FALSE(TEXT("The replicated (dynamic) Stable child is not stable"), ReplicatedStableChild->IsNameStableForNetworking());

				ENTITY_TEST_TRUE(TEXT("The replicated (dynamic) Stable child has the dynamic parent as Outer"), ReplicatedStableChild->GetOuter() == ClientSims.DynamicParent);

				ENTITY_TEST_TRUE(TEXT("The replicated (dynamic) Stable child has the dynamic parent as the parent"), ReplicatedStableChild->GetParentNative() == ClientSims.DynamicParent);

				// Original orphan Stable child
				ENTITY_TEST_FALSE(TEXT("The original Stable child is not simulating"), ClientSims.StableChild->IsSimulating());
				ENTITY_TEST_TRUE(TEXT("The original Stable child still has the RootSim as Outer"), ClientSims.StableChild->GetOuter() == ClientSims.RootSimulation);
			}
		});
	});
}

#undef LINE_STRING
} // end namespace FEntityTest

#endif //WITH_AUTOMATION_WORKER
#endif //WITH_EDITOR
