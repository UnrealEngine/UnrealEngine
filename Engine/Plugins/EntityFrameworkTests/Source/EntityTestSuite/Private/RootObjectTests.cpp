// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "RootObjectTests.h"

#include "EntityTestUtils.h"
#include "EntityPrefab.h"
#include "Engine/Engine.h"

#include "Tests/NetTestHelpers.h"

#if WITH_EDITOR
#include "ObjectTools.h"
#endif

#include "EntityTestSuite.test_rootobject_component.gen.ipp"
#include "EntityTestSuite.test_rootobject_holder_component.gen.ipp"
#include "EntityTestSuite.test_rootobject_native.gen.ipp"
#include "EntityTestSuite.test_rootobject.gen.ipp"

//------------------------------------------------------------------------
void UTestRootObjectNative::FillRootObjectReplicationParams(const UE::Net::FRootObjectReplicationParamsContext& Context, UE::Net::FRootObjectReplicationParams& OutParams) const
{
	ReplicationAdapter.FillRootObjectReplicationParams(Context, OutParams);
}

namespace verse
{

//------------------------------------------------------------------------

TEST_ROOTOBJECT_COMPONENT_IMPL()

void test_rootobject_component::OnInitialized()
{
	Super::OnInitialized();

	if (GetRootObject())
	{
		GetRootObject()->ReplicationAdapter.InitAdapter(GetRootObject());
		GetRootObject()->ReplicationAdapter.Configure(
			{
				.bIsAlwaysRelevant = true,
			});
	}
}

void test_rootobject_component::OnAddedToSceneInternal()
{
	Super::OnAddedToSceneInternal();

	if (GetRootObject())
	{
		GetRootObject()->WeakLevel = Entity->GetLevel();
	}
}

void test_rootobject_component::OnBeginSimulation()
{
	Super::OnBeginSimulation();

	if (GetRootObject())
	{
		GetRootObject()->ReplicationAdapter.StartReplication(Entity->GetLevel());
	}
}

void test_rootobject_component::OnEndSimulation()
{
	Super::OnEndSimulation();

	if (GetRootObject() && !bSkipStopReplicationOnRootObject)
	{
		GetRootObject()->ReplicationAdapter.StopReplication();
	}
}



//------------------------------------------------------------------------

TEST_ROOTOBJECT_HOLDER_COMPONENT_IMPL()

//------------------------------------------------------------------------

TEST_ROOTOBJECT_IMPL()


} // end namespace verse

//------------------------------------------------------------------------

namespace FEntityTest
{
#if WITH_EDITOR
#if WITH_AUTOMATION_WORKER

BEGIN_DEFINE_SPEC(FEntityReplication_PrefabWithRootObjects, "SceneGraph.Replication(EditorOnly).Prefabs", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	struct FStableEntity
	{
		verse::entity* StableEntity = nullptr;
		verse::test_rootobject_component* Component = nullptr;
		verse::test_rootobject* RootObject = nullptr;
	};

	struct FPrefabEntity
	{
		// The top-level entity spawned via prefab
		verse::entity* DynamicEntity = nullptr;
		//verse::transform_component* Transform = nullptr;

		// The first stable child of the prefab
		FStableEntity ChildA;

		// The second stable child of the prefab
		FStableEntity ChildB;		
	};

	// Server entities
	FPrefabEntity ServerPrefabEntity;

	// Client entities
	FPrefabEntity ClientPrefabEntity;

	// The loaded prefab package to create entities from
	UEntityPrefab* PrefabAsset = nullptr;

	FSetupEntityNetTests SetupNetTests;

	uint32 ClientId = 0;
	TUniquePtr<UE::Net::FTestWorlds> TestWorld;
	UE::Net::FTestWorldInstance::FContext ServerContext;
	UE::Net::FTestWorldInstance::FContext ClientContext;

	verse::simulation_entity* ServerSimulation = nullptr;

	FPrefabEntity CachePrefabEntity(verse::entity* Entity)
	{
		if (!Entity)
		{
			return {};
		}

		FPrefabEntity PrefabCache;
		PrefabCache.DynamicEntity = Entity;

		const TArray<TNonNullPtr<verse::entity>>& ChildEntities = Entity->GetEntities();

		// Find ChildA
		{
			const TNonNullPtr<verse::entity>* FoundChildA = ChildEntities.FindByPredicate([](const TNonNullPtr<verse::entity>& Entity)
			{
				return Entity->GetName().Contains(TEXT("StableChildA"));
			});

			if (!FoundChildA)
			{
				return {};
			}
		
			PrefabCache.ChildA.StableEntity = FoundChildA->Get();
			PrefabCache.ChildA.Component = PrefabCache.ChildA.StableEntity->GetComponentByType<verse::test_rootobject_component>();
			if (!PrefabCache.ChildA.Component)
			{
				return {};
			}

			PrefabCache.ChildA.RootObject = PrefabCache.ChildA.Component->TestRootObject.Get().IsSet() ? PrefabCache.ChildA.Component->TestRootObject.Get().GetValue().Get() : nullptr;
		}

		// Find ChildB
		{
			const TNonNullPtr<verse::entity>* FoundChildB = ChildEntities.FindByPredicate([](const TNonNullPtr<verse::entity>& Entity)
			{
				return Entity->GetName().Contains(TEXT("StableChildB"));
			});

			if (!FoundChildB)
			{
				return {};
			}
		
			PrefabCache.ChildB.StableEntity = FoundChildB->Get();
			PrefabCache.ChildB.Component = PrefabCache.ChildB.StableEntity->GetComponentByType<verse::test_rootobject_component>();
			if (!PrefabCache.ChildB.Component)
			{
				return {};
			}

			PrefabCache.ChildB.RootObject = PrefabCache.ChildB.Component->TestRootObject.Get().IsSet() ? PrefabCache.ChildB.Component->TestRootObject.Get().GetValue().Get() : nullptr;
		}

		return PrefabCache;
	}

END_DEFINE_SPEC(FEntityReplication_PrefabWithRootObjects)

void FEntityReplication_PrefabWithRootObjects::Define()
{
	BeforeEach([this]()
	{
		using namespace UE::Net;

		SetupNetTests.BeforeEach();

		TestWorld.Reset(new FTestWorlds(EReplicationSystem::Iris));
		TestWorld->SetDescription(GetTestFullName());
		SetupNetTests.OnTestWorldCreated(*(TestWorld.Get()));

		ServerContext = TestWorld->Server.GetTestContext();
		ServerSimulation = ASimulationEntity::GetRootSimulationEntity(ServerContext.World);

		// Connect a client
		ClientId = TestWorld->ConnectNewClient();
		ClientContext = TestWorld->Clients[ClientId].GetTestContext();

		// Change the netdriver relevant timeout from 5secs to 1 frame.
		ServerContext.NetDriver->RelevantTimeout = TestWorld->GetTickDeltaSeconds();

		// Move the client's pawn to Zero
		TestWorld->MovePlayerToLocation(ClientId, FVector(0.0));

		PrefabAsset = FEntityTestHelpers::LoadPrefabAsset(TEXT("/EntityFrameworkTests/ReplicationTest"), TEXT("Prefab_RepTest_Entity_WithRootObjects"));
		ENTITY_TEST_NOT_NULL(TEXT("Could not create prefab asset from file: Prefab_RepTest_Entity_WithRootObjects"), PrefabAsset);
	});

	AfterEach([this]()
	{
		TestWorld.Reset();

		SetupNetTests.AfterEach();
	});

	Describe("Prefab with embedded root object", [this]()
	{ 
		It("Spawning Prefab", [this]()
		{
			TSubclassOf<verse::entity> EntityClass = PrefabAsset->GeneratedClass.Get();
			{
				verse::entity* ServerSpawnedEntity = ServerSimulation->CreateEntityNative(EntityClass);
				ENTITY_TEST_NOT_NULL(TEXT("Entity spawned from prefab"), ServerSpawnedEntity);

				ServerPrefabEntity = CachePrefabEntity(ServerSpawnedEntity);
				ENTITY_TEST_NOT_NULL(TEXT("Server Entity matches the expected prefab"), ServerPrefabEntity.DynamicEntity);

				ENTITY_TEST_TRUE(TEXT("Prefab ChildA Root Object int should be set to 50"), ServerPrefabEntity.ChildA.RootObject->ReplicatedInt.Get() == 50);

				ENTITY_TEST_TRUE(TEXT("Prefab ChildB Root Object int should be set to 100"), ServerPrefabEntity.ChildB.RootObject->ReplicatedInt.Get() == 100);
			}

			TestWorld->TickAll();

			// Find the prefab on the client
			{
				verse::entity* ClientSpawedEntity = TestWorld->FindReplicatedObjectOnClient(ServerPrefabEntity.DynamicEntity);
				ENTITY_TEST_NOT_NULL(TEXT("Prefab entity replicated to the client"), ClientSpawedEntity);

				ClientPrefabEntity = CachePrefabEntity(ClientSpawedEntity);
				ENTITY_TEST_NOT_NULL(TEXT("Client Entity matches the expected prefab"), ClientPrefabEntity.DynamicEntity);

				// Validate the stable entities
				ENTITY_TEST_TRUE(TEXT("Client StableChildA matches the replicated one"), ClientPrefabEntity.ChildA.StableEntity == TestWorld->FindReplicatedObjectOnClient(ServerPrefabEntity.ChildA.StableEntity));
				ENTITY_TEST_TRUE(TEXT("Client StableChildB matches the replicated one"), ClientPrefabEntity.ChildB.StableEntity == TestWorld->FindReplicatedObjectOnClient(ServerPrefabEntity.ChildB.StableEntity));

				// Validate the stable components
				ENTITY_TEST_TRUE(TEXT("Client StableChildA->Component matches the replicated one"), ClientPrefabEntity.ChildA.Component == TestWorld->FindReplicatedObjectOnClient(ServerPrefabEntity.ChildA.Component));
				ENTITY_TEST_TRUE(TEXT("Client StableChildB->Component matches the replicated one"), ClientPrefabEntity.ChildB.Component == TestWorld->FindReplicatedObjectOnClient(ServerPrefabEntity.ChildB.Component));

				// Validate the stable root objects
				ENTITY_TEST_TRUE(TEXT("Client StableChildA->RootObject matches the replicated one"), ClientPrefabEntity.ChildA.RootObject == TestWorld->FindReplicatedObjectOnClient(ServerPrefabEntity.ChildA.RootObject));
				ENTITY_TEST_TRUE(TEXT("Client StableChildB->RootObject matches the replicated one"), ClientPrefabEntity.ChildB.RootObject == TestWorld->FindReplicatedObjectOnClient(ServerPrefabEntity.ChildB.RootObject));
			}

			// Test replication of the root objects
			{
				ServerPrefabEntity.ChildA.RootObject->ReplicatedInt.Set(55, ServerPrefabEntity.ChildA.RootObject);
				ServerPrefabEntity.ChildB.RootObject->ReplicatedInt.Set(111, ServerPrefabEntity.ChildB.RootObject);

				TestWorld->TickAll();

				ENTITY_TEST_TRUE(TEXT("Client StableChildA->RootObject replication works"), ClientPrefabEntity.ChildA.RootObject->ReplicatedInt.Get() == 55);
				ENTITY_TEST_TRUE(TEXT("Client StableChildB->RootObject replication works"), ClientPrefabEntity.ChildB.RootObject->ReplicatedInt.Get() == 111);
			}

			// Compare the outer of the root objects
			{
				ENTITY_TEST_TRUE(TEXT("Server ChildA.RootObject Outer is the component"), ServerPrefabEntity.ChildA.RootObject->GetOuter() == ServerPrefabEntity.ChildA.Component);

				ENTITY_TEST_TRUE(TEXT("Server ChildB.RootObject Outer is the component"), ServerPrefabEntity.ChildB.RootObject->GetOuter() == ServerPrefabEntity.ChildB.Component);

				ENTITY_TEST_TRUE(TEXT("Client ChildA.RootObject Outer is the transient package"), ClientPrefabEntity.ChildA.RootObject->GetOuter() == GetTransientPackage());

				ENTITY_TEST_TRUE(TEXT("Client ChildB.RootObject Outer is the transient package"), ClientPrefabEntity.ChildB.RootObject->GetOuter() == GetTransientPackage());
			}
		});

		It("Exposing Root Objects outside their prefab", [this]()
		{
			TSubclassOf<verse::entity> EntityClass = PrefabAsset->GeneratedClass.Get();
			{
				verse::entity* ServerSpawnedEntity = ServerSimulation->CreateEntityNative(EntityClass);
				ENTITY_TEST_NOT_NULL(TEXT("Entity spawned from prefab"), ServerSpawnedEntity);

				ServerPrefabEntity = CachePrefabEntity(ServerSpawnedEntity);
				ENTITY_TEST_NOT_NULL(TEXT("Server Entity matches the expected prefab"), ServerPrefabEntity.DynamicEntity);
			}

			TestWorld->TickAll();

			// Find the prefab on the client.
			{
				verse::entity* ClientSpawedEntity = TestWorld->FindReplicatedObjectOnClient(ServerPrefabEntity.DynamicEntity);
				ENTITY_TEST_NOT_NULL(TEXT("Prefab entity replicated to the client"), ClientSpawedEntity);
				ClientPrefabEntity = CachePrefabEntity(ClientSpawedEntity);
				ENTITY_TEST_NOT_NULL(TEXT("Client Entity matches the expected prefab"), ClientPrefabEntity.DynamicEntity);
			}

			// Spawn a separate entity that holds a reference to ChildA's root object
			verse::entity* ServerHolderEntity = nullptr;
			verse::test_rootobject_holder_component* ServerHolderComponent = nullptr;
			{
				ServerHolderEntity = NewObject<verse::entity>(ServerContext.World, TEXT("RootObjectHolder"));
				ServerHolderComponent = ServerHolderEntity->CreateComponentNative<verse::test_rootobject_holder_component>();
				TOptional<TNonNullPtr<verse::test_rootobject>> HeldValue(TNonNullPtr<verse::test_rootobject>(ServerPrefabEntity.ChildA.RootObject));
				ServerHolderComponent->HeldRootObject.Set(HeldValue, ServerHolderComponent);

				ServerSimulation->AddEntitiesNative({ ServerHolderEntity });
			}

			TestWorld->TickAll();

			verse::entity* ClientHolderEntity = nullptr;
			verse::test_rootobject_holder_component* ClientHolderComponent = nullptr;
			{
				ClientHolderEntity = TestWorld->FindReplicatedObjectOnClient(ServerHolderEntity);
				ENTITY_TEST_NOT_NULL(TEXT("Holder entity is replicated to the client"), ClientHolderEntity);

				ClientHolderComponent = TestWorld->FindReplicatedObjectOnClient(ServerHolderComponent);
				ENTITY_TEST_NOT_NULL(TEXT("Holder component is replicated to the client"), ClientHolderComponent);

				ENTITY_TEST_TRUE(TEXT("Client holder component references the root object"), ClientHolderComponent->HeldRootObject.Get().IsSet());

				ENTITY_TEST_TRUE(TEXT("Client holder component references the root object"), ClientHolderComponent->HeldRootObject.Get().GetValue().IsInitialized());

				verse::test_rootobject* ClientHolderRootObject = ClientHolderComponent->HeldRootObject.Get().GetValue().Get();
				ENTITY_TEST_NOT_NULL(TEXT("Client holder component references the root object"), ClientHolderRootObject);

				ENTITY_TEST_TRUE(TEXT("Client holder component property is the right root object"), ClientHolderRootObject == ClientPrefabEntity.ChildA.RootObject);
			}

			// Cache the RootObjects that will be made autonomous even after the prefab is removed
			TWeakObjectPtr<verse::test_rootobject> ServerWeakRootObject = ServerPrefabEntity.ChildA.RootObject;
			TWeakObjectPtr<verse::test_rootobject> ClientWeakRootObject = ClientPrefabEntity.ChildA.RootObject;
			
			{
				ENTITY_TEST_NOT_NULL(TEXT("Server Embedded RootObject exists"), ServerWeakRootObject.Get());
				ENTITY_TEST_NOT_NULL(TEXT("Client Embedded RootObject exists"), ClientWeakRootObject.Get());
				ENTITY_TEST_TRUE(TEXT("Client RootObject matches the replicated server one"), ClientWeakRootObject.Get() == TestWorld->FindReplicatedObjectOnClient(ServerWeakRootObject.Get()));
			}

			// Remove ChildA from it's parent
			{
				// Make sure the root object doesn't stop replication when the entity is removed.
				ServerPrefabEntity.ChildA.Component->bSkipStopReplicationOnRootObject = true;

				// Remove ChildA from its parent on the server.
				ENTITY_TEST_TRUE(TEXT("Server ChildA removed from parent"), ServerPrefabEntity.ChildA.StableEntity->RemoveFromParentNative());

				ServerWeakRootObject->ReplicatedInt.Set(111, ServerWeakRootObject.Get());
			}

			TestWorld->TickAll();

			// Verify the root object is still replicating after the entity is detached.
			{
				ENTITY_TEST_TRUE(TEXT("Server RootObject is still valid"), ServerWeakRootObject.IsValid());
				ENTITY_TEST_TRUE(TEXT("Client RootObject is still valid"), ClientWeakRootObject.IsValid());

				ENTITY_TEST_TRUE(TEXT("Server RootObject still replicated on client after RemoveFromParent"), TestWorld->FindReplicatedObjectOnClient(ServerWeakRootObject.Get()) == ClientWeakRootObject.Get());

				ENTITY_TEST_TRUE(TEXT("Server RootObject replication works after RemoveFromParent"), ClientWeakRootObject->ReplicatedInt.Get() == 111);
			}

			// Now remove the entire prefab entity and test the impact of garbage collection
			{
				FWeakObjectPtr ServerWeakPrefabEntity(ServerPrefabEntity.DynamicEntity);
				FWeakObjectPtr ClientWeakPrefabEntity(ClientPrefabEntity.DynamicEntity);

				ServerPrefabEntity.DynamicEntity->RemoveFromParent();

				CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);

				ENTITY_TEST_TRUE(TEXT("Server RootObject is still valid"), ServerWeakRootObject.IsValid());

				// Here the prefab entity will still be in memory because the RootObject's Outer still points to it.
				ENTITY_TEST_TRUE(TEXT("Server Prefab entity was not garbage collected"), ServerWeakPrefabEntity.IsValid());
				ENTITY_TEST_TRUE(TEXT("Server Prefab entity's Outer is still the original component"), ServerWeakRootObject->GetOuter() == ServerPrefabEntity.ChildA.Component);

				// Rename the RootObject to change it`s Outer to the transient level
				ServerWeakRootObject->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors | REN_DoNotDirty);

				CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);

				ENTITY_TEST_TRUE(TEXT("Server RootObject is still valid"), ServerWeakRootObject.IsValid());

				ServerPrefabEntity = {};
				ClientPrefabEntity = {};

				ENTITY_TEST_FALSE(TEXT("Server Prefab entity has been destroyed"), ServerWeakPrefabEntity.IsValid());

				// Here the client prefab entity is still valid because the replication system hasn't detached it yet.
				ENTITY_TEST_TRUE(TEXT("Client Prefab entity is still valid"), ClientWeakPrefabEntity.IsValid());
			}
			
			// Tick so the prefab entity stops replicating to the client
			ServerWeakRootObject->ReplicatedInt.Set(222, ServerWeakRootObject.Get());
			
			TestWorld->TickAll();

			// Test the client root object
			{
				ENTITY_TEST_TRUE(TEXT("Client RootObject is still valid"), ClientWeakRootObject.IsValid());

				ENTITY_TEST_TRUE(TEXT("Server RootObject still replicated on client after GC"), TestWorld->FindReplicatedObjectOnClient(ServerWeakRootObject.Get()) == ClientWeakRootObject);

				ENTITY_TEST_TRUE(TEXT("Server RootObject replication works after GC"), ClientWeakRootObject->ReplicatedInt.Get() == 222);
			}

			{
				ENTITY_TEST_TRUE(TEXT("Client Holder Component is still set to the root object"), ClientHolderComponent->HeldRootObject.Get().IsSet());

				// Stop replicating the root object
				ServerHolderComponent->HeldRootObject.Set(TOptional<TNonNullPtr<verse::test_rootobject>>(), ServerHolderComponent);
				ServerWeakRootObject->ReplicationAdapter.StopReplication();

				TestWorld->TickAll();

				ENTITY_TEST_FALSE(TEXT("Server RootObject no longer replicated after external StopReplication"), TestWorld->IsServerObjectReplicated(ServerWeakRootObject.Get()));


				ENTITY_TEST_FALSE(TEXT("Client Holder Component root object reference is not set anymore"), ClientHolderComponent->HeldRootObject.Get().IsSet());
			}
		});
	});
}

#endif // WITH_EDITOR
#endif // WITH_AUTOMATION_WORKER

} // end namespace FEntityTest