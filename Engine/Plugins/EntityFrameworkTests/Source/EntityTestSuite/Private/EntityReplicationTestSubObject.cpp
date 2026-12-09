// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Component.h"
#include "Entity.h"
#include "EntityReplicationTestClasses.h"
#include "EntityReplicationUtil.h"
#include "EntityTestUtils.h"
#include "ReplicationEntityComponent.h"
#include "SceneGraphNetAPI.h"
#include "SimulationEntity.h"

#include "Misc/AutomationTest.h"

#include "Tests/NetTestHelpers.h"

#include "Engine/World.h"

#if WITH_EDITOR
#if WITH_AUTOMATION_WORKER

namespace FEntityTest
{

BEGIN_DEFINE_SPEC(FEntityReplication_OptionalSubObjectOverride, "SceneGraph.Replication(EditorOnly).SubObjects.OptionalOverride", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	FSetupEntityNetTests SetupNetTests;

	uint32 ClientId = 0;
	TSharedPtr<UE::Net::FTestWorlds> TestWorld;

	UE::Net::FTestWorldInstance::FContext ServerContext;
	UE::Net::FTestWorldInstance::FContext ClientContext;

	verse::simulation_entity* ServerSimulation = nullptr;

END_DEFINE_SPEC(FEntityReplication_OptionalSubObjectOverride)

void FEntityReplication_OptionalSubObjectOverride::Define()
{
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

		ServerSimulation = ASimulationEntity::GetSimulationEntity(ServerContext.World, ServerContext.World->PersistentLevel);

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

	It("Base component", [this]()
	{
		// Initially unset subobject does not replicate
		{
			verse::entity* ServerEntity = NewObject<verse::entity>(ServerContext.World);
			ServerEntity->CreateComponentNative<verse::test_subobject_base_component>();
			ServerSimulation->AddEntitiesNative({ ServerEntity });
			TestWorld->TickAll();

			verse::entity* ClientEntity = Cast<verse::entity>(TestWorld->FindReplicatedObjectOnClient(ServerEntity, ClientId));
			ENTITY_TEST_NOT_NULL(TEXT("Owner entity replicated to the client"), ClientEntity);
			verse::test_subobject_base_component* ClientComp = ClientEntity->GetComponentByType<verse::test_subobject_base_component>();
			ENTITY_TEST_NOT_NULL(TEXT("Owner component replicated to the client"), ClientComp);

			ENTITY_TEST_FALSE(TEXT("Subobject is unset on the client"), ClientComp->GetSubObject() != nullptr);
		}

		// SetSubObject creates and replicates the subobject
		{
			verse::entity* ServerEntity = NewObject<verse::entity>(ServerContext.World);
			verse::test_subobject_base_component* ServerComp = ServerEntity->CreateComponentNative<verse::test_subobject_base_component>();
			ServerSimulation->AddEntitiesNative({ ServerEntity });
			TestWorld->TickAll();

			verse::test_subobject_value* ServerSubObject = ServerComp->SetSubObject();
			ServerSubObject->SetVarInt(101);
			TestWorld->TickAll();

			verse::entity* ClientEntity = Cast<verse::entity>(TestWorld->FindReplicatedObjectOnClient(ServerEntity, ClientId));
			ENTITY_TEST_NOT_NULL(TEXT("Owner entity replicated to the client"), ClientEntity);
			verse::test_subobject_base_component* ClientComp = ClientEntity->GetComponentByType<verse::test_subobject_base_component>();
			ENTITY_TEST_NOT_NULL(TEXT("Owner component replicated to the client"), ClientComp);
			verse::test_subobject_value* ClientSubObject = TestWorld->FindReplicatedObjectOnClient(ServerSubObject, ClientId);
			ENTITY_TEST_NOT_NULL(TEXT("Subobject replicated to the client"), ClientSubObject);

			ENTITY_TEST_TRUE(TEXT("Client component reports the subobject is set"), ClientComp->GetSubObject() != nullptr);
			ENTITY_TEST_TRUE(TEXT("Client subobject outer is the client component"), ClientSubObject->GetOuter() == ClientComp);
			ENTITY_TEST_TRUE(TEXT("Client field points to the replicated subobject"), ClientComp->GetSubObject() == ClientSubObject);
			ENTITY_TEST_TRUE(TEXT("Created subobject value (101) replicated"), ClientSubObject->VarInt.Get() == 101);
		}

		// Modify the value via the setter method
		{
			verse::entity* ServerEntity = NewObject<verse::entity>(ServerContext.World);
			verse::test_subobject_base_component* ServerComp = ServerEntity->CreateComponentNative<verse::test_subobject_base_component>();
			ServerSimulation->AddEntitiesNative({ ServerEntity });
			TestWorld->TickAll();

			verse::test_subobject_value* ServerSubObject = ServerComp->SetSubObject();
			TestWorld->TickAll();

			verse::test_subobject_value* ClientSubObject = TestWorld->FindReplicatedObjectOnClient(ServerSubObject, ClientId);
			ENTITY_TEST_NOT_NULL(TEXT("Subobject replicated to the client"), ClientSubObject);

			ServerSubObject->SetVarInt(4321);
			TestWorld->TickAll();

			ENTITY_TEST_TRUE(TEXT("Subobject value replicated via setter"), ClientSubObject->VarInt.Get() == 4321);
			ENTITY_TEST_TRUE(TEXT("Subobject OnRep fired exactly once"), ClientSubObject->OnRep_VarIntCount == 1);
		}

		// Modify the value via direct TPtr set
		{
			verse::entity* ServerEntity = NewObject<verse::entity>(ServerContext.World);
			verse::test_subobject_base_component* ServerComp = ServerEntity->CreateComponentNative<verse::test_subobject_base_component>();
			ServerSimulation->AddEntitiesNative({ ServerEntity });
			TestWorld->TickAll();

			verse::test_subobject_value* ServerSubObject = ServerComp->SetSubObject();
			TestWorld->TickAll();

			verse::test_subobject_value* ClientSubObject = TestWorld->FindReplicatedObjectOnClient(ServerSubObject, ClientId);
			ENTITY_TEST_NOT_NULL(TEXT("Subobject replicated to the client"), ClientSubObject);

			ServerSubObject->VarInt.Set(7777, ServerSubObject);
			TestWorld->TickAll();

			ENTITY_TEST_TRUE(TEXT("Subobject value replicated via direct set"), ClientSubObject->VarInt.Get() == 7777);
		}

		// Replace the whole subobject
		{
			verse::entity* ServerEntity = NewObject<verse::entity>(ServerContext.World);
			verse::test_subobject_base_component* ServerComp = ServerEntity->CreateComponentNative<verse::test_subobject_base_component>();
			ServerSimulation->AddEntitiesNative({ ServerEntity });
			TestWorld->TickAll();

			verse::test_subobject_value* ServerSubObjectA = ServerComp->SetSubObject();
			ServerSubObjectA->SetVarInt(11);
			TestWorld->TickAll();

			verse::test_subobject_value* ClientSubObjectA = TestWorld->FindReplicatedObjectOnClient(ServerSubObjectA, ClientId);
			ENTITY_TEST_NOT_NULL(TEXT("First subobject replicated"), ClientSubObjectA);
			ENTITY_TEST_TRUE(TEXT("First subobject value replicated"), ClientSubObjectA->VarInt.Get() == 11);

			verse::test_subobject_value* ServerSubObjectB = ServerComp->SetSubObject();
			ServerSubObjectB->SetVarInt(22);
			TestWorld->TickAll();

			ENTITY_TEST_FALSE(TEXT("Replaced subobject stops replicating"), TestWorld->IsServerObjectReplicated(ServerSubObjectA));

			verse::test_subobject_value* ClientSubObjectB = TestWorld->FindReplicatedObjectOnClient(ServerSubObjectB, ClientId);
			ENTITY_TEST_NOT_NULL(TEXT("Replacement subobject replicated"), ClientSubObjectB);
			ENTITY_TEST_TRUE(TEXT("Replacement subobject value replicated"), ClientSubObjectB->VarInt.Get() == 22);

			verse::entity* ClientEntity = Cast<verse::entity>(TestWorld->FindReplicatedObjectOnClient(ServerEntity, ClientId));
			ENTITY_TEST_NOT_NULL(TEXT("Owner entity replicated to the client"), ClientEntity);
			verse::test_subobject_base_component* ClientComp = ClientEntity->GetComponentByType<verse::test_subobject_base_component>();
			ENTITY_TEST_NOT_NULL(TEXT("Owner component replicated to the client"), ClientComp);
			ENTITY_TEST_TRUE(TEXT("Client field now points to the replacement subobject"), ClientComp->GetSubObject() == ClientSubObjectB);
		}

		// Reset clears the subobject
		{
			verse::entity* ServerEntity = NewObject<verse::entity>(ServerContext.World);
			verse::test_subobject_base_component* ServerComp = ServerEntity->CreateComponentNative<verse::test_subobject_base_component>();
			ServerSimulation->AddEntitiesNative({ ServerEntity });
			TestWorld->TickAll();

			verse::test_subobject_value* ServerSubObject = ServerComp->SetSubObject();
			ServerSubObject->SetVarInt(303);
			TestWorld->TickAll();
			verse::test_subobject_value* ClientSubObjectBeforeReset = TestWorld->FindReplicatedObjectOnClient(ServerSubObject, ClientId);
			ENTITY_TEST_NOT_NULL(TEXT("Subobject replicated before reset"), ClientSubObjectBeforeReset);
			ENTITY_TEST_TRUE(TEXT("Subobject value (303) replicated before reset"), ClientSubObjectBeforeReset->VarInt.Get() == 303);

			ServerComp->ResetSubObject();
			TestWorld->TickAll();

			verse::entity* ClientEntity = Cast<verse::entity>(TestWorld->FindReplicatedObjectOnClient(ServerEntity, ClientId));
			ENTITY_TEST_NOT_NULL(TEXT("Owner entity replicated to the client"), ClientEntity);
			verse::test_subobject_base_component* ClientComp = ClientEntity->GetComponentByType<verse::test_subobject_base_component>();
			ENTITY_TEST_NOT_NULL(TEXT("Owner component replicated to the client"), ClientComp);

			ENTITY_TEST_FALSE(TEXT("Subobject stops replicating after reset"), TestWorld->IsServerObjectReplicated(ServerSubObject));
			ENTITY_TEST_FALSE(TEXT("Client field cleared after reset"), ClientComp->GetSubObject() != nullptr);
		}

		// SetSubObjectDirect with an externally constructed subobject
		{
			verse::entity* ServerEntity = NewObject<verse::entity>(ServerContext.World);
			verse::test_subobject_base_component* ServerComp = ServerEntity->CreateComponentNative<verse::test_subobject_base_component>();
			ServerSimulation->AddEntitiesNative({ ServerEntity });
			TestWorld->TickAll();

			verse::test_subobject_value* ServerSubObject = NewObject<verse::test_subobject_value>(ServerComp);
			ServerComp->SetSubObjectDirect(ServerSubObject);
			ServerSubObject->SetVarInt(99);
			TestWorld->TickAll();

			verse::entity* ClientEntity = Cast<verse::entity>(TestWorld->FindReplicatedObjectOnClient(ServerEntity, ClientId));
			ENTITY_TEST_NOT_NULL(TEXT("Owner entity replicated to the client"), ClientEntity);
			verse::test_subobject_base_component* ClientComp = ClientEntity->GetComponentByType<verse::test_subobject_base_component>();
			ENTITY_TEST_NOT_NULL(TEXT("Owner component replicated to the client"), ClientComp);
			verse::test_subobject_value* ClientSubObject = TestWorld->FindReplicatedObjectOnClient(ServerSubObject, ClientId);
			ENTITY_TEST_NOT_NULL(TEXT("Externally constructed subobject replicated"), ClientSubObject);

			ENTITY_TEST_TRUE(TEXT("Externally constructed subobject value replicated"), ClientSubObject->VarInt.Get() == 99);
			ENTITY_TEST_TRUE(TEXT("Client subobject outer is the client component"), ClientSubObject->GetOuter() == ClientComp);
		}

		// Subobject set before init re-registers on init (the map/prefab path)
		{
			verse::entity* ServerEntity = NewObject<verse::entity>(ServerContext.World);
			verse::test_subobject_base_component* ServerComp = ServerEntity->CreateComponentNative<verse::test_subobject_base_component>();

			verse::test_subobject_value* ServerSubObject = NewObject<verse::test_subobject_value>(ServerComp);
			ServerComp->SetSubObjectDirect(ServerSubObject);
			ServerSubObject->SetVarInt(555);

			ServerSimulation->AddEntitiesNative({ ServerEntity });
			TestWorld->TickAll();

			verse::test_subobject_value* ClientSubObject = TestWorld->FindReplicatedObjectOnClient(ServerSubObject, ClientId);
			ENTITY_TEST_NOT_NULL(TEXT("Subobject set before init re-registered and replicated"), ClientSubObject);
			ENTITY_TEST_TRUE(TEXT("Pre-init subobject value replicated"), ClientSubObject->VarInt.Get() == 555);
		}
	});

	It("Derived component", [this]()
	{
		// Derived component overrides the subobject in its class definition
		{
			verse::entity* ServerEntity = NewObject<verse::entity>(ServerContext.World);
			verse::test_subobject_base_component* ServerComp = ServerEntity->CreateComponentNative<verse::test_subobject_base_component_derived>();
			ServerSimulation->AddEntitiesNative({ ServerEntity });
			TestWorld->TickAll();

			verse::test_subobject_value* ServerSubObject = ServerComp->SetSubObject();
			TestWorld->TickAll();

			verse::entity* ClientEntity = Cast<verse::entity>(TestWorld->FindReplicatedObjectOnClient(ServerEntity, ClientId));
			ENTITY_TEST_NOT_NULL(TEXT("Owner entity replicated to the client"), ClientEntity);
			verse::test_subobject_base_component* ClientComp = ClientEntity->GetComponentByType<verse::test_subobject_base_component>();
			ENTITY_TEST_NOT_NULL(TEXT("Derived owner component replicated to the client"), ClientComp);
			verse::test_subobject_value* ClientSubObject = TestWorld->FindReplicatedObjectOnClient(ServerSubObject, ClientId);
			ENTITY_TEST_NOT_NULL(TEXT("Derived component subobject replicated"), ClientSubObject);

			ENTITY_TEST_TRUE(TEXT("Client field reports the subobject is set"), ClientComp->GetSubObject() != nullptr);
			ENTITY_TEST_TRUE(TEXT("Derived subobject Verse <override> default (200) replicated"), ClientSubObject->VarInt.Get() == 200);
		}

		// Inherited setter and reset paths work on the derived component
		{
			verse::entity* ServerEntity = NewObject<verse::entity>(ServerContext.World);
			verse::test_subobject_base_component* ServerComp = ServerEntity->CreateComponentNative<verse::test_subobject_base_component_derived>();
			ServerSimulation->AddEntitiesNative({ ServerEntity });
			TestWorld->TickAll();

			verse::test_subobject_value* ServerSubObject = ServerComp->SetSubObject();
			TestWorld->TickAll();

			verse::test_subobject_value* ClientSubObject = TestWorld->FindReplicatedObjectOnClient(ServerSubObject, ClientId);
			ENTITY_TEST_NOT_NULL(TEXT("Derived component subobject replicated"), ClientSubObject);

			ServerSubObject->SetVarInt(1212);
			TestWorld->TickAll();
			ENTITY_TEST_TRUE(TEXT("Derived subobject value replicates via setter"), ClientSubObject->VarInt.Get() == 1212);

			ServerComp->ResetSubObject();
			TestWorld->TickAll();
			ENTITY_TEST_FALSE(TEXT("Derived subobject stops replicating after reset"), TestWorld->IsServerObjectReplicated(ServerSubObject));

			verse::entity* ClientEntity = Cast<verse::entity>(TestWorld->FindReplicatedObjectOnClient(ServerEntity, ClientId));
			ENTITY_TEST_NOT_NULL(TEXT("Owner entity replicated to the client"), ClientEntity);
			verse::test_subobject_base_component* ClientComp = ClientEntity->GetComponentByType<verse::test_subobject_base_component>();
			ENTITY_TEST_NOT_NULL(TEXT("Owner component replicated to the client"), ClientComp);
			ENTITY_TEST_FALSE(TEXT("Derived client field cleared after reset"), ClientComp->GetSubObject() != nullptr);
		}
	});

	It("Construction in Verse", [this]()
	{
		// Compnent uses Archetype field default to set the subobject
		{
			verse::entity* ServerEntity = NewObject<verse::entity>(ServerContext.World);
			verse::test_subobject_override_component* ServerComp = ServerEntity->CreateComponentNative<verse::test_subobject_override_component>();
			ServerSimulation->AddEntitiesNative({ ServerEntity });
			TestWorld->TickAll();

			verse::test_subobject_value* ServerSubObject = ServerComp->GetSubObject();
			ENTITY_TEST_NOT_NULL(TEXT("Field-default subobject exists on the server"), ServerSubObject);
			verse::test_subobject_value* ClientSubObject = TestWorld->FindReplicatedObjectOnClient(ServerSubObject, ClientId);
			ENTITY_TEST_NOT_NULL(TEXT("Field-default subobject replicated"), ClientSubObject);
			ENTITY_TEST_TRUE(TEXT("Field-default value (777) replicated"), ClientSubObject->VarInt.Get() == 777);
		}

		// Runtime construction: test_subobject_runtime_component constructs the subobject in its OnBeginSimulation
		{
			verse::entity* ServerEntity = NewObject<verse::entity>(ServerContext.World);
			verse::test_subobject_runtime_component* ServerComp = ServerEntity->CreateComponentNative<verse::test_subobject_runtime_component>();
			ServerSimulation->AddEntitiesNative({ ServerEntity });
			// One tick runs OnBeginSimulation (which assigns the subobject), another replicates it.
			TestWorld->TickAll(2);

			verse::test_subobject_value* ServerSubObject = ServerComp->GetSubObject();
			ENTITY_TEST_NOT_NULL(TEXT("Runtime-constructed subobject exists on the server"), ServerSubObject);
			verse::test_subobject_value* ClientSubObject = TestWorld->FindReplicatedObjectOnClient(ServerSubObject, ClientId);
			ENTITY_TEST_NOT_NULL(TEXT("Runtime-constructed subobject replicated"), ClientSubObject);
			ENTITY_TEST_TRUE(TEXT("Runtime-constructed value (888) replicated"), ClientSubObject->VarInt.Get() == 888);
		}

		// In-function pattern: test_subobject_infunction_component assigns its subobject in OnBeginSimulation
		{
			verse::entity* ServerEntity = NewObject<verse::entity>(ServerContext.World);
			ServerEntity->CreateComponentNative<verse::test_subobject_infunction_component>();
			ServerSimulation->AddEntitiesNative({ ServerEntity });
			TestWorld->TickAll(2);

			verse::test_subobject_base_component* ServerComp = ServerEntity->GetComponentByType<verse::test_subobject_base_component>();
			ENTITY_TEST_NOT_NULL(TEXT("In-function owner component exists"), ServerComp);
			verse::test_subobject_value* ServerSubObject = ServerComp->GetSubObject();
			ENTITY_TEST_NOT_NULL(TEXT("In-function subobject exists on the server"), ServerSubObject);
			verse::test_subobject_value* ClientSubObject = TestWorld->FindReplicatedObjectOnClient(ServerSubObject, ClientId);
			ENTITY_TEST_NOT_NULL(TEXT("In-function subobject replicated"), ClientSubObject);
			ENTITY_TEST_TRUE(TEXT("In-function post-construction value (1111) replicated"), ClientSubObject->VarInt.Get() == 1111);
		}
	});
}

} // end namespace FEntityTest

#endif //WITH_AUTOMATION_WORKER
#endif //WITH_EDITOR
