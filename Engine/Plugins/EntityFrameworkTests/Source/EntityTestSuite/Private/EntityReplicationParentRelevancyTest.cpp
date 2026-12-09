// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Component.h"
#include "Entity.h"
#include "EntityReplicationTestClasses.h"
#include "EntityReplicationUtil.h"
#include "EntityTestUtils.h"
#include "PresentationComponent.h"
#include "ReplicationEntityComponent.h"
#include "SceneGraphUtil.h"
#include "TransformEntityComponent.h"

#include "GameFramework/PlayerController.h"

#include "Misc/AutomationTest.h"

#include "Tests/NetTestHelpers.h"

#if WITH_EDITOR
#if WITH_AUTOMATION_WORKER

namespace FEntityTest
{

/**
 * Tests for the parent-relevancy behaviour of UNetObjectParentRelevancyGridFilter applied to SceneGraph entities.
 * Whenever a descendant entity is in cull range, all of its ancestor entities must remain relevant on the connection even if those ancestors are well outside their own cull distance.
 */
BEGIN_DEFINE_SPEC(FEntityReplication_ParentRelevancy, "SceneGraph.Replication(EditorOnly).Relevancy.Parent Promotion", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	FSetupEntityNetTests SetupNetTests;

	uint32 ClientId = 0;
	TSharedPtr<UE::Net::FTestWorlds> TestWorld;

	verse::simulation_entity* ServerSimulation = nullptr;
	verse::simulation_entity* ClientSimulation = nullptr;

	UE::Net::FTestWorldInstance::FContext ServerContext;
	UE::Net::FTestWorldInstance::FContext ClientContext;

	verse::entity* MakeSpatialEntity()
	{
		verse::entity* Entity = NewObject<verse::entity>(ServerContext.World);
		Entity->CreateComponentNative<verse::transform_component>();
		Entity->GetOrCreateComponentByType<verse::replication_component>();
		return Entity;
	}

END_DEFINE_SPEC(FEntityReplication_ParentRelevancy)

void FEntityReplication_ParentRelevancy::Define()
{
	using namespace UE::Net;

	BeforeEach([this]()
	{
		SetupNetTests.AddTempCVar(TEXT("Entity.Net.UseParentRelevancyGridFilter"), true);
		SetupNetTests.BeforeEach();

		TestWorld = MakeShared<UE::Net::FTestWorlds, ESPMode::ThreadSafe>(EReplicationSystem::Iris);
		TestWorld->SetDescription(GetTestFullName());

		SetupNetTests.OnTestWorldCreated(*TestWorld.Get());

		ClientId = TestWorld->ConnectNewClient();
		ServerContext = TestWorld->Server.GetTestContext();
		ClientContext = TestWorld->Clients[ClientId].GetTestContext();

		ServerSimulation = ASimulationEntity::GetRootSimulationEntity(ServerContext.World);
		ClientSimulation = ASimulationEntity::GetRootSimulationEntity(ClientContext.World);

		// Park the client's pawn at origin so the connection's view position is (0,0,0).
		TestWorld->MovePlayerToLocation(ClientId, FVector(0.0));
	});

	AfterEach([this]()
	{
		if (TestWorld.Get())
		{
			TestWorld->TickAll();
		}

		TestWorld = nullptr;
		SetupNetTests.AfterEach();
	});

	It("Child within cull range promotes parent that is far outside its own cull distance", [this]()
	{
		verse::entity* ServerParent = MakeSpatialEntity();
		ServerSimulation->AddEntitiesNative({ ServerParent });
		UE::SceneGraphAPI::SetGlobalFTransform(ServerParent, FTransform(FVector(50000.0, 0.0, 0.0)));

		// Child placed at the player view, parented to the spatial parent.
		verse::entity* ServerChild = MakeSpatialEntity();
		ServerParent->AddEntitiesNative({ ServerChild });
		UE::SceneGraphAPI::SetGlobalFTransform(ServerChild, FTransform(FVector::ZeroVector));

		TestWorld->TickAll();

		ENTITY_TEST_TRUE(TEXT("Child within cull range should be relevant"), TestWorld->DoesReplicatedObjectExistOnClient(ServerChild, ClientId));
		ENTITY_TEST_TRUE(TEXT("Parent should be promoted to relevant by its in-range child"), TestWorld->DoesReplicatedObjectExistOnClient(ServerParent, ClientId));
	});

	It("Three-level chain promotes all ancestors when leaf is in range", [this]()
	{
		verse::entity* ServerRoot = MakeSpatialEntity();
		ServerSimulation->AddEntitiesNative({ ServerRoot });
		UE::SceneGraphAPI::SetGlobalFTransform(ServerRoot, FTransform(FVector(80000.0, 0.0, 0.0)));

		verse::entity* ServerMid = MakeSpatialEntity();
		ServerRoot->AddEntitiesNative({ ServerMid });
		UE::SceneGraphAPI::SetGlobalFTransform(ServerMid, FTransform(FVector(40000.0, 0.0, 0.0)));

		verse::entity* ServerLeaf = MakeSpatialEntity();
		ServerMid->AddEntitiesNative({ ServerLeaf });
		UE::SceneGraphAPI::SetGlobalFTransform(ServerLeaf, FTransform(FVector::ZeroVector));

		TestWorld->TickAll();

		ENTITY_TEST_TRUE(TEXT("Leaf in range should be relevant"), TestWorld->DoesReplicatedObjectExistOnClient(ServerLeaf, ClientId));
		ENTITY_TEST_TRUE(TEXT("Mid should be promoted by its in-range descendant"), TestWorld->DoesReplicatedObjectExistOnClient(ServerMid, ClientId));
		ENTITY_TEST_TRUE(TEXT("Root should be promoted via Mid"), TestWorld->DoesReplicatedObjectExistOnClient(ServerRoot, ClientId));
	});

	It("No descendant in range leaves the chain culled", [this]()
	{
		verse::entity* ServerParent = MakeSpatialEntity();
		ServerSimulation->AddEntitiesNative({ ServerParent });
		UE::SceneGraphAPI::SetGlobalFTransform(ServerParent, FTransform(FVector(50000.0, 0.0, 0.0)));

		verse::entity* ServerChild = MakeSpatialEntity();
		ServerParent->AddEntitiesNative({ ServerChild });
		UE::SceneGraphAPI::SetGlobalFTransform(ServerChild, FTransform(FVector(60000.0, 0.0, 0.0)));

		TestWorld->TickAllUntil([&]()
		{
			return !TestWorld->DoesReplicatedObjectExistOnClient(ServerChild, ClientId)
				&& !TestWorld->DoesReplicatedObjectExistOnClient(ServerParent, ClientId);
		});

		ENTITY_TEST_FALSE(TEXT("Child far from view should be culled"), TestWorld->DoesReplicatedObjectExistOnClient(ServerChild, ClientId));
		ENTITY_TEST_FALSE(TEXT("Parent without an in-range descendant should be culled"), TestWorld->DoesReplicatedObjectExistOnClient(ServerParent, ClientId));
	});

	It("Moving the player away from a deep chain culls the whole chain", [this]()
	{
		verse::entity* ServerParent = MakeSpatialEntity();
		ServerSimulation->AddEntitiesNative({ ServerParent });
		UE::SceneGraphAPI::SetGlobalFTransform(ServerParent, FTransform(FVector(50000.0, 0.0, 0.0)));

		verse::entity* ServerChild = MakeSpatialEntity();
		ServerParent->AddEntitiesNative({ ServerChild });
		UE::SceneGraphAPI::SetGlobalFTransform(ServerChild, FTransform(FVector::ZeroVector));

		// Phase 1: child near, parent far - both should replicate.
		TestWorld->TickAll();
		ENTITY_TEST_TRUE(TEXT("Initially the child should be relevant"), TestWorld->DoesReplicatedObjectExistOnClient(ServerChild, ClientId));
		ENTITY_TEST_TRUE(TEXT("Initially the parent should be promoted"), TestWorld->DoesReplicatedObjectExistOnClient(ServerParent, ClientId));

		// Phase 2: move the player far from both - hysteresis should drop both eventually.
		TestWorld->MovePlayerToLocation(ClientId, FVector(200000.0, 200000.0, 0.0));

		TestWorld->TickAllUntil([&]()
		{
			return !TestWorld->DoesReplicatedObjectExistOnClient(ServerChild, ClientId)
				&& !TestWorld->DoesReplicatedObjectExistOnClient(ServerParent, ClientId);
		});

		ENTITY_TEST_FALSE(TEXT("Child should be culled after the player moves out of range"), TestWorld->DoesReplicatedObjectExistOnClient(ServerChild, ClientId));
		ENTITY_TEST_FALSE(TEXT("Parent should be culled once no descendant keeps it relevant"), TestWorld->DoesReplicatedObjectExistOnClient(ServerParent, ClientId));
	});

	It("Always-relevant root combined with a relevant child still replicates the chain", [this]()
	{
		verse::entity* ServerRoot = NewObject<verse::entity>(ServerContext.World);
		// No transform_component on the always-relevant root, so it uses the always-relevant filter rather than ParentRelevancyGrid.
		verse::replication_component* ServerRootRepComp = ServerRoot->GetOrCreateComponentByType<verse::replication_component>();
		ServerRootRepComp->SetAlwaysRelevant(true);
		ServerSimulation->AddEntitiesNative({ ServerRoot });

		verse::entity* ServerChild = MakeSpatialEntity();
		ServerRoot->AddEntitiesNative({ ServerChild });
		UE::SceneGraphAPI::SetGlobalFTransform(ServerChild, FTransform(FVector::ZeroVector));

		TestWorld->TickAll();

		ENTITY_TEST_TRUE(TEXT("Always-relevant root replicates by its own filter"), TestWorld->DoesReplicatedObjectExistOnClient(ServerRoot, ClientId));
		ENTITY_TEST_TRUE(TEXT("Spatial child under always-relevant root replicates while in range"), TestWorld->DoesReplicatedObjectExistOnClient(ServerChild, ClientId));
	});

	It("Chain with an always-relevant entity in the middle still promotes spatial ancestors above it", [this]()
	{
		// Chain top-down: SpatialRoot -> SpatialMid -> AlwaysRelevant -> SpatialParent -> SpatialLeaf.
		// AlwaysRelevant uses a different filter; the parent-relevancy walk must skip over it but still pick up the spatial ancestors past it.
		verse::entity* SpatialRoot = MakeSpatialEntity();
		ServerSimulation->AddEntitiesNative({ SpatialRoot });
		UE::SceneGraphAPI::SetGlobalFTransform(SpatialRoot, FTransform(FVector(80000.0, 0.0, 0.0)));

		verse::entity* SpatialMid = MakeSpatialEntity();
		SpatialRoot->AddEntitiesNative({ SpatialMid });
		UE::SceneGraphAPI::SetGlobalFTransform(SpatialMid, FTransform(FVector(60000.0, 0.0, 0.0)));

		verse::entity* AlwaysRelevant = NewObject<verse::entity>(ServerContext.World);
		verse::replication_component* AlwaysRelevantRepComp = AlwaysRelevant->GetOrCreateComponentByType<verse::replication_component>();
		AlwaysRelevantRepComp->SetAlwaysRelevant(true);
		SpatialMid->AddEntitiesNative({ AlwaysRelevant });

		verse::entity* SpatialParent = MakeSpatialEntity();
		AlwaysRelevant->AddEntitiesNative({ SpatialParent });
		UE::SceneGraphAPI::SetGlobalFTransform(SpatialParent, FTransform(FVector(40000.0, 0.0, 0.0)));

		verse::entity* SpatialLeaf = MakeSpatialEntity();
		SpatialParent->AddEntitiesNative({ SpatialLeaf });
		UE::SceneGraphAPI::SetGlobalFTransform(SpatialLeaf, FTransform(FVector::ZeroVector));

		TestWorld->TickAll();

		ENTITY_TEST_TRUE(TEXT("Leaf in range should be relevant"), TestWorld->DoesReplicatedObjectExistOnClient(SpatialLeaf, ClientId));
		ENTITY_TEST_TRUE(TEXT("Spatial parent below the always-relevant entity should be promoted"), TestWorld->DoesReplicatedObjectExistOnClient(SpatialParent, ClientId));
		ENTITY_TEST_TRUE(TEXT("Always-relevant entity replicates by its own filter"), TestWorld->DoesReplicatedObjectExistOnClient(AlwaysRelevant, ClientId));
		ENTITY_TEST_TRUE(TEXT("Spatial mid above the always-relevant entity should still be promoted"), TestWorld->DoesReplicatedObjectExistOnClient(SpatialMid, ClientId));
		ENTITY_TEST_TRUE(TEXT("Spatial root at the top of the chain should still be promoted"), TestWorld->DoesReplicatedObjectExistOnClient(SpatialRoot, ClientId));
	});

	It("Leaf filtered out by a presentation_component must not promote its ancestors", [this]()
	{
		// Verifies that the parent-relevancy filter respects a presentation_component on the leaf:
		verse::entity* ServerParent = MakeSpatialEntity();
		ServerSimulation->AddEntitiesNative({ ServerParent });
		UE::SceneGraphAPI::SetGlobalFTransform(ServerParent, FTransform(FVector(50000.0, 0.0, 0.0)));

		verse::entity* ServerChild = MakeSpatialEntity();
		ServerParent->AddEntitiesNative({ ServerChild });
		UE::SceneGraphAPI::SetGlobalFTransform(ServerChild, FTransform(FVector::ZeroVector));

		// Phase 1: with no presentation filter, both entities replicate as usual.
		TestWorld->TickAll();
		ENTITY_TEST_TRUE(TEXT("Child should initially replicate while in range"), TestWorld->DoesReplicatedObjectExistOnClient(ServerChild, ClientId));
		ENTITY_TEST_TRUE(TEXT("Parent should initially be promoted by its in-range child"), TestWorld->DoesReplicatedObjectExistOnClient(ServerParent, ClientId));

		// Phase 2: hide the child via a presentation_component
		ServerChild->CreateComponentNative<verse::presentation_component>();

		TestWorld->TickAllUntil([&]()
		{
			return !TestWorld->DoesReplicatedObjectExistOnClient(ServerChild, ClientId)
				&& !TestWorld->DoesReplicatedObjectExistOnClient(ServerParent, ClientId);
		});

		ENTITY_TEST_FALSE(TEXT("Child should be culled once the presentation_component excludes it"), TestWorld->DoesReplicatedObjectExistOnClient(ServerChild, ClientId));
		ENTITY_TEST_FALSE(TEXT("Parent should be culled once no descendant keeps it relevant"), TestWorld->DoesReplicatedObjectExistOnClient(ServerParent, ClientId));
	});

	It("Parent filtered out by a presentation_component must not promote its ancestors", [this]()
	{
		// Verifies that a parent filtered out by a presentation_component does not cause have its parents promoted too
		verse::entity* ServerGrandParent = MakeSpatialEntity();
		ServerSimulation->AddEntitiesNative({ServerGrandParent});
		UE::SceneGraphAPI::SetGlobalFTransform(ServerGrandParent, FTransform(FVector(80000.0, 0.0, 0.0)));

		verse::entity* ServerParent = MakeSpatialEntity();
		ServerGrandParent->AddEntitiesNative({ ServerParent });
		UE::SceneGraphAPI::SetGlobalFTransform(ServerParent, FTransform(FVector(50000.0, 0.0, 0.0)));

		verse::entity* ServerChild = MakeSpatialEntity();
		ServerParent->AddEntitiesNative({ ServerChild });
		UE::SceneGraphAPI::SetGlobalFTransform(ServerChild, FTransform(FVector::ZeroVector));

		// Phase 1: all entities are relevant
		TestWorld->TickAll();

		ENTITY_TEST_TRUE(TEXT("Child should initially replicate while in range"), TestWorld->DoesReplicatedObjectExistOnClient(ServerChild, ClientId));
		ENTITY_TEST_TRUE(TEXT("Parent should initially be promoted by its in-range child"), TestWorld->DoesReplicatedObjectExistOnClient(ServerParent, ClientId));
		ENTITY_TEST_TRUE(TEXT("Grandparent should initially be promoted by the child"), TestWorld->DoesReplicatedObjectExistOnClient(ServerGrandParent, ClientId));

		// Phase 2: filter out the parent
		ServerParent->CreateComponentNative<verse::presentation_component>();

		TestWorld->TickAllUntil([&]()
		{
			return !TestWorld->DoesReplicatedObjectExistOnClient(ServerParent, ClientId)
				&& !TestWorld->DoesReplicatedObjectExistOnClient(ServerChild, ClientId)
				&& !TestWorld->DoesReplicatedObjectExistOnClient(ServerGrandParent, ClientId);
		});

		ENTITY_TEST_FALSE(TEXT("Child should be cascade-culled because its creation-dep parent is unreachable"), TestWorld->DoesReplicatedObjectExistOnClient(ServerChild, ClientId));

		ENTITY_TEST_FALSE(TEXT("Parent should be culled once the presentation_component excludes it"), TestWorld->DoesReplicatedObjectExistOnClient(ServerParent, ClientId));
		
		ENTITY_TEST_FALSE(TEXT("GrandParent should be not be relevant because the child did not promote it"), TestWorld->DoesReplicatedObjectExistOnClient(ServerGrandParent, ClientId));


		// Phase 3: removing the presentation_component restores replication for both entities.
		ENTITY_TEST_TRUE(TEXT("Presentation component was removed"), ServerParent->RemoveComponentOfType<verse::presentation_component>());

		TestWorld->TickAllUntil([&]()
		{
			return TestWorld->DoesReplicatedObjectExistOnClient(ServerParent, ClientId)
				&& TestWorld->DoesReplicatedObjectExistOnClient(ServerChild, ClientId)
				&& TestWorld->DoesReplicatedObjectExistOnClient(ServerGrandParent, ClientId);
		});

		ENTITY_TEST_TRUE(TEXT("Child should replicate again once the parent is reachable"), TestWorld->DoesReplicatedObjectExistOnClient(ServerChild, ClientId));

		ENTITY_TEST_TRUE(TEXT("Parent should replicate again once the presentation filter is removed"), TestWorld->DoesReplicatedObjectExistOnClient(ServerParent, ClientId));

		ENTITY_TEST_TRUE(TEXT("GrandParent should replicate again because the parent is promoted"), TestWorld->DoesReplicatedObjectExistOnClient(ServerGrandParent, ClientId));
	});
}

} // namespace FEntityTest

#endif // WITH_AUTOMATION_WORKER
#endif // WITH_EDITOR
