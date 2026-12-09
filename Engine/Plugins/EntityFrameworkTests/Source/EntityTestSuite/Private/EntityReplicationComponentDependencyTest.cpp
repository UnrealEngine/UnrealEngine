// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

// Tests exposing GetOrCreateComponentByType dependency issues on the client
//
// A component that depends and creates another component class inside client code can cause replication problems if that component was already instantiated by the replication system.
//
// These tests set up multiple scenarios and ensures that the dependency is supported or not.
// The cases that reproduce the unsupported use-cases and currently fail are under the KnownIssues group but must be enabled via EntityTest.Replication.RunKnownIssueTests

#include "AsyncPreloadStallSimulator.h"
#include "Component.h"
#include "Entity.h"
#include "EntityReplicationTestClasses.h"
#include "EntityTestUtils.h"
#include "ReplicationEntityComponent.h"

#include "CoreGlobals.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Templates/UniquePtr.h"
#include "Tests/NetTestHelpers.h"

#include "UObject/UObjectGlobals.h"

#if WITH_EDITOR
#if WITH_AUTOMATION_WORKER

#include "SimulationEntity.h"

namespace FEntityTest
{

static bool bRunKnownIssueTests = false;
static FAutoConsoleVariableRef CVarRunKnownIssueTests(
	TEXT("EntityTest.Replication.RunKnownIssueTests"),
	bRunKnownIssueTests,
	TEXT("Run the SceneGraph.Replication Known Issues test cases that reproduce unfixed dependency bugs and fail until those bugs are fixed. When false the cases report as skipped instead of failing."));

BEGIN_DEFINE_SPEC(FEntityReplication_ComponentDependencies, "SceneGraph.Replication(EditorOnly).Dependencies.Component", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	FSetupEntityNetTests SetupNetTests;

	uint32 ClientId = 0;

	TSharedPtr<UE::Net::FTestWorlds> TestWorld;

	UE::Net::FTestWorldInstance::FContext ServerContext;
	UE::Net::FTestWorldInstance::FContext ClientContext;

	verse::simulation_entity* ServerSimulation = nullptr;
	verse::simulation_entity* ClientSimulation = nullptr;

	TUniquePtr<UE::Net::FNetTestEnsureScope> ExpectedEnsureScope;

	// Swallow the replication_component ensure fired when a replicated component cannot be added due to a locally created duplicate 
	void TrapExpectedErrors()
	{
		AddExpectedErrorPlain(TEXT("RegisterComponentsToEntity failed to add"), EAutomationExpectedErrorFlags::Contains, -1);
		ExpectedEnsureScope = MakeUnique<UE::Net::FNetTestEnsureScope>();
	}

	// Known-issue cases fail until we support them, so only run them when the cvar is enabled
	bool SkipKnownIssueTest()
	{
		if (!bRunKnownIssueTests)
		{
			AddInfo(TEXT("Skipped: set EntityTest.Replication.RunKnownIssueTests to run this known-issue case."));
			return true;
		}

		return false;
	}

END_DEFINE_SPEC(FEntityReplication_ComponentDependencies)

void FEntityReplication_ComponentDependencies::Define()
{
	using namespace UE::Net;

	BeforeEach([this]()
	{
		SetupNetTests.BeforeEach();

		TestWorld = MakeShared<UE::Net::FTestWorlds, ESPMode::ThreadSafe>(EReplicationSystem::Iris);
		TestWorld->SetDescription(GetTestFullName());

		UE::Net::FTestWorlds* TestPtr = TestWorld.Get();
		SetupNetTests.OnTestWorldCreated(*TestPtr);

		ClientId = TestWorld->ConnectNewClient();

		ServerContext = TestWorld->Server.GetTestContext();
		ClientContext = TestWorld->Clients[ClientId].GetTestContext();

		ServerSimulation = ASimulationEntity::GetRootSimulationEntity(ServerContext.World);
		ClientSimulation = ASimulationEntity::GetRootSimulationEntity(ClientContext.World);

		// Shared static config leaks across tests, so reset it before every case.
		verse::test_reentrant_creator::ResetConfig();
	});

	AfterEach([this]()
	{
		verse::test_reentrant_creator::ResetConfig();

		if (TestWorld.Get())
		{
			TestWorld->TickAll();
		}

		TestWorld = nullptr;

		SetupNetTests.AfterEach();

		ExpectedEnsureScope = nullptr;
	});

	Describe("Single-entity Dependencies", [this]()
	{
		// Sets the Internal callback that will call GetOrCreate on the client code.
		// Then validates the client component replicated correctly
		auto RunClassDefaultReentrancy = [this](verse::EReentrantCreatePhase Phase, int64 PayloadValue)
		{
			verse::test_reentrant_creator::CreatePhase = Phase;
			verse::test_reentrant_creator::TargetClass = verse::test_reentrant_follower::StaticClass();

			verse::test_reentrant_entity* ServerEntity = NewObject<verse::test_reentrant_entity>(ServerContext.World);
			ServerEntity->CreateComponentNative<verse::replication_component>();
			ServerSimulation->AddEntitiesNative({ ServerEntity });

			verse::test_reentrant_creator* ServerCreator = ServerEntity->GetComponentByType<verse::test_reentrant_creator>();
			ENTITY_TEST_NOT_NULL(TEXT("Server creator (class-default) should exist"), ServerCreator);

			verse::test_reentrant_follower* ServerFollower = ServerEntity->GetComponentByType<verse::test_reentrant_follower>();
			ENTITY_TEST_NOT_NULL(TEXT("Server follower should have been created by the creator"), ServerFollower);

			ServerFollower->Payload.Set(PayloadValue, ServerFollower);

			TestWorld->TickAll();

			verse::test_reentrant_entity* ClientEntity = TestWorld->FindReplicatedObjectOnClient<verse::test_reentrant_entity>(ServerEntity, ClientId);
			ENTITY_TEST_NOT_NULL(TEXT("Client entity should exist"), ClientEntity);

			verse::test_reentrant_creator* ClientCreator = ClientEntity->GetComponentByType<verse::test_reentrant_creator>();
			ENTITY_TEST_NOT_NULL(TEXT("Client creator should exist"), ClientCreator);

			verse::test_reentrant_follower* ReplicatedFollower = TestWorld->FindReplicatedObjectOnClient<verse::test_reentrant_follower>(ServerFollower, ClientId);
			ENTITY_TEST_NOT_NULL(TEXT("Replicated follower should exist on the client"), ReplicatedFollower);

			verse::test_reentrant_follower* ClientEntityFollower = ClientEntity->GetComponentByType<verse::test_reentrant_follower>();
			ENTITY_TEST_NOT_NULL(TEXT("Client entity should have a follower"), ClientEntityFollower);

			// The follower on the client entity must be the replicated one, not a local reentrant duplicate.
			ENTITY_TEST_TRUE(TEXT("Client entity's follower is the replicated follower"), ClientEntityFollower == ReplicatedFollower);
			ENTITY_TEST_TRUE(TEXT("Creator's cached target is the replicated follower"), ClientCreator->CreatedTarget == ReplicatedFollower);
			ENTITY_TEST_TRUE(TEXT("Replicated follower is attached to the entity"), ReplicatedFollower->IsInEntity());
			ENTITY_TEST_EQUAL(TEXT("Replicated follower received its payload"), ClientEntityFollower->Payload.Get(), PayloadValue);

			ServerEntity->RemoveFromParent();
			TestWorld->TickAll();
		};

		It("Dependent GetOrCreateComponent in OnInitializedInternal", [this, RunClassDefaultReentrancy]()
		{
			RunClassDefaultReentrancy(verse::EReentrantCreatePhase::OnInitialized, 0x1001);
		});

		It("Dependent GetOrCreateComponent in OnAddedToSceneInternal", [this, RunClassDefaultReentrancy]()
		{
			RunClassDefaultReentrancy(verse::EReentrantCreatePhase::OnAddedToScene, 0x1002);
		});

		It("Dependent GetOrCreateComponent in OnBeginSimulationInternal", [this, RunClassDefaultReentrancy]()
		{
			RunClassDefaultReentrancy(verse::EReentrantCreatePhase::OnBeginSimulation, 0x1003);
		});

		It("Dependent GetOrCreateComponent in OnRep", [this]()
		{
			verse::test_reentrant_creator::CreatePhase = verse::EReentrantCreatePhase::OnRep;
			verse::test_reentrant_creator::TargetClass = verse::test_reentrant_follower::StaticClass();

			verse::test_reentrant_entity* ServerEntity = NewObject<verse::test_reentrant_entity>(ServerContext.World);
			ServerEntity->CreateComponentNative<verse::replication_component>();
			ServerSimulation->AddEntitiesNative({ ServerEntity });

			verse::test_reentrant_creator* ServerCreator = ServerEntity->GetComponentByType<verse::test_reentrant_creator>();
			ENTITY_TEST_NOT_NULL(TEXT("Server creator should exist"), ServerCreator);

			// RepNotify does not fire on the authority, so create the follower explicitly on the server.
			verse::test_reentrant_follower* ServerFollower = ServerEntity->CreateComponentNative<verse::test_reentrant_follower>();
			ENTITY_TEST_NOT_NULL(TEXT("Server follower should exist"), ServerFollower);
			ServerFollower->Payload.Set(0x2001, ServerFollower);

			// Change the replicated value so the client OnRep_TriggerValue fires during dispatch.
			ServerCreator->TriggerValue.Set(0x1, ServerCreator);

			TestWorld->TickAll();

			verse::test_reentrant_entity* ClientEntity = TestWorld->FindReplicatedObjectOnClient<verse::test_reentrant_entity>(ServerEntity, ClientId);
			ENTITY_TEST_NOT_NULL(TEXT("Client entity should exist"), ClientEntity);

			verse::test_reentrant_follower* ReplicatedFollower = TestWorld->FindReplicatedObjectOnClient<verse::test_reentrant_follower>(ServerFollower, ClientId);
			ENTITY_TEST_NOT_NULL(TEXT("Replicated follower should exist on the client"), ReplicatedFollower);

			verse::test_reentrant_follower* ClientEntityFollower = ClientEntity->GetComponentByType<verse::test_reentrant_follower>();
			ENTITY_TEST_NOT_NULL(TEXT("Client entity should have a follower"), ClientEntityFollower);

			ENTITY_TEST_TRUE(TEXT("Client entity's follower is the replicated follower"), ClientEntityFollower == ReplicatedFollower);
			ENTITY_TEST_TRUE(TEXT("Replicated follower is attached to the entity"), ReplicatedFollower->IsInEntity());

			ServerEntity->RemoveFromParent();
			TestWorld->TickAll();
		});
	});

	auto TestFinalState = [this](verse::test_reentrant_entity* ServerCreatorEntity, verse::entity* ServerTargetEntity, verse::test_reentrant_follower* ServerFollower, int64 PayloadValue)
	{
		verse::test_reentrant_entity* ClientCreatorEntity = TestWorld->FindReplicatedObjectOnClient<verse::test_reentrant_entity>(ServerCreatorEntity, ClientId);
		ENTITY_TEST_NOT_NULL(TEXT("Client creator entity should exist"), ClientCreatorEntity);

		verse::test_reentrant_creator* ClientCreator = ClientCreatorEntity->GetComponentByType<verse::test_reentrant_creator>();
		ENTITY_TEST_NOT_NULL(TEXT("Client creator should exist"), ClientCreator);

		verse::entity* ClientTargetEntity = TestWorld->FindReplicatedObjectOnClient<verse::entity>(ServerTargetEntity, ClientId);
		ENTITY_TEST_NOT_NULL(TEXT("Client target entity should exist"), ClientTargetEntity);

		verse::test_reentrant_follower* ReplicatedFollower = TestWorld->FindReplicatedObjectOnClient<verse::test_reentrant_follower>(ServerFollower, ClientId);
		ENTITY_TEST_NOT_NULL(TEXT("Replicated follower should exist on the client"), ReplicatedFollower);

		verse::test_reentrant_follower* ClientTargetFollower = ClientTargetEntity->GetComponentByType<verse::test_reentrant_follower>();
		ENTITY_TEST_NOT_NULL(TEXT("Client target entity should have a follower"), ClientTargetFollower);

		ENTITY_TEST_TRUE(TEXT("Client target's follower is the replicated follower"), ClientTargetFollower == ReplicatedFollower);
		ENTITY_TEST_TRUE(TEXT("Creator's cached target is the replicated follower"), ClientCreator->CreatedTarget == ReplicatedFollower);
		ENTITY_TEST_TRUE(TEXT("Replicated follower is attached to the target entity"), ReplicatedFollower->IsInEntity());
		ENTITY_TEST_EQUAL(TEXT("Replicated follower received its payload"), ClientTargetFollower->Payload.Get(), PayloadValue);
	};

	Describe("Cross-entity GetOrCreate during net-initial discovery", [this]()
	{
		// Builds a fully stable entity on both the server and the client so only the components replicate.
		auto MakeStableEntityPair = [this](FName EntityName, verse::entity* ServerParent, verse::entity* ClientParent, verse::test_stable_entity*& OutClientEntity) -> verse::test_stable_entity*
		{
			verse::test_stable_entity* ServerEntity = NewObject<verse::test_stable_entity>(ServerContext.World, EntityName);
			verse::test_stable_entity* ClientEntity = NewObject<verse::test_stable_entity>(ClientContext.World, EntityName);

			ServerEntity->CreateComponentNative<verse::replication_component>();

			ServerParent->AddEntitiesNative({ ServerEntity });
			ClientParent->AddEntitiesNative({ ClientEntity });

			OutClientEntity = ClientEntity;
			return ServerEntity;
		};

		// Asserts the follower the server created is the one the client ended up with, rather than a local duplicate.
		auto TestStableFinalState = [this](verse::entity* ServerTargetEntity, verse::test_reentrant_follower* ServerFollower, int64 PayloadValue)
		{
			verse::test_reentrant_follower* ReplicatedFollower = TestWorld->FindReplicatedObjectOnClient<verse::test_reentrant_follower>(ServerFollower, ClientId);
			ENTITY_TEST_NOT_NULL(TEXT("Replicated follower should exist on the client"), ReplicatedFollower);

			verse::entity* ClientTargetEntity = TestWorld->FindReplicatedObjectOnClient<verse::entity>(ServerTargetEntity, ClientId);
			ENTITY_TEST_NOT_NULL(TEXT("Client target entity should exist"), ClientTargetEntity);

			verse::test_reentrant_follower* ClientTargetFollower = ClientTargetEntity->GetComponentByType<verse::test_reentrant_follower>();
			ENTITY_TEST_NOT_NULL(TEXT("Client target entity should have a follower"), ClientTargetFollower);

			ENTITY_TEST_TRUE(TEXT("Client target's follower is the replicated follower"), ClientTargetFollower == ReplicatedFollower);
			ENTITY_TEST_TRUE(TEXT("Replicated follower is attached to the target entity"), ReplicatedFollower->IsInEntity());
			ENTITY_TEST_EQUAL(TEXT("Replicated follower received its payload"), ClientTargetFollower->Payload.Get(), PayloadValue);
		};

		It("OnRep GetOrCreate on a child entity in a single tick", [this, MakeStableEntityPair, TestStableFinalState]()
		{
			verse::test_reentrant_creator::CreatePhase = verse::EReentrantCreatePhase::OnRep;
			verse::test_reentrant_creator::TargetClass = verse::test_reentrant_follower::StaticClass();
			verse::test_reentrant_creator::TargetRelation = verse::EReentrantTargetRelation::Child;

			verse::test_stable_entity* ClientEntity = nullptr;
			verse::test_stable_entity* ServerEntity = MakeStableEntityPair(TEXT("InitState_CreatorEntity"), ServerSimulation, ClientSimulation, ClientEntity);

			// Make sure the stable entities are replicated
			TestWorld->TickAll();

			// Create a dynamic children
			verse::entity* ServerChild = NewObject<verse::entity>(ServerContext.World);
			ServerChild->CreateComponentNative<verse::replication_component>();
			ServerEntity->AddEntitiesNative({ ServerChild });

			verse::test_reentrant_creator* ServerCreator = ServerEntity->CreateComponentNative<verse::test_reentrant_creator>();
			ENTITY_TEST_NOT_NULL(TEXT("Server creator should exist"), ServerCreator);
			ServerCreator->TriggerValue.Set(0x1, ServerCreator);

			verse::test_reentrant_follower* ServerFollower = ServerChild->CreateComponentNative<verse::test_reentrant_follower>();
			ENTITY_TEST_NOT_NULL(TEXT("Server follower should exist"), ServerFollower);
			ServerFollower->Payload.Set(0x6011, ServerFollower);

			TestWorld->TickAll();

			TestStableFinalState(ServerChild, ServerFollower, 0x6011);
		});

		It("OnRep GetOrCreate on a sibling entity in a single tick", [this, MakeStableEntityPair, TestStableFinalState]()
		{
			verse::test_reentrant_creator::CreatePhase = verse::EReentrantCreatePhase::OnRep;
			verse::test_reentrant_creator::TargetClass = verse::test_reentrant_follower::StaticClass();
			verse::test_reentrant_creator::TargetRelation = verse::EReentrantTargetRelation::Sibling;

			verse::test_stable_entity* ClientParent = nullptr;
			verse::test_stable_entity* ServerParent = MakeStableEntityPair(TEXT("InitState_ParentEntity"), ServerSimulation, ClientSimulation, ClientParent);

			// Make sure the stable entities are replicated
			TestWorld->TickAll();

			// Create the dynamic childrens
			verse::entity* ServerEntity = NewObject<verse::entity>(ServerContext.World);
			ServerEntity->CreateComponentNative<verse::replication_component>();
			ServerParent->AddEntitiesNative({ ServerEntity });

			verse::entity* ServerSibling = NewObject<verse::entity>(ServerContext.World);
			ServerSibling->CreateComponentNative<verse::replication_component>();
			ServerParent->AddEntitiesNative({ ServerSibling });

			verse::test_reentrant_creator* ServerCreator = ServerEntity->CreateComponentNative<verse::test_reentrant_creator>();
			ENTITY_TEST_NOT_NULL(TEXT("Server creator should exist"), ServerCreator);
			ServerCreator->TriggerValue.Set(0x1, ServerCreator);

			verse::test_reentrant_follower* ServerFollower = ServerSibling->CreateComponentNative<verse::test_reentrant_follower>();
			ENTITY_TEST_NOT_NULL(TEXT("Server follower should exist"), ServerFollower);
			ServerFollower->Payload.Set(0x6012, ServerFollower);

			TestWorld->TickAll();

			TestStableFinalState(ServerSibling, ServerFollower, 0x6012);
		});
	});

	// The tests below reproduce the known use cases where a GetOrCreate in client code can cause replication failures.
	Describe("Known Issues", [this, TestFinalState]()
	{
		Describe("Cross-entity GetOrCreate after being net-initialized (relevant)", [this, TestFinalState]()
		{
			It("OnRep GetOrCreate on a child entity", [this, TestFinalState]()
			{
				if (SkipKnownIssueTest())
				{
					return;
				}

				TrapExpectedErrors();

				verse::test_reentrant_creator::CreatePhase = verse::EReentrantCreatePhase::OnRep;
				verse::test_reentrant_creator::TargetClass = verse::test_reentrant_follower::StaticClass();
				verse::test_reentrant_creator::TargetRelation = verse::EReentrantTargetRelation::Child;

				verse::test_reentrant_entity* ServerEntity = NewObject<verse::test_reentrant_entity>(ServerContext.World);
				ServerEntity->CreateComponentNative<verse::replication_component>();

				verse::entity* ServerChild = NewObject<verse::entity>(ServerContext.World);
				ServerChild->CreateComponentNative<verse::replication_component>();

				ServerSimulation->AddEntitiesNative({ ServerEntity });
				ServerEntity->AddEntitiesNative({ ServerChild });

				TestWorld->TickAll();

				// Give the entity holding the creator the higher priority so it is always written before the entity
				// receiving the follower. Without this the failure depends on how the scheduler happens to order two
				// equal-priority root objects, which is not something the test should rely on.
				ServerEntity->GetComponentByType<verse::replication_component>()->SetStaticReplicationPriority(10.0f);
				ServerChild->GetComponentByType<verse::replication_component>()->SetStaticReplicationPriority(1.0f);

				verse::test_reentrant_follower* ServerFollower = ServerChild->CreateComponentNative<verse::test_reentrant_follower>();
				ENTITY_TEST_NOT_NULL(TEXT("Server follower should exist"), ServerFollower);
				ServerFollower->Payload.Set(0x6001, ServerFollower);

				verse::test_reentrant_creator* ServerCreator = ServerEntity->GetComponentByType<verse::test_reentrant_creator>();
				ENTITY_TEST_NOT_NULL(TEXT("Server creator should exist"), ServerCreator);
				ServerCreator->TriggerValue.Set(0x1, ServerCreator);

				TestWorld->TickAll();

				TestFinalState(ServerEntity, ServerChild, ServerFollower, 0x6001);

				ServerEntity->RemoveFromParent();
				TestWorld->TickAll();
			});

			It("OnRep GetOrCreate on a sibling entity", [this, TestFinalState]()
			{
				if (SkipKnownIssueTest())
				{
					return;
				}

				TrapExpectedErrors();

				verse::test_reentrant_creator::CreatePhase = verse::EReentrantCreatePhase::OnRep;
				verse::test_reentrant_creator::TargetClass = verse::test_reentrant_follower::StaticClass();
				verse::test_reentrant_creator::TargetRelation = verse::EReentrantTargetRelation::Sibling;

				// A dedicated parent keeps the sibling navigation unambiguous (the sim root has other children).
				verse::entity* ServerParent = NewObject<verse::entity>(ServerContext.World);
				ServerParent->CreateComponentNative<verse::replication_component>();
				ServerSimulation->AddEntitiesNative({ ServerParent });

				verse::test_reentrant_entity* ServerEntity = NewObject<verse::test_reentrant_entity>(ServerContext.World);
				ServerEntity->CreateComponentNative<verse::replication_component>();
				ServerParent->AddEntitiesNative({ ServerEntity });

				verse::entity* ServerSibling = NewObject<verse::entity>(ServerContext.World);
				ServerSibling->CreateComponentNative<verse::replication_component>();
				ServerParent->AddEntitiesNative({ ServerSibling });

				TestWorld->TickAll();

				// Give the entity holding the creator the higher priority so it is always written before the entity
				// receiving the follower. Without this the failure depends on how the scheduler happens to order two
				// equal-priority root objects, which is not something the test should rely on.
				ServerEntity->GetComponentByType<verse::replication_component>()->SetStaticReplicationPriority(10.0f);
				ServerSibling->GetComponentByType<verse::replication_component>()->SetStaticReplicationPriority(1.0f);

				verse::test_reentrant_follower* ServerFollower = ServerSibling->CreateComponentNative<verse::test_reentrant_follower>();
				ENTITY_TEST_NOT_NULL(TEXT("Server follower should exist"), ServerFollower);
				ServerFollower->Payload.Set(0x6002, ServerFollower);

				verse::test_reentrant_creator* ServerCreator = ServerEntity->GetComponentByType<verse::test_reentrant_creator>();
				ENTITY_TEST_NOT_NULL(TEXT("Server creator should exist"), ServerCreator);
				ServerCreator->TriggerValue.Set(0x1, ServerCreator);

				TestWorld->TickAll();

				TestFinalState(ServerEntity, ServerSibling, ServerFollower, 0x6002);

				ServerParent->RemoveFromParent();
				TestWorld->TickAll();
			});
		});

		Describe("Cross-entity GetOrCreate", [this, TestFinalState]()
		{
			It("OnBeginSimulationInternal GetOrCreate on the parent entity", [this, TestFinalState]()
			{
				if (SkipKnownIssueTest())
				{
					return;
				}

				TrapExpectedErrors();

				verse::test_reentrant_creator::CreatePhase = verse::EReentrantCreatePhase::OnBeginSimulation;
				verse::test_reentrant_creator::TargetClass = verse::test_reentrant_follower::StaticClass();
				verse::test_reentrant_creator::TargetRelation = verse::EReentrantTargetRelation::Parent;

				verse::entity* ServerParent = NewObject<verse::entity>(ServerContext.World);
				ServerParent->CreateComponentNative<verse::replication_component>();
				ServerSimulation->AddEntitiesNative({ ServerParent });

				TestWorld->TickAll();

				// Attaching the creator entity fires its server-side callback, which creates the follower
				// on the already replicating parent. Both the entity creation and the parent's new
				// subobject travel in the same packet, and the new entity's scene-attach callbacks run
				// on the client before the parent attaches the replicated follower.
				verse::test_reentrant_entity* ServerEntity = NewObject<verse::test_reentrant_entity>(ServerContext.World);
				ServerEntity->CreateComponentNative<verse::replication_component>();
				ServerParent->AddEntitiesNative({ ServerEntity });

				verse::test_reentrant_follower* ServerFollower = ServerParent->GetComponentByType<verse::test_reentrant_follower>();
				ENTITY_TEST_NOT_NULL(TEXT("Server follower should have been created on the parent"), ServerFollower);
				ServerFollower->Payload.Set(0x6003, ServerFollower);

				TestWorld->TickAll();

				TestFinalState(ServerEntity, ServerParent, ServerFollower, 0x6003);

				ServerParent->RemoveFromParent();
				TestWorld->TickAll();
			});

			It("OnBeginSimulationInternal GetOrCreate on a sibling entity", [this, TestFinalState]()
			{
				if (SkipKnownIssueTest())
				{
					return;
				}

				TrapExpectedErrors();

				verse::test_reentrant_creator::CreatePhase = verse::EReentrantCreatePhase::OnBeginSimulation;
				verse::test_reentrant_creator::TargetClass = verse::test_reentrant_follower::StaticClass();
				verse::test_reentrant_creator::TargetRelation = verse::EReentrantTargetRelation::Sibling;

				verse::entity* ServerParent = NewObject<verse::entity>(ServerContext.World);
				ServerParent->CreateComponentNative<verse::replication_component>();
				ServerSimulation->AddEntitiesNative({ ServerParent });

				verse::entity* ServerSibling = NewObject<verse::entity>(ServerContext.World);
				ServerSibling->CreateComponentNative<verse::replication_component>();
				ServerParent->AddEntitiesNative({ ServerSibling });

				TestWorld->TickAll();

				verse::test_reentrant_entity* ServerEntity = NewObject<verse::test_reentrant_entity>(ServerContext.World);
				ServerEntity->CreateComponentNative<verse::replication_component>();
				ServerParent->AddEntitiesNative({ ServerEntity });

				verse::test_reentrant_follower* ServerFollower = ServerSibling->GetComponentByType<verse::test_reentrant_follower>();
				ENTITY_TEST_NOT_NULL(TEXT("Server follower should have been created on the sibling"), ServerFollower);
				ServerFollower->Payload.Set(0x6004, ServerFollower);

				TestWorld->TickAll();

				TestFinalState(ServerEntity, ServerSibling, ServerFollower, 0x6004);

				ServerParent->RemoveFromParent();
				TestWorld->TickAll();
			});
		});

#if WITH_REPLICATION_COMPONENT_ASYNC_STALL_DEBUG
		Describe("Preload-delayed component", [this]()
		{
			// A discovered component with a pending asset is delayed past its dispatch tick
			// (replication_component::PreloadComponentsAssets). A user GetOrCreate of the same type in
			// that window creates a local duplicate, so the deferred batch add fails once loading completes.
			It("Client GetOrCreate while the discovered component awaits preloading", [this]()
			{
				if (SkipKnownIssueTest())
				{
					return;
				}

				TrapExpectedErrors();

				verse::entity* ServerEntity = NewObject<verse::entity>(ServerContext.World);
				ServerEntity->CreateComponentNative<verse::replication_component>();
				ServerSimulation->AddEntitiesNative({ ServerEntity });

				TestWorld->TickAll();

				verse::entity* ClientEntity = TestWorld->FindReplicatedObjectOnClient<verse::entity>(ServerEntity, ClientId);
				ENTITY_TEST_NOT_NULL(TEXT("Client entity should exist"), ClientEntity);

				// Hold the follower class's preload completion so it cannot resolve inside the next tick,
				// regardless of whether its asset is already resident.
				verse::FScopedAsyncPreloadStall ForceAsyncPreloadStallScope;
				verse::FAsyncPreloadStallSimulator::AddStalledComponentClass(ClientEntity, verse::test_component_asset_anim::StaticClass());

				verse::test_component_asset_anim* ServerFollower = ServerEntity->CreateComponentNative<verse::test_component_asset_anim>();
				ENTITY_TEST_NOT_NULL(TEXT("Server follower should exist"), ServerFollower);
				ServerFollower->Payload.Set(0x7001, ServerFollower);

				TestWorld->TickAll();

				verse::test_component_asset_anim* ReplicatedFollower = TestWorld->FindReplicatedObjectOnClient<verse::test_component_asset_anim>(ServerFollower, ClientId);
				ENTITY_TEST_NOT_NULL(TEXT("Replicated follower should be instantiated on the client"), ReplicatedFollower);

				ENTITY_TEST_FALSE(TEXT("Replicated follower is not attached while preloading"), ReplicatedFollower->IsInEntity());
				ENTITY_TEST_NULL(TEXT("Client entity has no follower while preloading"), ClientEntity->GetComponentByType<verse::test_component_asset_anim>());

				// The "future tick" user call that collides with the delayed replicated instance.
				verse::test_component_asset_anim* UserCreatedFollower = ClientEntity->GetOrCreateComponentByType<verse::test_component_asset_anim>();
				ENTITY_TEST_NOT_NULL(TEXT("User GetOrCreate should return a follower"), UserCreatedFollower);

				// Finish the real async load first so the released completion fires no later than the next tick.
				FlushAsyncLoading();
				verse::FAsyncPreloadStallSimulator::ReleaseStalledComponentClass(ClientEntity, verse::test_component_asset_anim::StaticClass());
				TestWorld->TickAll();

				verse::test_component_asset_anim* ClientEntityFollower = ClientEntity->GetComponentByType<verse::test_component_asset_anim>();
				ENTITY_TEST_NOT_NULL(TEXT("Client entity should have a follower"), ClientEntityFollower);

				bool bIsInEntity = ClientEntityFollower->IsInEntity();

				int64 ReceivedPayload = ClientEntityFollower->Payload.Get();

				ENTITY_TEST_TRUE(TEXT("Client entity's follower is the replicated follower"), ClientEntityFollower == ReplicatedFollower);
				ENTITY_TEST_TRUE(TEXT("Replicated follower is attached to the entity"), bIsInEntity);
				ENTITY_TEST_TRUE(TEXT("Replicated follower received its payload"), ReceivedPayload == (int64)0x7001);

				ServerEntity->RemoveFromParent();
				TestWorld->TickAll();
			});
		});
#endif // WITH_REPLICATION_COMPONENT_ASYNC_STALL_DEBUG
	});
}

} // end namespace FEntityTest

#endif //WITH_AUTOMATION_WORKER
#endif //WITH_EDITOR
