// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Component.h"
#include "Entity.h"
#include "EntityPrefab.h"
#include "EntityReplicationTestClasses.h"
#include "EntityTestUtils.h"
#include "PresentationComponent.h"
#include "ReplicationEntityComponent.h"
#include "SceneGraphUtil.h"
#include "SimulationEntity.h"
#include "TransformEntityComponent.h"

#include "Engine/NetConnection.h"
#include "GameFramework/PlayerController.h"

#include "Misc/AutomationTest.h"

#include "Player/VersePlayer.h"

#include "Tests/NetTestHelpers.h"

#if WITH_EDITOR
#if WITH_AUTOMATION_WORKER

namespace FEntityTest
{

/**
 * Tests for the per-player network filtering the presentation_component applies to its entity.
 *
 * An entity that only has a stable name still needs the filtering when one of its outers is dynamic, because the client never loads it on its own:
 * it is instantiated with, and destroyed along with, the dynamically spawned prefab that owns it. Only fully stable entities, which the client loads
 * from disk regardless of what the server sends, cannot be hidden by an exclusion filter and keep the component disabled.
 */
BEGIN_DEFINE_SPEC(FEntityReplication_Presentation, "SceneGraph.Replication(EditorOnly)", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	FSetupEntityNetTests SetupNetTests;

	TSharedPtr<UE::Net::FTestWorlds> TestWorld;

	uint32 ClientId = 0;
	uint32 Client2Id = 0;

	UE::Net::FTestWorldInstance::FContext ServerContext;
	UE::Net::FTestWorldInstance::FContext ClientContext;
	UE::Net::FTestWorldInstance::FContext Client2Context;

	verse::simulation_entity* ServerSimulation = nullptr;
	verse::simulation_entity* ClientSimulation = nullptr;
	verse::simulation_entity* Client2Simulation = nullptr;

	// ChildOne comes from the prefab template, so it has a stable name under a dynamically spawned root.
	verse::entity* ServerPrefabEntity = nullptr;
	verse::entity* ServerStableChild = nullptr;

	verse::player* GetPlayerOfClient(uint32 ClientIndex) const
	{
		return verse::player::GetPlayerForController(ServerContext.World, TestWorld->GetServerPlayerControllerOfClient(ClientIndex));
	}

	verse::entity* FindChildEntity(verse::entity* Entity, const FString& ChildName) const
	{
		if (Entity == nullptr)
		{
			return nullptr;
		}

		const TArray<TNonNullPtr<verse::entity>> ChildEntities = Entity->GetEntities();
		const TNonNullPtr<verse::entity>* FoundChild = ChildEntities.FindByPredicate([&ChildName](const TNonNullPtr<verse::entity>& ChildEntity)
		{
			return ChildEntity->GetName().Equals(ChildName);
		});

		return FoundChild ? FoundChild->Get() : nullptr;
	}

	/** Spawn the prefab at the origin, where both connected clients are, so relevancy is only ever decided by the presentation filter. */
	void SpawnServerPrefab()
	{
		UEntityPrefab* PrefabAsset = FEntityTestHelpers::LoadPrefabAsset(TEXT("/EntityFramework/ReplicationTest"), TEXT("Prefab_RepTest_ParentChild"));
		ENTITY_TEST_NOT_NULL(TEXT("Prefab asset Prefab_RepTest_ParentChild loaded"), PrefabAsset);

		ServerPrefabEntity = ServerSimulation->CreateEntityNative(TSubclassOf<verse::entity>(PrefabAsset->GeneratedClass.Get()));
		ENTITY_TEST_NOT_NULL(TEXT("Prefab root spawned on the server"), ServerPrefabEntity);

		ServerStableChild = FindChildEntity(ServerPrefabEntity, TEXT("ChildOne"));
		ENTITY_TEST_NOT_NULL(TEXT("Server prefab owns ChildOne"), ServerStableChild);

		UE::SceneGraphAPI::SetGlobalFTransform(ServerPrefabEntity, FTransform(FVector::ZeroVector));
	}

	verse::entity* ServerPresentedParent = nullptr;
	verse::entity* ServerPresentedChild = nullptr;
	verse::entity* ServerPresentedGrandChild = nullptr;
	verse::test_replication_component* ServerChildTestComponent = nullptr;
	verse::test_replication_component* ServerGrandChildTestComponent = nullptr;

	/** Spawn a parent presentable only to Player, with a replicated child and grandchild, the way a player's viewport root holds its widgets. */
	void SpawnServerHierarchyPresentableTo(verse::player* Player)
	{
		ServerPresentedParent = NewObject<verse::entity>(ServerContext.World);
		ServerPresentedParent->CreateComponentNative<verse::test_replication_component>();

		ServerPresentedChild = NewObject<verse::entity>(ServerContext.World);
		ServerChildTestComponent = ServerPresentedChild->CreateComponentNative<verse::test_replication_component>();

		ServerPresentedGrandChild = NewObject<verse::entity>(ServerContext.World);
		ServerGrandChildTestComponent = ServerPresentedGrandChild->CreateComponentNative<verse::test_replication_component>();

		ServerPresentedChild->AddEntitiesNative({ ServerPresentedGrandChild });
		ServerPresentedParent->AddEntitiesNative({ ServerPresentedChild });
		ServerSimulation->AddEntitiesNative({ ServerPresentedParent });

		verse::presentation_component* ServerPrezComponent = ServerPresentedParent->CreateComponentNative<verse::presentation_component>();
		ServerPrezComponent->SetPresentableTo({ Player });
	}

	bool IsClientConnected(int32 ClientIndex) const
	{
		const UNetDriver* ClientNetDriver = TestWorld->GetClientContext(ClientIndex).NetDriver;
		return ClientNetDriver && ClientNetDriver->ServerConnection && ClientNetDriver->ServerConnection->GetConnectionState() == USOCK_Open;
	}

END_DEFINE_SPEC(FEntityReplication_Presentation)

void FEntityReplication_Presentation::Define()
{
	using namespace UE::Net;

	BeforeEach([this]()
	{
		SetupNetTests.AddTempCVar(TEXT("Entity.Net.RemoveReplicatedChildEntityOnAttach"), true);
		SetupNetTests.BeforeEach();

		TestWorld = MakeShared<UE::Net::FTestWorlds, ESPMode::ThreadSafe>(EReplicationSystem::Iris);
		TestWorld->SetDescription(GetTestFullName());
		SetupNetTests.OnTestWorldCreated(*TestWorld.Get());

		ClientId = TestWorld->ConnectNewClient();
		Client2Id = TestWorld->ConnectNewClient();

		ServerContext = TestWorld->Server.GetTestContext();
		ClientContext = TestWorld->Clients[ClientId].GetTestContext();
		Client2Context = TestWorld->Clients[Client2Id].GetTestContext();

		// Change the netdriver relevant timeout from 5secs to 1 frame.
		ServerContext.NetDriver->RelevantTimeout = TestWorld->GetTickDeltaSeconds();

		TestWorld->MovePlayerToLocation(ClientId, FVector(0.0));
		TestWorld->MovePlayerToLocation(Client2Id, FVector(0.0));

		ServerSimulation = ASimulationEntity::GetRootSimulationEntity(ServerContext.World);
		ENTITY_TEST_NOT_NULL(TEXT("Server simulation entity exists"), ServerSimulation);

		ClientSimulation = ASimulationEntity::GetRootSimulationEntity(ClientContext.World);
		ENTITY_TEST_NOT_NULL(TEXT("Client 1 simulation entity exists"), ClientSimulation);

		Client2Simulation = ASimulationEntity::GetRootSimulationEntity(Client2Context.World);
		ENTITY_TEST_NOT_NULL(TEXT("Client 2 simulation entity exists"), Client2Simulation);
	});

	AfterEach([this]()
	{
		if (ServerPrefabEntity)
		{
			ServerPrefabEntity->RemoveFromParent();
			FEntityTestHelpers::RemoveTedsEntityData(ServerPrefabEntity);
		}

		ServerPrefabEntity = nullptr;
		ServerStableChild = nullptr;

		ServerPresentedParent = nullptr;
		ServerPresentedChild = nullptr;
		ServerPresentedGrandChild = nullptr;
		ServerChildTestComponent = nullptr;
		ServerGrandChildTestComponent = nullptr;

		if (TestWorld.Get())
		{
			// Need to tick after getting the ack from the client to release references.
			TestWorld->TickAll();
			TestWorld->TickAll();
		}

		TestWorld = nullptr;

		SetupNetTests.AfterEach();
	});

	Describe("Presentation Component Test", [this]()
	{
		It("Dynamic Entity", [this]()
		{
			// Createa a dynamic entity
			verse::entity* ServerDynamicEntity = NewObject<verse::entity>(ServerContext.World);

			ASimulationEntity::GetRootSimulationEntity(ServerContext.World)->AddEntitiesNative({ ServerDynamicEntity });

			verse::test_replication_component* ServerTestComponent = FEntityAutomationAccess::CreateComponent<verse::test_replication_component>(ServerDynamicEntity);
			
			TestWorld->TickAll();

			// Test normal replication of the entity
			{
				ENTITY_TEST_TRUE(TEXT("ClientEntity should exist on client 1"), TestWorld->DoesReplicatedObjectExistOnClient(ServerDynamicEntity, ClientId));

				ENTITY_TEST_TRUE(TEXT("ClientEntity should exist on client 2"), TestWorld->DoesReplicatedObjectExistOnClient(ServerDynamicEntity, Client2Id));

				ENTITY_TEST_TRUE(TEXT("Clients have unique entities"), TestWorld->FindReplicatedObjectOnClient(ServerDynamicEntity, ClientId) != TestWorld->FindReplicatedObjectOnClient(ServerDynamicEntity, Client2Id));

				const double VarValue = 1111.0;
				ServerTestComponent->VarFloat.Set(VarValue, ServerTestComponent);

				TestWorld->TickAll();

				ENTITY_TEST_TRUE(TEXT("TestComponent replicated to client 1"), TestWorld->FindReplicatedObjectOnClient<verse::test_replication_component>(ServerTestComponent, ClientId)->VarFloat.Get() == VarValue);

				ENTITY_TEST_TRUE(TEXT("TestComponent replicated to client 2"), TestWorld->FindReplicatedObjectOnClient<verse::test_replication_component>(ServerTestComponent, Client2Id)->VarFloat.Get() == VarValue);
			}

			// Filter out the entity for client 2 via the presentation_component
			{
				verse::presentation_component* ServerPrezComponent = ServerDynamicEntity->CreateComponentNative<verse::presentation_component>();

				verse::player* Player1 = verse::player::GetPlayerForController(ServerContext.World, TestWorld->GetServerPlayerControllerOfClient(ClientId));

				ENTITY_TEST_NOT_NULL(TEXT("Verse::Player1 should exist"), Player1);

				ServerPrezComponent->SetPresentableTo( { Player1 });
			}

			TestWorld->TickAll();

			// Test that the filter worked
			{
				ENTITY_TEST_TRUE(TEXT("ClientEntity should exist on client 1"), TestWorld->DoesReplicatedObjectExistOnClient(ServerDynamicEntity, ClientId));

				ENTITY_TEST_FALSE(TEXT("ClientEntity should NOT exist on client 2"), TestWorld->DoesReplicatedObjectExistOnClient(ServerDynamicEntity, Client2Id));

				const double VarValue = 2222.0;
				ServerTestComponent->VarFloat.Set(VarValue, ServerTestComponent);

				TestWorld->TickAll();

				ENTITY_TEST_TRUE(TEXT("TestComponent replicated to client 1"), TestWorld->FindReplicatedObjectOnClient<verse::test_replication_component>(ServerTestComponent, ClientId)->VarFloat.Get() == VarValue);
			}

			// Make the entity relevant to client 2 and not client 1
			{
				verse::presentation_component* ServerPrezComponent = ServerDynamicEntity->GetComponentByType<verse::presentation_component>();

				verse::player* Player2 = verse::player::GetPlayerForController(ServerContext.World, TestWorld->GetServerPlayerControllerOfClient(Client2Id));

				ENTITY_TEST_NOT_NULL(TEXT("Verse::Player2 should exist"), Player2);

				ServerPrezComponent->SetPresentableTo({ Player2 });
			}

			TestWorld->TickAll(30);

			// Test that the new filter rules worked
			{
				ENTITY_TEST_FALSE(TEXT("ClientEntity should NOT exist on client 1"), TestWorld->DoesReplicatedObjectExistOnClient(ServerDynamicEntity, ClientId));

				ENTITY_TEST_TRUE(TEXT("ClientEntity should exist on client 2"), TestWorld->DoesReplicatedObjectExistOnClient(ServerDynamicEntity, Client2Id));

				TestWorld->TickAll();

				const double VarValue = 2222.0;

				ENTITY_TEST_TRUE(TEXT("TestComponent replicated to client 2"), TestWorld->FindReplicatedObjectOnClient<verse::test_replication_component>(ServerTestComponent, Client2Id)->VarFloat.Get() == VarValue);
			}
		});

		It("On a parent entity", [this]()
		{
			// Create a dynamic entity
			verse::entity* ServerParentEntity = NewObject<verse::entity>(ServerContext.World);
			ServerParentEntity->CreateComponentNative<verse::test_replication_component>();

			// Give it a child entity
			verse::entity* ServerChildEntity = NewObject<verse::entity>(ServerContext.World);
			ServerChildEntity->CreateComponentNative<verse::test_replication_component>();
			ServerParentEntity->AddEntitiesNative({ ServerChildEntity });

			// Add it to the simulation
			ASimulationEntity::GetRootSimulationEntity(ServerContext.World)->AddEntitiesNative({ ServerParentEntity });

			TestWorld->TickAll();

			// The entities should be relevant to the client
			{
				ENTITY_TEST_TRUE(TEXT("ParentEntity should exist on client"), TestWorld->DoesReplicatedObjectExistOnClient(ServerParentEntity));

				ENTITY_TEST_TRUE(TEXT("ChildEntity should exist on client"), TestWorld->DoesReplicatedObjectExistOnClient(ServerChildEntity));
			}

			// Filter out the parent entity by adding a presentation_component
			{
				verse::presentation_component* ServerPrezComponent = ServerParentEntity->CreateComponentNative<verse::presentation_component>();
			}

			TestWorld->TickAllUntil([&]()
			{
				return TestWorld->DoesReplicatedObjectExistOnClient(ServerParentEntity) == false && TestWorld->DoesReplicatedObjectExistOnClient(ServerChildEntity) == false;
			});

			// Both entities should no longer be relevant
			{
				ENTITY_TEST_FALSE(TEXT("ParentEntity should no longer exist on client"), TestWorld->DoesReplicatedObjectExistOnClient(ServerParentEntity));

				ENTITY_TEST_FALSE(TEXT("ChildEntity should no longer exist on client"), TestWorld->DoesReplicatedObjectExistOnClient(ServerChildEntity));
			}

			// Remove the presentation filter
			{
				const bool bRemoved = ServerParentEntity->RemoveComponentOfType<verse::presentation_component>();
				ENTITY_TEST_TRUE(TEXT("Presentation component was removed"), bRemoved);
			}

			TestWorld->TickAllUntil([&]()
			{
				return TestWorld->DoesReplicatedObjectExistOnClient(ServerParentEntity) == true;
			});

			// The entities should be relevant on the client again
			{
				ENTITY_TEST_TRUE(TEXT("ParentEntity should exist again on the client"), TestWorld->DoesReplicatedObjectExistOnClient(ServerParentEntity));

				ENTITY_TEST_TRUE(TEXT("ChildEntity should exist again on the client"), TestWorld->DoesReplicatedObjectExistOnClient(ServerChildEntity));
			}
		});

		It("Dynamic entities with identical object names", [this]()
		{
			// Entity object names are only unique within their outer: cooked builds recycle FName numbers, so
			// two live runtime-spawned entities can share the same GetName() (FORT-1098760). Presentation
			// filtering must work regardless. The name-reuse path itself is compiled out of editor builds, so
			// this test constructs the name collision directly.
			// Two parents so the identically named children have distinct outers
			verse::entity* ServerParentA = NewObject<verse::entity>(ServerContext.World);
			ServerParentA->CreateComponentNative<verse::test_replication_component>();

			verse::entity* ServerParentB = NewObject<verse::entity>(ServerContext.World);
			ServerParentB->CreateComponentNative<verse::test_replication_component>();

			const FName DuplicatedName(TEXT("Presentation_DuplicateNamedEntity"));
			verse::entity* ServerChildA = NewObject<verse::entity>(ServerParentA, DuplicatedName);
			ServerChildA->CreateComponentNative<verse::test_replication_component>();

			verse::entity* ServerChildB = NewObject<verse::entity>(ServerParentB, DuplicatedName);
			ServerChildB->CreateComponentNative<verse::test_replication_component>();

			ServerParentA->AddEntitiesNative({ ServerChildA });
			ServerParentB->AddEntitiesNative({ ServerChildB });
			ASimulationEntity::GetRootSimulationEntity(ServerContext.World)->AddEntitiesNative({ ServerParentA, ServerParentB });

			TestWorld->TickAll();

			// Verify the collision precondition still holds now that the entities are attached and simulating:
			// identical object names under distinct outers. If a rename sneaks in anywhere above, fail loudly
			// instead of silently testing nothing.
			ENTITY_TEST_TRUE(TEXT("Children should share the same object name"), ServerChildA->GetFName() == ServerChildB->GetFName());
			ENTITY_TEST_TRUE(TEXT("Children should have distinct outers"), ServerChildA->GetOuter() != ServerChildB->GetOuter());

			// Both children should replicate to both clients before any filtering
			{
				ENTITY_TEST_TRUE(TEXT("ChildA should exist on client 1"), TestWorld->DoesReplicatedObjectExistOnClient(ServerChildA, ClientId));
				ENTITY_TEST_TRUE(TEXT("ChildB should exist on client 1"), TestWorld->DoesReplicatedObjectExistOnClient(ServerChildB, ClientId));
				ENTITY_TEST_TRUE(TEXT("ChildA should exist on client 2"), TestWorld->DoesReplicatedObjectExistOnClient(ServerChildA, Client2Id));
				ENTITY_TEST_TRUE(TEXT("ChildB should exist on client 2"), TestWorld->DoesReplicatedObjectExistOnClient(ServerChildB, Client2Id));
			}

			// Asymmetric filters: ChildA is presentable to Player1 only, ChildB to no one. If the two
			// identically named entities ended up sharing one Iris group, ChildB would inherit ChildA's
			// Player1 visibility.
			{
				verse::player* Player1 = verse::player::GetPlayerForController(ServerContext.World, TestWorld->GetServerPlayerControllerOfClient(ClientId));
				ENTITY_TEST_NOT_NULL(TEXT("Verse::Player1 should exist"), Player1);
				if (Player1 == nullptr)
				{
					return;
				}

				verse::presentation_component* ServerPrezComponentA = ServerChildA->CreateComponentNative<verse::presentation_component>();
				ENTITY_TEST_NOT_NULL(TEXT("ChildA presentation component should exist"), ServerPrezComponentA);
				if (ServerPrezComponentA == nullptr)
				{
					return;
				}
				ServerPrezComponentA->SetPresentableTo({ Player1 });

				verse::presentation_component* ServerPrezComponentB = ServerChildB->CreateComponentNative<verse::presentation_component>();
				ENTITY_TEST_NOT_NULL(TEXT("ChildB presentation component should exist"), ServerPrezComponentB);
				if (ServerPrezComponentB == nullptr)
				{
					return;
				}
				ServerPrezComponentB->SetPresentableTo({});
			}

			TestWorld->TickAllUntil([&]()
			{
				return TestWorld->DoesReplicatedObjectExistOnClient(ServerChildB, ClientId) == false && TestWorld->DoesReplicatedObjectExistOnClient(ServerChildA, Client2Id) == false && TestWorld->DoesReplicatedObjectExistOnClient(ServerChildB, Client2Id) == false;
			});

			// ChildA must be visible to client 1 only; ChildB must be hidden from everyone
			{
				ENTITY_TEST_TRUE(TEXT("ChildA should still exist on client 1"), TestWorld->DoesReplicatedObjectExistOnClient(ServerChildA, ClientId));
				ENTITY_TEST_FALSE(TEXT("ChildB should NOT exist on client 1"), TestWorld->DoesReplicatedObjectExistOnClient(ServerChildB, ClientId));
				ENTITY_TEST_FALSE(TEXT("ChildA should NOT exist on client 2"), TestWorld->DoesReplicatedObjectExistOnClient(ServerChildA, Client2Id));
				ENTITY_TEST_FALSE(TEXT("ChildB should NOT exist on client 2"), TestWorld->DoesReplicatedObjectExistOnClient(ServerChildB, Client2Id));
			}
		});

		It("Stable child of a dynamically spawned prefab is filtered per player", [this]()
		{
			SpawnServerPrefab();

			TestWorld->TickAll();

			// ChildOne has a stable name within the prefab, but the root it lives under was spawned at runtime.
			ENTITY_TEST_TRUE(TEXT("ChildOne has a stable name"), ServerStableChild->IsNameStableForNetworking());
			ENTITY_TEST_FALSE(TEXT("ChildOne is not fully stable"), ServerStableChild->IsFullNameStableForNetworking());

			ENTITY_TEST_TRUE(TEXT("ChildOne should initially replicate to client 1"), TestWorld->DoesReplicatedObjectExistOnClient(ServerStableChild, ClientId));
			ENTITY_TEST_TRUE(TEXT("ChildOne should initially replicate to client 2"), TestWorld->DoesReplicatedObjectExistOnClient(ServerStableChild, Client2Id));

			verse::player* Player1 = GetPlayerOfClient(ClientId);
			ENTITY_TEST_NOT_NULL(TEXT("Player of client 1 exists"), Player1);

			verse::player* Player2 = GetPlayerOfClient(Client2Id);
			ENTITY_TEST_NOT_NULL(TEXT("Player of client 2 exists"), Player2);

			verse::presentation_component* ServerPrezComponent = ServerStableChild->CreateComponentNative<verse::presentation_component>();
			ENTITY_TEST_NOT_NULL(TEXT("Presentation component created on ChildOne"), ServerPrezComponent);

			{
				ServerPrezComponent->SetPresentableTo({ Player1 });

				// A component that disabled itself reports every player as presentable, so this also proves the filtering is live on ChildOne.
				ENTITY_TEST_TRUE(TEXT("Player 1 is presentable"), ServerPrezComponent->LocalIsPresentableTo(Player1));
				ENTITY_TEST_FALSE(TEXT("Player 2 is not presentable"), ServerPrezComponent->LocalIsPresentableTo(Player2));

				TestWorld->TickAllUntil([&]()
				{
					return !TestWorld->DoesReplicatedObjectExistOnClient(ServerStableChild, Client2Id);
				});

				ENTITY_TEST_TRUE(TEXT("ChildOne still replicates to the presentable client 1"), TestWorld->DoesReplicatedObjectExistOnClient(ServerStableChild, ClientId));
				ENTITY_TEST_FALSE(TEXT("ChildOne no longer replicates to client 2"), TestWorld->DoesReplicatedObjectExistOnClient(ServerStableChild, Client2Id));

				ENTITY_TEST_TRUE(TEXT("The prefab root is unaffected on client 2"), TestWorld->DoesReplicatedObjectExistOnClient(ServerPrefabEntity, Client2Id));

				verse::entity* Client2PrefabEntity = TestWorld->FindReplicatedObjectOnClient(ServerPrefabEntity, Client2Id);
				ENTITY_TEST_NOT_NULL(TEXT("Prefab root exists on client 2"), Client2PrefabEntity);
				ENTITY_TEST_NULL(TEXT("Filtered out ChildOne is detached from the client 2 prefab"), FindChildEntity(Client2PrefabEntity, TEXT("ChildOne")));
			}

			{
				ServerPrezComponent->SetPresentableTo({ Player2 });

				TestWorld->TickAllUntil([&]()
				{
					return TestWorld->DoesReplicatedObjectExistOnClient(ServerStableChild, Client2Id)
						&& !TestWorld->DoesReplicatedObjectExistOnClient(ServerStableChild, ClientId);
				});

				ENTITY_TEST_FALSE(TEXT("ChildOne no longer replicates to client 1"), TestWorld->DoesReplicatedObjectExistOnClient(ServerStableChild, ClientId));
				ENTITY_TEST_TRUE(TEXT("ChildOne replicates again to client 2"), TestWorld->DoesReplicatedObjectExistOnClient(ServerStableChild, Client2Id));

				verse::entity* Client2PrefabEntity = TestWorld->FindReplicatedObjectOnClient(ServerPrefabEntity, Client2Id);
				ENTITY_TEST_NOT_NULL(TEXT("Prefab root still exists on client 2"), Client2PrefabEntity);

				verse::entity* Client2StableChild = FindChildEntity(Client2PrefabEntity, TEXT("ChildOne"));
				ENTITY_TEST_NOT_NULL(TEXT("ChildOne is attached again to the client 2 prefab"), Client2StableChild);
				ENTITY_TEST_TRUE(TEXT("The re-attached ChildOne is the replicated instance of the server ChildOne"), TestWorld->FindReplicatedObjectOnClient(ServerStableChild, Client2Id) == Client2StableChild);
				ENTITY_TEST_TRUE(TEXT("The re-attached ChildOne is simulating"), Client2StableChild->IsSimulating());
			}

			{
				ENTITY_TEST_TRUE(TEXT("Presentation component was removed"), ServerStableChild->RemoveComponentOfType<verse::presentation_component>());

				TestWorld->TickAllUntil([&]()
				{
					return TestWorld->DoesReplicatedObjectExistOnClient(ServerStableChild, ClientId)
						&& TestWorld->DoesReplicatedObjectExistOnClient(ServerStableChild, Client2Id);
				});

				ENTITY_TEST_TRUE(TEXT("ChildOne replicates to client 1 again"), TestWorld->DoesReplicatedObjectExistOnClient(ServerStableChild, ClientId));
				ENTITY_TEST_TRUE(TEXT("ChildOne replicates to client 2 again"), TestWorld->DoesReplicatedObjectExistOnClient(ServerStableChild, Client2Id));
			}
		});

		It("Stable prefab child hidden from everyone does not reach any client", [this]()
		{
			SpawnServerPrefab();

			TestWorld->TickAll();

			ENTITY_TEST_TRUE(TEXT("ChildOne should initially replicate to client 1"), TestWorld->DoesReplicatedObjectExistOnClient(ServerStableChild, ClientId));
			ENTITY_TEST_TRUE(TEXT("ChildOne should initially replicate to client 2"), TestWorld->DoesReplicatedObjectExistOnClient(ServerStableChild, Client2Id));

			// An empty presentable list hides the entity from every connection.
			ServerStableChild->CreateComponentNative<verse::presentation_component>();

			TestWorld->TickAllUntil([&]()
			{
				return !TestWorld->DoesReplicatedObjectExistOnClient(ServerStableChild, ClientId)
					&& !TestWorld->DoesReplicatedObjectExistOnClient(ServerStableChild, Client2Id);
			});

			ENTITY_TEST_FALSE(TEXT("ChildOne is hidden from client 1"), TestWorld->DoesReplicatedObjectExistOnClient(ServerStableChild, ClientId));
			ENTITY_TEST_FALSE(TEXT("ChildOne is hidden from client 2"), TestWorld->DoesReplicatedObjectExistOnClient(ServerStableChild, Client2Id));

			ENTITY_TEST_TRUE(TEXT("The prefab root remains relevant on client 1"), TestWorld->DoesReplicatedObjectExistOnClient(ServerPrefabEntity, ClientId));
			ENTITY_TEST_TRUE(TEXT("The prefab root remains relevant on client 2"), TestWorld->DoesReplicatedObjectExistOnClient(ServerPrefabEntity, Client2Id));
		});

		It("Fully stable entity keeps the presentation component disabled", [this]()
		{
			// No transform component, so the entity is always relevant and only the presentation filter could ever hide it.
			const FName StableEntityName = TEXT("Presentation_FullyStableEntity");
			verse::test_stable_entity* ServerStableEntity = NewObject<verse::test_stable_entity>(ServerContext.World, StableEntityName);
			verse::test_stable_entity* ClientStableEntity = NewObject<verse::test_stable_entity>(ClientContext.World, StableEntityName);
			verse::test_stable_entity* Client2StableEntity = NewObject<verse::test_stable_entity>(Client2Context.World, StableEntityName);

			ServerSimulation->AddEntitiesNative({ ServerStableEntity });
			ClientSimulation->AddEntitiesNative({ ClientStableEntity });
			Client2Simulation->AddEntitiesNative({ Client2StableEntity });

			TestWorld->TickAll();

			ENTITY_TEST_TRUE(TEXT("The test entity is fully stable"), ServerStableEntity->IsFullNameStableForNetworking());

			verse::replication_component* ServerRepComponent = ServerStableEntity->GetOrCreateComponentByType<verse::replication_component>();
			ENTITY_TEST_TRUE(TEXT("Replication is enabled, so only the stability check can disable the component"), ServerRepComponent->IsReplicationEnabled());

			verse::player* Player1 = GetPlayerOfClient(ClientId);
			ENTITY_TEST_NOT_NULL(TEXT("Player of client 1 exists"), Player1);

			verse::presentation_component* ServerPrezComponent = nullptr;
			{
				// Creating the component on a fully stable entity is a content error, so the component ensures.
				FNetTestEnsureScope ExpectedEnsure;

				ServerPrezComponent = ServerStableEntity->CreateComponentNative<verse::presentation_component>();

				ENTITY_TEST_EQUAL(TEXT("The component ensured on the fully stable entity"), ExpectedEnsure.GetCount(), 1);
			}
			ENTITY_TEST_NOT_NULL(TEXT("Presentation component created on the fully stable entity"), ServerPrezComponent);

			// Nobody was made presentable, so a live component would report false here.
			ENTITY_TEST_TRUE(TEXT("A disabled component reports every player as presentable"), ServerPrezComponent->LocalIsPresentableTo(Player1));

			ServerPrezComponent->SetPresentableTo({ Player1 });
			ENTITY_TEST_EQUAL(TEXT("A disabled component ignores SetPresentableTo"), ServerPrezComponent->GetPresentableTo().Num(), 0);

			TestWorld->TickAll(5);

			ENTITY_TEST_TRUE(TEXT("The fully stable entity still replicates to client 1"), TestWorld->DoesReplicatedObjectExistOnClient(ServerStableEntity, ClientId));
			ENTITY_TEST_TRUE(TEXT("The fully stable entity still replicates to client 2, which was never made presentable"), TestWorld->DoesReplicatedObjectExistOnClient(ServerStableEntity, Client2Id));
		});

		It("Children of an entity presentable to another player stay hidden from a client that joins later", [this]()
		{
			verse::player* Player1 = GetPlayerOfClient(ClientId);
			ENTITY_TEST_NOT_NULL(TEXT("Player of client 1 exists"), Player1);

			SpawnServerHierarchyPresentableTo(Player1);
			TestWorld->TickAll(5);

			ENTITY_TEST_TRUE(TEXT("Grandchild exists on client 1"), TestWorld->DoesReplicatedObjectExistOnClient(ServerPresentedGrandChild, ClientId));
			ENTITY_TEST_FALSE(TEXT("Child doesn't exist on client 2, which was connected when the parent was filtered"), TestWorld->DoesReplicatedObjectExistOnClient(ServerPresentedChild, Client2Id));

			// The ensure fires in the server's replication writer when it sends a child whose parent the connection can't see.
			FNetTestEnsureScope EnsureScope;

			const int32 LateClientId = TestWorld->ConnectNewClient();
			ENTITY_TEST_NOT_EQUAL(TEXT("Late client connected"), LateClientId, INDEX_NONE);
			TestWorld->MovePlayerToLocation(LateClientId, FVector(0.0));

			// A child sent without its parent stays pending on the client, so the next state change for it can't be read
			// and the client is disconnected. Keep changing the children to give that a chance to happen.
			for (int32 UpdateIt = 0; UpdateIt < 10; ++UpdateIt)
			{
				ServerChildTestComponent->VarFloat.Set(1000.0 + UpdateIt, ServerChildTestComponent);
				ServerGrandChildTestComponent->VarFloat.Set(2000.0 + UpdateIt, ServerGrandChildTestComponent);
				TestWorld->TickAll(3);
			}

			ENTITY_TEST_TRUE(TEXT("Late client is still connected"), IsClientConnected(LateClientId));
			ENTITY_TEST_EQUAL(TEXT("No replication ensures"), EnsureScope.GetCount(), 0);

			ENTITY_TEST_FALSE(TEXT("Parent doesn't exist on the late client"), TestWorld->DoesReplicatedObjectExistOnClient(ServerPresentedParent, LateClientId));
			ENTITY_TEST_FALSE(TEXT("Child doesn't exist on the late client"), TestWorld->DoesReplicatedObjectExistOnClient(ServerPresentedChild, LateClientId));
			ENTITY_TEST_FALSE(TEXT("Grandchild doesn't exist on the late client"), TestWorld->DoesReplicatedObjectExistOnClient(ServerPresentedGrandChild, LateClientId));

			verse::test_replication_component* ClientGrandChildTestComponent = TestWorld->FindReplicatedObjectOnClient<verse::test_replication_component>(ServerGrandChildTestComponent, ClientId);
			ENTITY_TEST_NOT_NULL(TEXT("Grandchild component exists on client 1"), ClientGrandChildTestComponent);
			ENTITY_TEST_EQUAL(TEXT("Client 1 keeps receiving the grandchild's state"), ClientGrandChildTestComponent->VarFloat.Get(), 2009.0);
		});

		It("A client that joins later receives the entity and its children once it is made presentable", [this]()
		{
			verse::player* Player1 = GetPlayerOfClient(ClientId);
			ENTITY_TEST_NOT_NULL(TEXT("Player of client 1 exists"), Player1);

			SpawnServerHierarchyPresentableTo(Player1);
			TestWorld->TickAll(5);

			const int32 LateClientId = TestWorld->ConnectNewClient();
			ENTITY_TEST_NOT_EQUAL(TEXT("Late client connected"), LateClientId, INDEX_NONE);
			TestWorld->MovePlayerToLocation(LateClientId, FVector(0.0));
			TestWorld->TickAll(5);

			ENTITY_TEST_FALSE(TEXT("Child doesn't exist on the late client before it is presentable"), TestWorld->DoesReplicatedObjectExistOnClient(ServerPresentedChild, LateClientId));

			verse::player* LatePlayer = GetPlayerOfClient(LateClientId);
			ENTITY_TEST_NOT_NULL(TEXT("Player of the late client exists"), LatePlayer);

			ServerPresentedParent->GetComponentByType<verse::presentation_component>()->SetPresentableTo({ Player1, LatePlayer });

			TestWorld->TickAllUntil([&]()
			{
				return TestWorld->DoesReplicatedObjectExistOnClient(ServerPresentedGrandChild, LateClientId);
			});

			ENTITY_TEST_TRUE(TEXT("Late client is still connected"), IsClientConnected(LateClientId));
			ENTITY_TEST_TRUE(TEXT("Parent exists on the late client"), TestWorld->DoesReplicatedObjectExistOnClient(ServerPresentedParent, LateClientId));
			ENTITY_TEST_TRUE(TEXT("Child exists on the late client"), TestWorld->DoesReplicatedObjectExistOnClient(ServerPresentedChild, LateClientId));
			ENTITY_TEST_TRUE(TEXT("Grandchild exists on the late client"), TestWorld->DoesReplicatedObjectExistOnClient(ServerPresentedGrandChild, LateClientId));
			ENTITY_TEST_FALSE(TEXT("Child still doesn't exist on client 2"), TestWorld->DoesReplicatedObjectExistOnClient(ServerPresentedChild, Client2Id));
		});
	});
}

} // namespace FEntityTest

#endif // WITH_AUTOMATION_WORKER
#endif // WITH_EDITOR
