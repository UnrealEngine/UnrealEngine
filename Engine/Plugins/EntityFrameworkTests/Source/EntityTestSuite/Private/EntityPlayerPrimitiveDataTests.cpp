// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityPlayerPrimitiveDataTests.h"

#include "EntityMassHelper.h"
#include "EntityTestSuite.test_player_primitive_data_component.gen.ipp"
#include "EntityTestSuite.test_player_primitive_data_mesh_component.gen.ipp"
#include "EntityTestSuite.test_player_primitive_data_payload.gen.ipp"
#include "EntityTestUtils.h"
#include "EntityVerseEngineSubsystem.h"
#include "Mass/EntityView.h"
#include "Mesh/MassEngineMeshFragments.h"
#include "PlayerPrimitiveDataEntityComponent.h"
#include "ReplicationEntityComponent.h"
#include "SceneGraphMassCVarNames.h"
#include "SimulationEntity.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Utils/ContentScopeRepository.h"

namespace verse
{
TEST_PLAYER_PRIMITIVE_DATA_MESH_COMPONENT_IMPL()
TEST_PLAYER_PRIMITIVE_DATA_PAYLOAD_IMPL()
TEST_PLAYER_PRIMITIVE_DATA_COMPONENT_IMPL()
}

#if WITH_EDITOR
#if WITH_AUTOMATION_WORKER

// Coverage for the per-player custom primitive data feature on a replicated entity:
// the component set a real consumer carries replicates, the mesh keeps the slots its data component reserved,
// the mesh stays off the ISM path on both sides (an ISM group cannot vary custom primitive data per entity),
// and the server-side Verse invalidation - the real InvalidatePlayerPrimitiveData,
// through the real payload type - runs against it.
//
// NOT covered here: the client-side compute callback,
// the last hop where the replicated payload makes each client write its own color.
// Three harness limits block it:
//   1. The harness client's PlayerState has no online identity,
//      and UVerseSimulationSubsystem::GetOrCreateAgentFromController refuses to create the verse::player
//      the compute pass iterates when verse.SceneGraph.BlockAgentIfNoNetId is set.
//   2. The predicts runtime resolves the world it registers and replicates against from GWorld,
//      which a multi-world test harness never sets.
//   3. Predicts only initializes when Verse.Predicts.Enabled is set at startup, not per test.
// The predicts testcase inside FSceneGraphPhysics is disabled too, though pending a Coro integration rather than
// these limits; it works around limits 2 and 3 the same way this spec does (a GWorld pin, a startup-cvar self-skip).
// The Verse half of this fixture already implements the client callback, so that hop is additive work.
namespace FEntityTest
{

BEGIN_DEFINE_SPEC(FPlayerPrimitiveData_Replication, "SceneGraph.PlayerPrimitiveData(EditorOnly).Replication", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

struct FTestEntity
{
	verse::entity* Entity = nullptr;
	verse::replication_component* ReplicationComponent = nullptr;
	verse::test_player_primitive_data_mesh_component* MeshComponent = nullptr;
	verse::player_primitive_data_component* PrimitiveDataComponent = nullptr;
	verse::test_player_primitive_data_component* TestComponent = nullptr;
};

FSetupEntityNetTests SetupNetTests;

FTestEntity ServerEntity;
FTestEntity ClientEntity;

// A mesh with no data component: the positive control proving ISM candidacy is on at all in this fixture,
// so the opt-out assertions below cannot pass vacuously.
FTestEntity ServerPlainEntity;
FTestEntity ClientPlainEntity;
uint32 ClientId = 0;
TSharedPtr<UE::Net::FTestWorlds> TestWorld;

verse::simulation_entity* ServerSimulation = nullptr;
verse::simulation_entity* ClientSimulation = nullptr;

/**
 * Scoped console variable override that both writes and restores at SetByCode.
 * The shared FScopedCVarOverrideInt writes at a higher priority, and the priority survives its restore, which
 * blocks the SetByCode overrides the other SceneGraph suites rely on for the rest of the process.
 */
struct FScopedCodeCVar
{
	FScopedCodeCVar(const TCHAR* InName, const bool bValue)
		: Variable(IConsoleManager::Get().FindConsoleVariable(InName))
	{
		// Not every target registers every overridden cvar; a missing one just has nothing to restore.
		if (Variable)
		{
			bSavedValue = Variable->GetBool();
			Variable->Set(bValue, ECVF_SetByCode);
			ensureAlwaysMsgf(Variable->GetBool() == bValue,
				TEXT("Console variable '%s' rejected the SetByCode override; the fixture would run against the wrong configuration."), InName);
		}
	}

	~FScopedCodeCVar()
	{
		if (Variable)
		{
			Variable->Set(bSavedValue, ECVF_SetByCode);
		}
	}

	IConsoleVariable* Variable = nullptr;
	bool bSavedValue = false;
};

TArray<TUniquePtr<FScopedCodeCVar>> TempCVars;

UE::Net::FTestWorldInstance::FContext ServerContext;
UE::Net::FTestWorldInstance::FContext ClientContext;

/** The color the invalidation asks the clients to compute. */
static constexpr double RequestedColor[3] = {0.25, 0.5, 0.75};

/** Slots player_primitive_data_component reserves at initialization to claim the ISM opt-out. */
static constexpr int32 NumReservedSlots = 4;

END_DEFINE_SPEC(FPlayerPrimitiveData_Replication)

void FPlayerPrimitiveData_Replication::Define()
{
	using namespace UE::Net;

	BeforeEach([this]()
	{
		// Disable a false negative that can occur in some environments.
		TempCVars.Add(MakeUnique<FScopedCodeCVar>(TEXT("CommonUI.Debug.CheckGameViewportClientValid"), false));

		// The mesh implementation is picked when the component initializes,
		// so both overrides have to be in place before the server entity below is built,
		// and the Mass entity has to exist at all for the fragment to land.
		TempCVars.Add(MakeUnique<FScopedCodeCVar>(TEXT("SceneGraph.CreateMassEntity"), true));
		TempCVars.Add(MakeUnique<FScopedCodeCVar>(UE::SceneGraphConfig::MassRenderingEnabledCVarName, true));
		TempCVars.Add(MakeUnique<FScopedCodeCVar>(UE::SceneGraphConfig::MassAutoISMRenderingEnabledCVarName, true));
		TempCVars.Add(MakeUnique<FScopedCodeCVar>(UE::SceneGraphConfig::MassCustomPrimitiveDataEnabledCVarName, true));

		SetupNetTests.BeforeEach();

		TestWorld = MakeShared<UE::Net::FTestWorlds, ESPMode::ThreadSafe>(EReplicationSystem::Iris);
		TestWorld->SetDescription(GetTestFullName());
		SetupNetTests.OnTestWorldCreated(*TestWorld.Get());

		ClientId = TestWorld->ConnectNewClient();

		ServerContext = TestWorld->Server.GetTestContext();
		ClientContext = TestWorld->Clients[ClientId].GetTestContext();

		ServerSimulation = ASimulationEntity::GetRootSimulationEntity(ServerContext.World);
		ClientSimulation = ASimulationEntity::GetRootSimulationEntity(ClientContext.World);

		// Put the client's view where the entity is, so it stays relevant to that connection.
		TestWorld->MovePlayerToLocation(ClientId, FVector::ZeroVector);

		// Build the server entity the way a real consumer presents:
		// the data-driving component is attached before the entity enters the scene,
		// so the mesh implementation sees a reserved store and opts out of ISM batching.
		{
			UContentScopeRepository::FScopeGuard ScopeGuard(UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), ServerSimulation);

			ServerEntity.Entity = NewObject<verse::entity>(ServerContext.World);
			ServerSimulation->AddEntitiesNative({ ServerEntity.Entity });

			ServerEntity.ReplicationComponent = FEntityAutomationAccess::CreateComponent<verse::replication_component>(ServerEntity.Entity);

			// One add, not two: on an in-scene entity each add initializes and scene-adds immediately,
			// so a data component added first has no mesh to reserve on,
			// and added second it reserves after the mesh chose ISM.
			ServerEntity.MeshComponent = FEntityAutomationAccess::ConstructComponent<verse::test_player_primitive_data_mesh_component>(ServerEntity.Entity);
			ServerEntity.PrimitiveDataComponent = FEntityAutomationAccess::ConstructComponent<verse::player_primitive_data_component>(ServerEntity.Entity);
			ServerEntity.TestComponent = FEntityAutomationAccess::ConstructComponent<verse::test_player_primitive_data_component>(ServerEntity.Entity);
			if (ServerEntity.MeshComponent && ServerEntity.PrimitiveDataComponent && ServerEntity.TestComponent)
			{
				ServerEntity.Entity->AddComponentsNative({ ServerEntity.MeshComponent, ServerEntity.PrimitiveDataComponent, ServerEntity.TestComponent });
			}

			// The same mesh type with no data component: it must take the ISM path both sides.
			ServerPlainEntity.Entity = NewObject<verse::entity>(ServerContext.World);
			ServerSimulation->AddEntitiesNative({ ServerPlainEntity.Entity });
			ServerPlainEntity.ReplicationComponent = FEntityAutomationAccess::CreateComponent<verse::replication_component>(ServerPlainEntity.Entity);
			ServerPlainEntity.MeshComponent = FEntityAutomationAccess::CreateComponent<verse::test_player_primitive_data_mesh_component>(ServerPlainEntity.Entity);
		}

		TestWorld->TickAll();

		{
			UContentScopeRepository::FScopeGuard ScopeGuard(UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), ClientSimulation);

			ClientEntity.Entity = TestWorld->FindReplicatedObjectOnClient<verse::entity>(ServerEntity.Entity, ClientId);
			if (ClientEntity.Entity)
			{
				ClientEntity.ReplicationComponent = ClientEntity.Entity->GetComponentByType<verse::replication_component>();
				ClientEntity.MeshComponent = ClientEntity.Entity->GetComponentByType<verse::test_player_primitive_data_mesh_component>();
				ClientEntity.PrimitiveDataComponent = ClientEntity.Entity->GetComponentByType<verse::player_primitive_data_component>();
				ClientEntity.TestComponent = ClientEntity.Entity->GetComponentByType<verse::test_player_primitive_data_component>();
			}

			ClientPlainEntity.Entity = TestWorld->FindReplicatedObjectOnClient<verse::entity>(ServerPlainEntity.Entity, ClientId);
			if (ClientPlainEntity.Entity)
			{
				ClientPlainEntity.MeshComponent = ClientPlainEntity.Entity->GetComponentByType<verse::test_player_primitive_data_mesh_component>();
			}
		}

		FlushAsyncLoading();
	});

	AfterEach([this]()
	{
		if (ServerEntity.Entity)
		{
			ServerEntity.Entity->RemoveFromParent();
			FEntityTestHelpers::RemoveTedsEntityData(ServerEntity.Entity);
			ServerEntity = {};
		}

		if (ServerPlainEntity.Entity)
		{
			ServerPlainEntity.Entity->RemoveFromParent();
			FEntityTestHelpers::RemoveTedsEntityData(ServerPlainEntity.Entity);
			ServerPlainEntity = {};
		}

		if (TestWorld.Get())
		{
			TestWorld->TickAll();
		}

		ClientEntity = {};
		ClientPlainEntity = {};
		TestWorld = nullptr;

		SetupNetTests.AfterEach();

		TempCVars.Reset();
	});

	It("Replicates a mesh carrying player primitive data and keeps it off the ISM path", [this]()
	{
		ENTITY_TEST_NOT_NULL(TEXT("The server entity was built"), ServerEntity.Entity);
		// Looked up rather than read from the fixture members: a member is non-null the moment ConstructComponent
		// returns, so only an attachment lookup proves the batched AddComponentsNative ran.
		ENTITY_TEST_NOT_NULL(TEXT("The server entity carries the test mesh component"),
			ServerEntity.Entity->GetComponentByType<verse::test_player_primitive_data_mesh_component>());
		ENTITY_TEST_NOT_NULL(TEXT("The server entity carries a player primitive data component"),
			ServerEntity.Entity->GetComponentByType<verse::player_primitive_data_component>());
		ENTITY_TEST_NOT_NULL(TEXT("The server entity carries the test component"),
			ServerEntity.Entity->GetComponentByType<verse::test_player_primitive_data_component>());

		ENTITY_TEST_NOT_NULL(TEXT("The entity replicated to the client"), ClientEntity.Entity);
		ENTITY_TEST_NOT_NULL(TEXT("The mesh component replicated to the client"), ClientEntity.MeshComponent);
		ENTITY_TEST_NOT_NULL(TEXT("The player primitive data component replicated to the client"), ClientEntity.PrimitiveDataComponent);
		ENTITY_TEST_NOT_NULL(TEXT("The test component replicated to the client"), ClientEntity.TestComponent);

		// The reservation runs on both sides at component initialization;
		// it is what the compute callback overwrites on the client,
		// and what keeps the mesh off the ISM path on either side.
		ENTITY_TEST_EQUAL(TEXT("The server mesh carries the reserved custom primitive data slots"),
			ServerEntity.MeshComponent->GetCustomPrimitiveData().Data.Num(), NumReservedSlots);
		ENTITY_TEST_EQUAL(TEXT("The client mesh carries the reserved custom primitive data slots"),
			ClientEntity.MeshComponent->GetCustomPrimitiveData().Data.Num(), NumReservedSlots);

		// The plain sibling is the positive control: without it a missing tag could as well mean ISM candidacy
		// never ran at all, and both opt-out assertions below would pass vacuously.
		ENTITY_TEST_NOT_NULL(TEXT("The plain control entity replicated to the client"), ClientPlainEntity.Entity);
		const FMassEntityView ClientPlainView = UE::SceneGraphAPI::Mass::GetEntityView(ClientPlainEntity.Entity);
		ENTITY_TEST_TRUE(TEXT("The plain control entity has a Mass entity on the client"), ClientPlainView.IsValid());
		ENTITY_TEST_TRUE(TEXT("A plain mesh is an ISM candidate on the client"), ClientPlainView.HasTag<FMassRenderISMCandidateTag>());

		const FMassEntityView ServerPlainView = UE::SceneGraphAPI::Mass::GetEntityView(ServerPlainEntity.Entity);
		ENTITY_TEST_TRUE(TEXT("The plain control entity has a Mass entity on the server"), ServerPlainView.IsValid());
		ENTITY_TEST_TRUE(TEXT("A plain mesh is an ISM candidate on the server"), ServerPlainView.HasTag<FMassRenderISMCandidateTag>());

		const FMassEntityView ClientView = UE::SceneGraphAPI::Mass::GetEntityView(ClientEntity.Entity);
		ENTITY_TEST_TRUE(TEXT("The client entity has a Mass entity"), ClientView.IsValid());
		ENTITY_TEST_FALSE(TEXT("A mesh carrying player primitive data opts out of ISM batching on the client"),
			ClientView.HasTag<FMassRenderISMCandidateTag>());

		const FMassEntityView ServerView = UE::SceneGraphAPI::Mass::GetEntityView(ServerEntity.Entity);
		ENTITY_TEST_TRUE(TEXT("The server entity has a Mass entity"), ServerView.IsValid());
		ENTITY_TEST_FALSE(TEXT("A mesh carrying player primitive data opts out of ISM batching on the server"),
			ServerView.HasTag<FMassRenderISMCandidateTag>());

		// Drive the real Verse subscription and invalidation.
		// Their delivery to the client cannot be observed here (see the file header);
		// what is asserted is that payload construction, the subscription and InvalidatePlayerPrimitiveData
		// run against this entity, and below, that the server side comes out untouched.
		{
			// The predicts runtime registers against GWorld, which this harness never sets.
			UWorld* PrevWorld = GWorld;
			GWorld = TestWorld->Server.GetWorld();
			ON_SCOPE_EXIT{ GWorld = PrevWorld; };

			ServerEntity.TestComponent->SubscribeToComputeEvent(verse::FExecutionContext::GetActiveContext());
			ServerEntity.TestComponent->Invalidate(verse::FExecutionContext::GetActiveContext(), RequestedColor[0], RequestedColor[1], RequestedColor[2]);
		}

		TestWorld->TickAll();

		// The invalidation is a client-facing signal: the server must neither run the compute callback
		// nor write its own store, which stays zeroed at its reserved size.
		ENTITY_TEST_EQUAL(TEXT("The compute callback did not run on the server"),
			ServerEntity.TestComponent->Cpp_ComputeCount, 0);
		const TArray<float>& ServerSlots = ServerEntity.MeshComponent->GetCustomPrimitiveData().Data;
		ENTITY_TEST_EQUAL(TEXT("The invalidation leaves the server mesh store at its reserved size"),
			ServerSlots.Num(), NumReservedSlots);
		ENTITY_TEST_EQUAL(TEXT("The invalidation does not write the server's reserved slots"),
			ServerSlots.IsValidIndex(0) ? ServerSlots[0] : -1.0f, 0.0f);
	});
}

} // namespace FEntityTest

#endif // WITH_AUTOMATION_WORKER
#endif // WITH_EDITOR
