// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Component.h"
#include "Entity.h"
#include "EntityReplicationTestClasses.h"
#include "EntityTestUtils.h"
#include "ReplicationEntityComponent.h"
#include "MeshEntityComponent.h"
#include "SceneGraphPhysicsTests.h"
#include "SimulationEntity.h"

#include "Misc/AutomationTest.h"

#include "Tests/NetTestHelpers.h"

#if WITH_EDITOR
#if WITH_AUTOMATION_WORKER

namespace FEntityTest
{

BEGIN_DEFINE_SPEC(FEntityReplication_StableMeshSwap, "SceneGraph.Replication(EditorOnly).Stable Entity.Mesh Swap", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	FSetupEntityNetTests SetupNetTests;
	TSharedPtr<UE::Net::FTestWorlds> TestWorld;
	uint32 ClientId = 0;

	UE::Net::FTestWorldInstance::FContext ServerContext;

	const FName StableEntityName = TEXT("StableMeshEntity");
	const FName StableMeshName = TEXT("StableMesh");
	const FName StableNeverReplicatedName = TEXT("StableNeverReplicated");

	verse::entity* ServerEntity = nullptr;
	verse::test_physics_cube_mesh_component* ServerStableMesh = nullptr;
	verse::test_component_never_replicate_condition* ServerStableNeverReplicated = nullptr;

	// The stable entity of each client, indexed by client id.
	TArray<TStrongObjectPtr<verse::entity>> ClientsStrongEntity;

	// Entities created by individual tests, cleaned up in AfterEach.
	TArray<TStrongObjectPtr<verse::entity>> TestEntities;

	verse::entity* GetStableEntityOfClient(uint32 Client) const
	{
		return ClientsStrongEntity.IsValidIndex(Client) ? ClientsStrongEntity[Client].Get() : nullptr;
	}

	/** Outered to the root simulation entity so attaching to it does not rename the entity and clear RF_WasLoaded from the mesh. */
	verse::entity* CreateStableEntity(UWorld* World) const
	{
		verse::entity* Entity = NewObject<verse::entity>(ASimulationEntity::GetRootSimulationEntity(World), StableEntityName);
		Entity->SetFlags(RF_WasLoaded);

		verse::test_physics_cube_mesh_component* StableMesh = NewObject<verse::test_physics_cube_mesh_component>(Entity, StableMeshName);
		StableMesh->SetFlags(RF_WasLoaded);

		verse::test_component_never_replicate_condition* StableNeverReplicated = NewObject<verse::test_component_never_replicate_condition>(Entity, StableNeverReplicatedName);
		StableNeverReplicated->SetFlags(RF_WasLoaded);

		Entity->AddComponentsNative({ StableMesh, StableNeverReplicated });

		return Entity;
	}

	/** Join a new client and wait until its stable entity is attached by replication. */
	verse::entity* JoinInProgress(uint32& OutClientId)
	{
		OutClientId = TestWorld->ConnectNewClient();

		verse::entity* JIPClientEntity = GetStableEntityOfClient(OutClientId);
		if (JIPClientEntity)
		{
			TestWorld->TickAllUntil([JIPClientEntity]()
			{
				return JIPClientEntity->IsSimulating();
			});
		}

		return JIPClientEntity;
	}

END_DEFINE_SPEC(FEntityReplication_StableMeshSwap)

void FEntityReplication_StableMeshSwap::Define()
{
	BeforeEach([this]()
	{
		SetupNetTests.BeforeEach();

		TestWorld = MakeShared<UE::Net::FTestWorlds, ESPMode::ThreadSafe>(EReplicationSystem::Iris);
		TestWorld->SetDescription(GetTestFullName());
		SetupNetTests.OnTestWorldCreated(*TestWorld.Get());

		ServerContext = TestWorld->Server.GetTestContext();

		ServerEntity = CreateStableEntity(ServerContext.World);
		ServerStableMesh = ServerEntity->GetComponentByType<verse::test_physics_cube_mesh_component>();
		ServerStableNeverReplicated = ServerEntity->GetComponentByType<verse::test_component_never_replicate_condition>();
		ASimulationEntity::GetRootSimulationEntity(ServerContext.World)->AddEntitiesNative({ ServerEntity });

		// Client entities stay out of the simulation until replication attaches them, like a prefab instance spawned during the session.
		SetupNetTests.SetClientPostLoadMapFunctor([this](UWorld* NewClientWorld, int32 NewClientId)
		{
			ClientsStrongEntity.Insert(TStrongObjectPtr<verse::entity>(CreateStableEntity(NewClientWorld)), NewClientId);
		});

		ClientId = TestWorld->ConnectNewClient();

		verse::entity* ClientEntity = GetStableEntityOfClient(ClientId);
		ENTITY_TEST_NOT_NULL(TEXT("Client stable entity exists"), ClientEntity);

		const bool bIsSimulating = TestWorld->TickAllUntil([ClientEntity]()
		{
			return ClientEntity->IsSimulating();
		});
		ENTITY_TEST_TRUE(TEXT("Client stable entity is simulating"), bIsSimulating);

		ENTITY_TEST_TRUE(TEXT("Client stable entity is bound"), TestWorld->FindReplicatedObjectOnClient(ServerEntity, ClientId) == ClientEntity);

		ENTITY_TEST_TRUE(TEXT("Client stable mesh is bound"), TestWorld->FindReplicatedObjectOnClient(ServerStableMesh, ClientId) == ClientEntity->GetComponentByType<verse::test_physics_cube_mesh_component>());
	});

	AfterEach([this]()
	{
		for (TStrongObjectPtr<verse::entity>& ClientEntity : ClientsStrongEntity)
		{
			if (ClientEntity)
			{
				ClientEntity->RemoveFromParent();
				FEntityTestHelpers::RemoveTedsEntityData(ClientEntity.Get());
			}
		}
		ClientsStrongEntity.Empty();

		for (TStrongObjectPtr<verse::entity>& TestEntity : TestEntities)
		{
			TestEntity->RemoveFromParent();
			FEntityTestHelpers::RemoveTedsEntityData(TestEntity.Get());
		}
		TestEntities.Empty();

		if (ServerEntity)
		{
			ServerEntity->RemoveFromParent();
			FEntityTestHelpers::RemoveTedsEntityData(ServerEntity);
		}

		ServerEntity = nullptr;
		ServerStableMesh = nullptr;
		ServerStableNeverReplicated = nullptr;

		if (TestWorld.Get())
		{
			TestWorld->TickAll();
		}

		TestWorld = nullptr;

		SetupNetTests.AfterEach();
	});

	It("Swap back to the stable mesh after a join in progress", [this]()
	{
		// Keep the removed stable mesh alive on the server so it can be added back.
		TStrongObjectPtr<verse::test_physics_cube_mesh_component> StrongServerStableMesh(ServerStableMesh);

		verse::test_physics_sphere_mesh_component* ServerDynamicMesh = nullptr;
		{
			ServerStableMesh->RemoveFromEntity();

			ServerDynamicMesh = ServerEntity->CreateComponentNative<verse::test_physics_sphere_mesh_component>();
			ENTITY_TEST_NOT_NULL(TEXT("Server dynamic mesh was created"), ServerDynamicMesh);

			TestWorld->TickAll();
		}

		const uint32 ClientJIPId = TestWorld->ConnectNewClient();

		verse::entity* JIPClientEntity = GetStableEntityOfClient(ClientJIPId);
		ENTITY_TEST_NOT_NULL(TEXT("JIP client stable entity exists"), JIPClientEntity);

		{
			const bool bIsSimulating = TestWorld->TickAllUntil([JIPClientEntity]()
			{
				return JIPClientEntity->IsSimulating();
			});
			ENTITY_TEST_TRUE(TEXT("JIP client stable entity is simulating"), bIsSimulating);

			ENTITY_TEST_TRUE(TEXT("JIP client stable entity is bound"), TestWorld->FindReplicatedObjectOnClient(ServerEntity, ClientJIPId) == JIPClientEntity);

			verse::test_physics_sphere_mesh_component* JIPClientDynamicMesh = TestWorld->FindReplicatedObjectOnClient(ServerDynamicMesh, ClientJIPId);
			ENTITY_TEST_NOT_NULL(TEXT("JIP client instantiated the dynamic mesh"), JIPClientDynamicMesh);

			ENTITY_TEST_TRUE(TEXT("JIP client entity uses the dynamic mesh"), JIPClientEntity->GetComponentByType<verse::mesh_component>() == JIPClientDynamicMesh);
		}

		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);

		{
			ServerDynamicMesh->RemoveFromEntity();

			const bool bWasAdded = ServerEntity->AddComponentsNative({ ServerStableMesh });
			ENTITY_TEST_TRUE(TEXT("Server stable mesh was added back"), bWasAdded);

			TestWorld->TickAll();
		}

		{
			verse::entity* ClientEntity = GetStableEntityOfClient(ClientId);

			verse::test_physics_cube_mesh_component* ClientStableMesh = TestWorld->FindReplicatedObjectOnClient(ServerStableMesh, ClientId);
			ENTITY_TEST_NOT_NULL(TEXT("Client resolved the stable mesh"), ClientStableMesh);

			ENTITY_TEST_TRUE(TEXT("Client entity swapped back to the stable mesh"), ClientEntity->GetComponentByType<verse::mesh_component>() == ClientStableMesh);
		}

		{
			verse::test_physics_cube_mesh_component* JIPClientStableMesh = TestWorld->FindReplicatedObjectOnClient(ServerStableMesh, ClientJIPId);
			ENTITY_TEST_NOT_NULL(TEXT("JIP client resolved the stable mesh"), JIPClientStableMesh);

			ENTITY_TEST_TRUE(TEXT("JIP client entity swapped back to the stable mesh"), JIPClientEntity->GetComponentByType<verse::mesh_component>() == JIPClientStableMesh);
		}
	});

	It("Removing a component multiple times", [this]()
	{
		const FName CreatedEntityName = TEXT("CreatedEntity");

		verse::entity* CreatedEntity = NewObject<verse::entity>(ASimulationEntity::GetRootSimulationEntity(ServerContext.World), CreatedEntityName);
		CreatedEntity->SetFlags(RF_WasLoaded);
		TestEntities.Emplace(CreatedEntity);

		verse::replication_component* ReplicationComponent = CreatedEntity->CreateComponentNative<verse::replication_component>();
		ENTITY_TEST_NOT_NULL(TEXT("Replication component was created"), ReplicationComponent);

		verse::test_physics_cube_mesh_component* StableMesh = NewObject<verse::test_physics_cube_mesh_component>(CreatedEntity, StableMeshName);
		StableMesh->SetFlags(RF_WasLoaded);
		CreatedEntity->AddComponentsNative({ StableMesh });

		// Keep the removed stable mesh alive on the server so it can be added back.
		const TStrongObjectPtr<verse::test_physics_cube_mesh_component> StrongStableMesh(StableMesh);

		ENTITY_TEST_EQUAL(TEXT("Stable mesh is not initialized"), FComponentAutomationAccess::GetNotificationState(StableMesh), EEntityNotificationState::Created);

		// The client counterpart stays out of the simulation until replication binds it.
		verse::entity* ClientCreatedEntity = NewObject<verse::entity>(ASimulationEntity::GetRootSimulationEntity(TestWorld->GetClientContext(ClientId).World), CreatedEntityName);
		ClientCreatedEntity->SetFlags(RF_WasLoaded);
		TestEntities.Emplace(ClientCreatedEntity);

		verse::test_physics_cube_mesh_component* ClientStableMesh = NewObject<verse::test_physics_cube_mesh_component>(ClientCreatedEntity, StableMeshName);
		ClientStableMesh->SetFlags(RF_WasLoaded);
		ClientCreatedEntity->AddComponentsNative({ ClientStableMesh });

		const TWeakObjectPtr<verse::test_physics_cube_mesh_component> WeakClientStableMesh(ClientStableMesh);

		StableMesh->RemoveFromEntity();

		ENTITY_TEST_EQUAL(TEXT("Removed stable mesh class is recorded"), ReplicationComponent->GetComponentClassesRemoved().Num(), 1);

		StableMesh->RemoveFromEntity();

		ENTITY_TEST_EQUAL(TEXT("Removing a removed component doesn't add it again."), ReplicationComponent->GetComponentClassesRemoved().Num(), 1);

		const bool bWasAdded = CreatedEntity->AddComponentsNative({ StableMesh });
		ENTITY_TEST_TRUE(TEXT("Stable mesh was added back"), bWasAdded);

		StableMesh->RemoveFromEntity();

		ENTITY_TEST_EQUAL(TEXT("Removed stable mesh class is recorded once"), ReplicationComponent->GetComponentClassesRemoved().Num(), 1);

		ASimulationEntity::GetRootSimulationEntity(ServerContext.World)->AddEntitiesNative({ CreatedEntity });

		const bool bIsSimulating = TestWorld->TickAllUntil([ClientCreatedEntity]()
		{
			return ClientCreatedEntity->IsSimulating();
		});
		ENTITY_TEST_TRUE(TEXT("Client entity is simulating"), bIsSimulating);

		ENTITY_TEST_TRUE(TEXT("Client entity is bound"), TestWorld->FindReplicatedObjectOnClient(CreatedEntity, ClientId) == ClientCreatedEntity);

		ENTITY_TEST_NULL(TEXT("Client removed its stable mesh like the server did"), ClientCreatedEntity->GetComponentByType<verse::mesh_component>());

		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);

		ENTITY_TEST_TRUE(TEXT("Client keeps its removed stable mesh cached"), WeakClientStableMesh.IsValid());

		const bool bWasAddedBack = CreatedEntity->AddComponentsNative({ StableMesh });
		ENTITY_TEST_TRUE(TEXT("Server stable mesh was added back to the simulating entity"), bWasAddedBack);

		ENTITY_TEST_EQUAL(TEXT("Server no longer records the stable mesh class as removed"), ReplicationComponent->GetComponentClassesRemoved().Num(), 0);

		TestWorld->TickAll();

		ENTITY_TEST_TRUE(TEXT("Client binds the stable mesh to its cached instance"), TestWorld->FindReplicatedObjectOnClient(StableMesh, ClientId) == WeakClientStableMesh.Get());

		ENTITY_TEST_TRUE(TEXT("Client entity uses its original stable mesh"), ClientCreatedEntity->GetComponentByType<verse::mesh_component>() == WeakClientStableMesh.Get());
	});

	// COND_Never components are never replicated, so their lifetime stays local to each peer.
	Describe("COND_Never components", [this]()
	{
		It("Server removal does not remove it on a connected client", [this]()
		{
			ServerStableNeverReplicated->RemoveFromEntity();

			TestWorld->TickAll(5);

			verse::entity* ClientEntity = GetStableEntityOfClient(ClientId);
			verse::test_component_never_replicate_condition* ClientStableNeverReplicated = ClientEntity->GetComponentByType<verse::test_component_never_replicate_condition>();
			ENTITY_TEST_NOT_NULL(TEXT("Client keeps its stable COND_Never component"), ClientStableNeverReplicated);
		});

		It("Server removal does not remove it on a join in progress client", [this]()
		{
			ServerStableNeverReplicated->RemoveFromEntity();

			TestWorld->TickAll();

			uint32 ClientJIPId = 0;
			verse::entity* JIPClientEntity = JoinInProgress(ClientJIPId);
			ENTITY_TEST_NOT_NULL(TEXT("JIP client stable entity exists"), JIPClientEntity);
			ENTITY_TEST_TRUE(TEXT("JIP client stable entity is simulating"), JIPClientEntity->IsSimulating());

			ENTITY_TEST_NOT_NULL(TEXT("JIP client keeps its stable COND_Never component"), JIPClientEntity->GetComponentByType<verse::test_component_never_replicate_condition>());
		});

		It("Server removal and re-add does not remove it on a join in progress client", [this]()
		{
			TStrongObjectPtr<verse::test_component_never_replicate_condition> StrongServerStableNeverReplicated(ServerStableNeverReplicated);

			ServerStableNeverReplicated->RemoveFromEntity();

			TestWorld->TickAll();

			const bool bWasAdded = ServerEntity->AddComponentsNative({ ServerStableNeverReplicated });
			ENTITY_TEST_TRUE(TEXT("Server stable COND_Never component was added back"), bWasAdded);

			TestWorld->TickAll();

			uint32 ClientJIPId = 0;
			verse::entity* JIPClientEntity = JoinInProgress(ClientJIPId);
			ENTITY_TEST_NOT_NULL(TEXT("JIP client stable entity exists"), JIPClientEntity);
			ENTITY_TEST_TRUE(TEXT("JIP client stable entity is simulating"), JIPClientEntity->IsSimulating());

			ENTITY_TEST_NOT_NULL(TEXT("JIP client keeps its stable COND_Never component"), JIPClientEntity->GetComponentByType<verse::test_component_never_replicate_condition>());
		});

		It("Client removal caches it so it can be added back", [this]()
		{
			verse::entity* ClientEntity = GetStableEntityOfClient(ClientId);
			verse::test_component_never_replicate_condition* ClientStableNeverReplicated = ClientEntity->GetComponentByType<verse::test_component_never_replicate_condition>();
			ENTITY_TEST_NOT_NULL(TEXT("Client has its stable COND_Never component"), ClientStableNeverReplicated);

			TWeakObjectPtr<verse::test_component_never_replicate_condition> WeakClientStableNeverReplicated(ClientStableNeverReplicated);

			ClientStableNeverReplicated->RemoveFromEntity();

			CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);

			ENTITY_TEST_TRUE(TEXT("Removed stable COND_Never component survives GC"), WeakClientStableNeverReplicated.IsValid());

			const bool bWasAdded = ClientEntity->AddComponentsNative({ WeakClientStableNeverReplicated.Get() });
			ENTITY_TEST_TRUE(TEXT("Stable COND_Never component was added back on the client"), bWasAdded);

			TestWorld->TickAll();

			ENTITY_TEST_TRUE(TEXT("Client entity uses the same stable COND_Never component"), ClientEntity->GetComponentByType<verse::test_component_never_replicate_condition>() == WeakClientStableNeverReplicated.Get());
		});
	});
}

} // namespace FEntityTest

#endif // WITH_AUTOMATION_WORKER
#endif // WITH_EDITOR
