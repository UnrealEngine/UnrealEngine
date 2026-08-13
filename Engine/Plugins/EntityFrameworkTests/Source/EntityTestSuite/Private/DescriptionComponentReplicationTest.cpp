// Copyright Epic Games, Inc. All Rights Reserved.

#include "Component.h"
#include "DescriptionComponent.h"
#include "Entity.h"
#include "EntityTestUtils.h"
#include "ReplicationEntityComponent.h"

#include "Internationalization/Text.h"
#include "Localization/VerseLocalizationHelper.h"
#include "Localization/VerseMessage.h"
#include "Misc/AutomationTest.h"
#include "Tests/NetTestHelpers.h"

#include "UObject/UObjectGlobals.h"

#if WITH_EDITOR
#if WITH_AUTOMATION_WORKER

#include "SimulationEntity.h"

namespace FEntityTest
{

BEGIN_DEFINE_SPEC(FEntityReplication_DescriptionComponent, "SceneGraph.Replication(EditorOnly).DescriptionComponent", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	FSetupEntityNetTests SetupNetTests;

	uint32 ClientId = 0;

	TSharedPtr<UE::Net::FTestWorlds> TestWorld;

	UE::Net::FTestWorldInstance::FContext ServerContext;
	UE::Net::FTestWorldInstance::FContext ClientContext;

	verse::simulation_entity* ServerSimulation = nullptr;

END_DEFINE_SPEC(FEntityReplication_DescriptionComponent)

void FEntityReplication_DescriptionComponent::Define()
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

	It("A name set before the client sees the entity survives initial replication", [this]()
	{
		const FText ExpectedName = FText::FromString(TEXT("EntityTestSuite description name"));

		verse::entity* ServerEntity = NewObject<verse::entity>(ServerContext.World);
		ServerEntity->CreateComponentNative<verse::replication_component>();
		ServerSimulation->AddEntitiesNative({ ServerEntity });

		verse::description_component* ServerDescription = ServerEntity->CreateComponentNative<verse::description_component>();
		ENTITY_TEST_NOT_NULL(TEXT("Server description component should exist"), ServerDescription);

		ServerDescription->SetNameNative(verse::LocalizationHelper::MakeMessageFromText(ExpectedName, ServerEntity));

		verse::message* ServerName = ServerDescription->GetName();
		ENTITY_TEST_NOT_NULL(TEXT("Server name message should exist"), ServerName);

		TestWorld->TickAll();

		verse::entity* ClientEntity = TestWorld->FindReplicatedObjectOnClient<verse::entity>(ServerEntity, ClientId);
		ENTITY_TEST_NOT_NULL(TEXT("Client entity should exist"), ClientEntity);

		verse::description_component* ClientDescription = ClientEntity->GetComponentByType<verse::description_component>();
		ENTITY_TEST_NOT_NULL(TEXT("Client description component should be attached to the entity"), ClientDescription);

		verse::message* ClientName = ClientDescription->GetName();
		ENTITY_TEST_NOT_NULL(TEXT("Client name message should exist"), ClientName);

		if (ServerName && ClientName)
		{
			ENTITY_TEST_TRUE(TEXT("Client name matches the name the server set"), ClientName->DefaultText.Get() == ServerName->DefaultText.Get());
		}

		ServerEntity->RemoveFromParent();
		TestWorld->TickAll();
	});

	It("A description set before the client sees the entity survives initial replication", [this]()
	{
		const FText ExpectedDescription = FText::FromString(TEXT("EntityTestSuite long description"));
		const FText ExpectedShortDescription = FText::FromString(TEXT("EntityTestSuite short"));

		verse::entity* ServerEntity = NewObject<verse::entity>(ServerContext.World);
		ServerEntity->CreateComponentNative<verse::replication_component>();
		ServerSimulation->AddEntitiesNative({ ServerEntity });

		verse::description_component* ServerDescription = ServerEntity->CreateComponentNative<verse::description_component>();
		ENTITY_TEST_NOT_NULL(TEXT("Server description component should exist"), ServerDescription);

		ServerDescription->SetDescriptionNative(verse::LocalizationHelper::MakeMessageFromText(ExpectedDescription, ServerEntity));
		ServerDescription->SetShortDescriptionNative(verse::LocalizationHelper::MakeMessageFromText(ExpectedShortDescription, ServerEntity));

		verse::message* ServerLong = ServerDescription->GetDescription();
		verse::message* ServerShort = ServerDescription->GetShortDescription();
		ENTITY_TEST_NOT_NULL(TEXT("Server description message should exist"), ServerLong);
		ENTITY_TEST_NOT_NULL(TEXT("Server short description message should exist"), ServerShort);

		TestWorld->TickAll();

		verse::entity* ClientEntity = TestWorld->FindReplicatedObjectOnClient<verse::entity>(ServerEntity, ClientId);
		ENTITY_TEST_NOT_NULL(TEXT("Client entity should exist"), ClientEntity);

		verse::description_component* ClientDescription = ClientEntity->GetComponentByType<verse::description_component>();
		ENTITY_TEST_NOT_NULL(TEXT("Client description component should be attached to the entity"), ClientDescription);

		verse::message* ClientLong = ClientDescription->GetDescription();
		verse::message* ClientShort = ClientDescription->GetShortDescription();
		ENTITY_TEST_NOT_NULL(TEXT("Client description message should exist"), ClientLong);
		ENTITY_TEST_NOT_NULL(TEXT("Client short description message should exist"), ClientShort);

		if (ServerLong && ClientLong)
		{
			ENTITY_TEST_TRUE(TEXT("Client description matches the description the server set"), ClientLong->DefaultText.Get() == ServerLong->DefaultText.Get());
		}

		if (ServerShort && ClientShort)
		{
			ENTITY_TEST_TRUE(TEXT("Client short description matches the short description the server set"), ClientShort->DefaultText.Get() == ServerShort->DefaultText.Get());
		}

		ServerEntity->RemoveFromParent();
		TestWorld->TickAll();
	});

	It("A name changed after the client sees the entity replicates", [this]()
	{
		const FText ExpectedName = FText::FromString(TEXT("EntityTestSuite renamed"));

		verse::entity* ServerEntity = NewObject<verse::entity>(ServerContext.World);
		ServerEntity->CreateComponentNative<verse::replication_component>();
		ServerSimulation->AddEntitiesNative({ ServerEntity });

		verse::description_component* ServerDescription = ServerEntity->CreateComponentNative<verse::description_component>();
		ENTITY_TEST_NOT_NULL(TEXT("Server description component should exist"), ServerDescription);

		TestWorld->TickAll();

		verse::entity* ClientEntity = TestWorld->FindReplicatedObjectOnClient<verse::entity>(ServerEntity, ClientId);
		ENTITY_TEST_NOT_NULL(TEXT("Client entity should exist"), ClientEntity);

		verse::description_component* ClientDescription = ClientEntity->GetComponentByType<verse::description_component>();
		ENTITY_TEST_NOT_NULL(TEXT("Client description component should be attached to the entity"), ClientDescription);

		ServerDescription->SetNameNative(verse::LocalizationHelper::MakeMessageFromText(ExpectedName, ServerEntity));

		TestWorld->TickAll();

		verse::message* ServerName = ServerDescription->GetName();
		verse::message* ClientName = ClientDescription ? ClientDescription->GetName() : nullptr;
		ENTITY_TEST_NOT_NULL(TEXT("Server name message should exist"), ServerName);
		ENTITY_TEST_NOT_NULL(TEXT("Client name message should exist"), ClientName);

		if (ServerName && ClientName)
		{
			ENTITY_TEST_TRUE(TEXT("Client name matches the name the server set"), ClientName->DefaultText.Get() == ServerName->DefaultText.Get());
		}

		ServerEntity->RemoveFromParent();
		TestWorld->TickAll();
	});
}

} // end namespace FEntityTest

#endif //WITH_AUTOMATION_WORKER
#endif //WITH_EDITOR
