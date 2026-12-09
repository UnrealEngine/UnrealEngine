// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Cadence/CadenceStateCacheSubsystem.h"
#include "CadenceTestWorlds.h"
#include "Entity.h"
#include "EntityTestUtils.h"
#include "EntityVerseEngineSubsystem.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"
#include "Player/VersePlayer.h"
#include "PossessableComponent.h"
#include "PossessorComponent.h"
#include "ReplicationEntityComponent.h"
#include "SimulationEntity.h"
#include "Tests/NetTestHelpers.h"
#include "TransformEntityComponent.h"
#include "Utils/ContentScopeRepository.h"
#include "VerseVM/VVMExecutionContext.h"

#if WITH_EDITOR
#if WITH_AUTOMATION_WORKER

namespace CadenceSceneGraphTests
{

// The SceneGraph tracking provider offers an entity's transform to the state cache while a player possesses it,
// and stops once the possessable leaves the scene, on the server and on the client the entity replicates to.
BEGIN_DEFINE_CADENCE_SPEC(FPossessableTrackingTest, UE::Cadence::Tests::FWorldsSpecBase, "Cadence.SceneGraph.PossessableTracking", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	FSetupEntityNetTests SetupNetTests;

	static constexpr int32 MaxSetupTicks = 300;
	static constexpr int32 MaxTrackingTicks = 30;

	virtual bool SetUpWorlds() override
	{
		SetupNetTests.SetReplicationSystem(EReplicationSystem::Iris);
		SetupNetTests.BeforeEach();

		UE::Cadence::Tests::FFixtureOptions Options = FixtureOptions();
		Options.OnWorldsCreated = [this](UE::Net::FTestWorlds& TestWorld) { SetupNetTests.OnTestWorldCreated(TestWorld); };
		if (!Fixture.SetUp(*this, Options))
		{
			return false;
		}
		return TestTrue(FString::Printf(TEXT("Fixture setup: Cadence engaged on the server and the client within %d ticks"), MaxSetupTicks), Fixture.TickUntilEngaged(MaxSetupTicks));
	}

	void TearDownWorlds()
	{
		Fixture.TearDown();
		SetupNetTests.AfterEach();
	}

	UWorld* ServerWorld() const
	{
		return Fixture.ServerContext.World;
	}

	UWorld* ClientWorld() const
	{
		return Fixture.ClientContext.World;
	}

	verse::simulation_entity* ServerSim() const
	{
		return ASimulationEntity::GetSimulationEntity(ServerWorld(), ServerWorld()->PersistentLevel);
	}

	// A replicated entity with a transform under the server's simulation entity, with a possessable when bPossessable.
	verse::entity* CreateServerEntity(bool bPossessable)
	{
		UE::Cadence::Tests::FScopedGWorld ServerGWorld(ServerWorld());
		verse::entity* Entity = FEntityAutomationAccess::CreateEntity(ServerSim());
		if (Entity == nullptr)
		{
			return nullptr;
		}
		UE::SceneGraphAPI::GetOrCreateTransientComponentByType<verse::replication_component>(Entity);
		Entity->CreateComponentNative<verse::transform_component>();
		if (bPossessable)
		{
			Entity->CreateComponentNative<verse::possessable_component>();
		}
		return Entity;
	}

	// The server's player for the connected client.
	verse::player* ServerPlayer() const
	{
		for (FConstPlayerControllerIterator It = ServerWorld()->GetPlayerControllerIterator(); It; ++It)
		{
			if (verse::player* Player = verse::player::GetPlayerForController(ServerWorld(), It->Get()))
			{
				return Player;
			}
		}
		return nullptr;
	}

	// The client's player possesses Entity's possessable, on the server.
	bool Possess(verse::entity* Entity)
	{
		verse::player* Player = ServerPlayer();
		verse::possessable_component* Possessable = Entity ? Entity->GetComponentByType<verse::possessable_component>() : nullptr;
		if (!TestNotNull(TEXT("the server has a player for the client"), Player) || !TestNotNull(TEXT("the entity has a possessable"), Possessable))
		{
			return false;
		}

		UE::Cadence::Tests::FScopedGWorld ServerGWorld(ServerWorld());
		UContentScopeRepository::FScopeGuard ScopeGuard(UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), ServerSim());
		verse::possessor_component* Possessor = Player->GetOrCreateComponentByType<verse::possessor_component>();
		const TOptional<EVerseTrue> Possessed = FDecidesContext::Transact([Possessor, Possessable](FDecidesContext DecidesContext)
		{
			TIfNoRuntimeError<TOptional<EVerseTrue>> Result = Possessor->BeginPossess(verse::FExecutionContext::GetActiveContext(), DecidesContext, Possessable);
			return Result ? *Result : TOptional<EVerseTrue>{};
		});
		return TestTrue(TEXT("BeginPossess succeeds"), Possessed.IsSet());
	}

	static bool IsTrackedIn(UWorld* World, verse::entity* Entity)
	{
		const UCadenceStateCacheSubsystem* StateCache = World ? World->GetSubsystem<UCadenceStateCacheSubsystem>() : nullptr;
		const verse::transform_component* Transform = Entity ? Entity->GetComponentByType<verse::transform_component>() : nullptr;
		return StateCache != nullptr && Transform != nullptr && StateCache->IsTracked(Transform);
	}

	bool TickUntilServerTracks(verse::entity* Entity, bool bTracked)
	{
		return Fixture.TickUntil([this, Entity, bTracked]() { return IsTrackedIn(ServerWorld(), Entity) == bTracked; }, MaxTrackingTicks);
	}

END_DEFINE_CADENCE_SPEC(FPossessableTrackingTest)

void FPossessableTrackingTest::Define()
{
	AfterEach([this]()
	{
		TearDownWorlds();
	});

	DefineForEachCadenceMode([this]()
	{
		It("a possessed entity is tracked on the server", [this]()
		{
			verse::entity* Entity = CreateServerEntity(true);
			if (!TestNotNull(TEXT("entity"), Entity) || !Possess(Entity))
			{
				return;
			}
			TestTrue(FString::Printf(TEXT("the server tracks the possessed entity's transform within %d ticks"), MaxTrackingTicks), TickUntilServerTracks(Entity, true));
		});

		It("an unpossessed possessable is tracked once possessed", [this]()
		{
			verse::entity* Entity = CreateServerEntity(true);
			if (!TestNotNull(TEXT("entity"), Entity))
			{
				return;
			}
			Fixture.Tick(MaxTrackingTicks);
			if (!TestFalse(TEXT("the server does not track an unpossessed entity"), IsTrackedIn(ServerWorld(), Entity)) || !Possess(Entity))
			{
				return;
			}
			TestTrue(FString::Printf(TEXT("the server tracks the entity within %d ticks of its possession"), MaxTrackingTicks), TickUntilServerTracks(Entity, true));
		});

		It("a possessable added to an entity already in the scene is tracked", [this]()
		{
			verse::entity* Entity = CreateServerEntity(false);
			if (!TestNotNull(TEXT("entity"), Entity))
			{
				return;
			}
			Fixture.Tick(MaxTrackingTicks);
			{
				UE::Cadence::Tests::FScopedGWorld ServerGWorld(ServerWorld());
				if (!TestNotNull(TEXT("possessable added at runtime"), Entity->CreateComponentNative<verse::possessable_component>()))
				{
					return;
				}
			}
			if (!Possess(Entity))
			{
				return;
			}
			TestTrue(FString::Printf(TEXT("the server tracks the entity within %d ticks of the possessable's addition"), MaxTrackingTicks), TickUntilServerTracks(Entity, true));
		});

		It("an entity removed from the scene stops being tracked", [this]()
		{
			verse::entity* Entity = CreateServerEntity(true);
			if (!TestNotNull(TEXT("entity"), Entity) || !Possess(Entity) || !TestTrue(TEXT("the server tracks the possessed entity"), TickUntilServerTracks(Entity, true)))
			{
				return;
			}
			const TWeakObjectPtr<verse::transform_component> Transform = Entity->GetComponentByType<verse::transform_component>();
			{
				UE::Cadence::Tests::FScopedGWorld ServerGWorld(ServerWorld());
				FEntityAutomationAccess::RemoveEntity(ServerSim(), Entity);
			}
			const UCadenceStateCacheSubsystem* StateCache = ServerWorld()->GetSubsystem<UCadenceStateCacheSubsystem>();
			const bool bUntracked = Fixture.TickUntil([StateCache, Transform]() { return !Transform.IsValid() || !StateCache->IsTracked(Transform.Get()); }, MaxTrackingTicks);
			TestTrue(FString::Printf(TEXT("the server stops tracking the removed entity within %d ticks"), MaxTrackingTicks), bUntracked);
		});

		It("a possessable removed from its entity stops the tracking", [this]()
		{
			verse::entity* Entity = CreateServerEntity(true);
			if (!TestNotNull(TEXT("entity"), Entity) || !Possess(Entity) || !TestTrue(TEXT("the server tracks the possessed entity"), TickUntilServerTracks(Entity, true)))
			{
				return;
			}
			{
				UE::Cadence::Tests::FScopedGWorld ServerGWorld(ServerWorld());
				Entity->GetComponentByType<verse::possessable_component>()->RemoveFromEntity();
			}
			TestTrue(FString::Printf(TEXT("the server stops tracking the entity within %d ticks of its possessable's removal"), MaxTrackingTicks), TickUntilServerTracks(Entity, false));
		});

		It("the client tracks its own copy of the possessed entity, never the server's", [this]()
		{
			verse::entity* ServerEntity = CreateServerEntity(true);
			if (!TestNotNull(TEXT("entity"), ServerEntity) || !Possess(ServerEntity))
			{
				return;
			}
			verse::entity* ClientEntity = nullptr;
			const bool bClientTracks = Fixture.TickUntil([this, ServerEntity, &ClientEntity]()
			{
				ClientEntity = Cast<verse::entity>(Fixture.TestWorld->FindReplicatedObjectOnClient(ServerEntity, Fixture.ClientId));
				return ClientEntity != nullptr && IsTrackedIn(ClientWorld(), ClientEntity);
			}, MaxSetupTicks);
			if (!TestTrue(FString::Printf(TEXT("the client tracks its replicated copy of the possessed entity within %d ticks"), MaxSetupTicks), bClientTracks))
			{
				return;
			}
			TestFalse(TEXT("the client's cache does not track the server world's transform"), IsTrackedIn(ClientWorld(), ServerEntity));
			TestFalse(TEXT("the server's cache does not track the client world's transform"), IsTrackedIn(ServerWorld(), ClientEntity));
		});

		// No user code runs on a client, so nothing ends the possession there: only the scene notification stops the tracking.
		It("a possessable removed on the server stops the client tracking", [this]()
		{
			verse::entity* ServerEntity = CreateServerEntity(true);
			if (!TestNotNull(TEXT("entity"), ServerEntity) || !Possess(ServerEntity))
			{
				return;
			}
			verse::entity* ClientEntity = nullptr;
			const bool bClientTracks = Fixture.TickUntil([this, ServerEntity, &ClientEntity]()
			{
				ClientEntity = Cast<verse::entity>(Fixture.TestWorld->FindReplicatedObjectOnClient(ServerEntity, Fixture.ClientId));
				return ClientEntity != nullptr && IsTrackedIn(ClientWorld(), ClientEntity);
			}, MaxSetupTicks);
			if (!TestTrue(FString::Printf(TEXT("the client tracks its replicated copy of the possessed entity within %d ticks"), MaxSetupTicks), bClientTracks))
			{
				return;
			}
			{
				UE::Cadence::Tests::FScopedGWorld ServerGWorld(ServerWorld());
				ServerEntity->GetComponentByType<verse::possessable_component>()->RemoveFromEntity();
			}
			const bool bUntracked = Fixture.TickUntil([this, ClientEntity]() { return !IsTrackedIn(ClientWorld(), ClientEntity); }, MaxSetupTicks);
			TestTrue(FString::Printf(TEXT("the client stops tracking its copy within %d ticks of the possessable's removal on the server"), MaxSetupTicks), bUntracked);
		});
	});
}

} // namespace CadenceSceneGraphTests

#endif // WITH_AUTOMATION_WORKER
#endif // WITH_EDITOR
