// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PredictsTickEventsProbe.h"

#include "AsyncPreloadStallSimulator.h"
#include "Cadence/CadenceStateCacheSubsystem.h"
#include "Cadence/CadenceSubsystem.h"
#include "CadenceTestWorlds.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "Entity.h"
#include "EntityReplicationUtil.h"
#include "EntityTestUtils.h"
#include "EntityVerseEngineSubsystem.h"
#include "HAL/IConsoleManager.h"
#include "Iris/ReplicationSystem/ReplicationSystem.h"
#include "IVersePredictsModule.h"
#include "Misc/AutomationTest.h"
#include "Net/Iris/ReplicationSystem/EngineReplicationBridge.h"
#include "Net/Iris/ReplicationSystem/ReplicationSystemUtil.h"
#include "ReplicationEntityComponent.h"
#include "SimulationEntity.h"
#include "Tests/NetTestHelpers.h"
#include "TransformEntityComponent.h"
#include "Utils/ContentScopeRepository.h"

#if WITH_EDITOR
#if WITH_AUTOMATION_WORKER

namespace CadenceSceneGraphTests
{

// A replicated SceneGraph entity carries the server frame in its Iris frame stamp while Cadence runs, whether Cadence tracks it or not.
// The tracked entity holds a predicts_tick_events_probe: its <predicts> TickEvents handlers make Cadence track the entity's transform.
BEGIN_DEFINE_CADENCE_SPEC(FCadenceSceneGraphReplicationTest, UE::Cadence::Tests::FWorldsSpecBase, "Cadence.SceneGraph.Replication", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	FSetupEntityNetTests SetupNetTests;

	verse::entity* ServerEntity = nullptr;

	static constexpr int32 MaxWaitTicks = 300;

	// Server and one client, the probe on a replicated entity of the server's simulation entity, and that entity replicated to the client.
	// Under a Cadence mode, Cadence is engaged on both sides first.
	virtual bool SetUpWorlds() override
	{
		const bool bCadence = (CadenceMode != UE::Cadence::Tests::ECadenceMode::Off);
		ServerEntity = nullptr;

		SetupNetTests.SetReplicationSystem(EReplicationSystem::Iris);
		SetupNetTests.BeforeEach();
		if (!TestNotNull(TEXT("Verse.Predicts.Enabled cvar exists"), IConsoleManager::Get().FindConsoleVariable(TEXT("Verse.Predicts.Enabled"))))
		{
			return false;
		}
		Fixture.CVars.SetInt(TEXT("Verse.Predicts.Enabled"), 1);

		UE::Cadence::Tests::FFixtureOptions Options = FixtureOptions();
		Options.bSwapPlayerInput = bCadence;
		Options.OnWorldsCreated = [this](UE::Net::FTestWorlds& TestWorld) { SetupNetTests.OnTestWorldCreated(TestWorld); };
		if (!Fixture.SetUp(*this, Options))
		{
			return false;
		}

		if (bCadence && !TestTrue(FString::Printf(TEXT("Fixture setup: Cadence engaged on the server and the client within %d ticks"), MaxWaitTicks), Fixture.TickUntilEngaged(MaxWaitTicks)))
		{
			return false;
		}

		CallOnServer([this]()
		{
			verse::simulation_entity* ServerSim = ASimulationEntity::GetSimulationEntity(Fixture.ServerContext.World, Fixture.ServerContext.World->PersistentLevel);
			ServerEntity = ServerSim ? FEntityAutomationAccess::CreateEntity(ServerSim) : nullptr;
			if (ServerEntity)
			{
				UE::SceneGraphAPI::SetGlobalFTransform(ServerEntity, FTransform(FVector(0.0, 0.0, 100.0)));
				UE::SceneGraphAPI::GetOrCreateTransientComponentByType<verse::replication_component>(ServerEntity);
				ServerEntity->CreateComponentNative<verse::predicts_tick_events_probe>();
			}
		});
		if (!TestNotNull(TEXT("Fixture setup: server entity with a predicts_tick_events_probe"), ServerEntity ? ServerEntity->GetComponentByType<verse::predicts_tick_events_probe>() : nullptr))
		{
			return false;
		}

		const bool bReplicated = Fixture.TickUntil([this]()
		{
			return Fixture.TestWorld->FindReplicatedObjectOnClient(ServerEntity, Fixture.ClientId) != nullptr;
		}, MaxWaitTicks);
		return TestTrue(FString::Printf(TEXT("Fixture setup: the entity replicated to the client within %d ticks"), MaxWaitTicks), bReplicated);
	}

	// Runs Call under the server's GWorld and simulation entity scope, since Predicts and the content scope resolve their world from them.
	void CallOnServer(TFunctionRef<void()> Call)
	{
		UWorld* World = Fixture.ServerContext.World;
		UE::Cadence::Tests::FScopedGWorld ScopedGWorld(World);
		verse::simulation_entity* Sim = ASimulationEntity::GetSimulationEntity(World, World->PersistentLevel);
		UContentScopeRepository::FScopeGuard ScopeGuard(UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), Sim);
		Call();
	}

	verse::entity* CreateUntrackedServerEntity(const FVector& Location)
	{
		verse::entity* Entity = nullptr;
		CallOnServer([this, &Entity, &Location]()
		{
			verse::simulation_entity* ServerSim = ASimulationEntity::GetSimulationEntity(Fixture.ServerContext.World, Fixture.ServerContext.World->PersistentLevel);
			Entity = FEntityAutomationAccess::CreateEntity(ServerSim);
			UE::SceneGraphAPI::SetGlobalFTransform(Entity, FTransform(Location));
			UE::SceneGraphAPI::GetOrCreateTransientComponentByType<verse::replication_component>(Entity);
		});
		return Entity;
	}

	void SetServerLocation(verse::entity* Entity, const FVector& Location)
	{
		CallOnServer([Entity, &Location]() { UE::SceneGraphAPI::SetGlobalFTransform(Entity, FTransform(Location)); });
	}

	/** INDEX_NONE when the entity does not replicate or does not replicate a server frame stamp. */
	int32 ReadServerFrameStamp(const verse::entity* Entity) const
	{
		const UReplicationSystem* ReplicationSystem = UE::Net::FReplicationSystemUtil::GetReplicationSystem(Fixture.ServerContext.World);
		const UE::Net::FNetRefHandle EntityHandle = verse::FAsyncPreloadStallSimulator::GetEntityNetRefHandle(Entity);
		return (ReplicationSystem && EntityHandle.IsValid()) ? ReplicationSystem->GetServerFrameStamp(EntityHandle) : INDEX_NONE;
	}

	bool IsTrackedOnServer(const verse::entity* Entity) const
	{
		const UCadenceStateCacheSubsystem* StateCache = UCadenceStateCacheSubsystem::GetActiveFor(Fixture.ServerContext.World);
		return StateCache && StateCache->IsTracked(Entity->GetComponentByType<verse::transform_component>());
	}

	void TearDownWorlds()
	{
		ServerEntity = nullptr;
		Fixture.TearDown();
		// Predicts keeps per-client state with no per-world cleanup, so drop it or the destroyed test worlds leak.
		VersePredicts().ResetAllDataAndCallbacks();
		SetupNetTests.AfterEach();
	}

END_DEFINE_CADENCE_SPEC(FCadenceSceneGraphReplicationTest)

void FCadenceSceneGraphReplicationTest::Define()
{
	AfterEach([this]()
	{
		TearDownWorlds();
	});

	DefineForCadenceMode(UE::Cadence::Tests::ECadenceMode::Off, [this]()
	{
		It("does not stamp the server frame without Cadence", [this]()
		{
			Fixture.Tick(30);
			ENTITY_TEST_EQUAL(TEXT("No server frame stamp on the entity without Cadence"), ReadServerFrameStamp(ServerEntity), int32(INDEX_NONE));
		});
	});

	DefineForEachCadenceMode([this]()
	{
		It("stamps a tracked entity with the server frame when it starts replicating", [this]()
		{
			verse::replication_component* ServerReplication = ServerEntity->GetComponentByType<verse::replication_component>();
			ENTITY_TEST_NOT_NULL(TEXT("The server entity has a replication_component"), ServerReplication);

			const bool bServerTracked = Fixture.TickUntil([this]() { return IsTrackedOnServer(ServerEntity); }, MaxWaitTicks);
			ENTITY_TEST_TRUE(TEXT("The server state cache tracks the entity"), bServerTracked);

			UE::Net::EntityReplicationUtil::StopReplicatingEntity(ServerEntity, ServerReplication, UE::Net::EStopReplicatingReason::RemovedFromWorld);
			Fixture.Tick();
			ENTITY_TEST_EQUAL(TEXT("The entity stopped replicating"), ReadServerFrameStamp(ServerEntity), int32(INDEX_NONE));

			ENTITY_TEST_TRUE(TEXT("The entity started replicating again"), UE::Net::EntityReplicationUtil::StartReplicatingEntity(ServerEntity, ServerReplication));
			ENTITY_TEST_LARGER_THAN(TEXT("Starting replication stamped the entity without a transform write"), ReadServerFrameStamp(ServerEntity), 0);
		});

		It("stamps an untracked entity's transform with the server frame", [this]()
		{
			verse::entity* UntrackedEntity = CreateUntrackedServerEntity(FVector(0.0, 0.0, 200.0));
			ENTITY_TEST_NOT_NULL(TEXT("The untracked server entity exists"), UntrackedEntity);

			const bool bIsReplicating = Fixture.TickUntil([this, UntrackedEntity]() { return ReadServerFrameStamp(UntrackedEntity) != INDEX_NONE; }, MaxWaitTicks);
			ENTITY_TEST_TRUE(TEXT("The entity started replicating with a server frame stamp"), bIsReplicating);
			ENTITY_TEST_FALSE(TEXT("The server state cache does not track the entity"), IsTrackedOnServer(UntrackedEntity));
			ENTITY_TEST_LARGER_THAN(TEXT("Starting replication stamped the untracked entity"), ReadServerFrameStamp(UntrackedEntity), 0);

			const UCadenceSubsystem* ServerCadence = UCadenceSubsystem::GetActiveFor(Fixture.ServerContext.World);
			ENTITY_TEST_NOT_NULL(TEXT("Cadence is active on the server"), ServerCadence);

			SetServerLocation(UntrackedEntity, FVector(0.0, 0.0, 300.0));
			const int32 FrameAfterWrite = ReadServerFrameStamp(UntrackedEntity);
			ENTITY_TEST_EQUAL(TEXT("A transform write stamps the server's current replicated state frame"), FrameAfterWrite, ServerCadence->GetReplicatedStateFrame(nullptr));

			// Under Fixed Tick an engine frame may run no Cadence sub-tick, so wait for the frame itself to advance.
			const bool bFrameAdvanced = Fixture.TickUntil([ServerCadence, FrameAfterWrite]() { return ServerCadence->GetReplicatedStateFrame(nullptr) > FrameAfterWrite; }, MaxWaitTicks);
			ENTITY_TEST_TRUE(TEXT("The server's replicated state frame advanced"), bFrameAdvanced);
			SetServerLocation(UntrackedEntity, FVector(0.0, 0.0, 400.0));
			ENTITY_TEST_EQUAL(TEXT("A later transform write stamps the later frame"), ReadServerFrameStamp(UntrackedEntity), ServerCadence->GetReplicatedStateFrame(nullptr));
			ENTITY_TEST_LARGER_THAN(TEXT("The later stamp is past the earlier one"), ReadServerFrameStamp(UntrackedEntity), FrameAfterWrite);
		});
	});
}

} // namespace CadenceSceneGraphTests

#endif // WITH_AUTOMATION_WORKER
#endif // WITH_EDITOR
