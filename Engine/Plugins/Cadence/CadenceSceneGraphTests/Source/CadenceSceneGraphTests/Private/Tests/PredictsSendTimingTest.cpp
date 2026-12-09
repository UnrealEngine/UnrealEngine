// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PredictsTimeoutProbe.h"

#include "CadenceTestWorlds.h"
#include "Containers/AnsiString.h"
#include "Entity.h"
#include "EntityTestUtils.h"
#include "EntityVerseEngineSubsystem.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "IVersePredictsModule.h"
#include "Misc/AutomationTest.h"
#include "Misc/CString.h"
#include "ReplicationEntityComponent.h"
#include "SimulationEntity.h"
#include "Tests/EnsureScope.h"
#include "Tests/NetTestHelpers.h"
#include "TransformEntityComponent.h"
#include "Utils/ContentScopeRepository.h"
#include "VerseExecution.h"

#if WITH_EDITOR
#if WITH_AUTOMATION_WORKER

namespace CadenceSceneGraphTests
{

/** A <predicts> var the server changes while it has nothing else to send is taken by a replication pass in the tick it changes in. */
BEGIN_DEFINE_CADENCE_SPEC(FPredictsSendTimingTest, UE::Cadence::Tests::FWorldsSpecBase, "Cadence.SceneGraph.PredictsSendTiming", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	FSetupEntityNetTests SetupNetTests;

	/** One replicated probe entity: its heartbeat var changes on the server every frame while its heartbeat is on, its ServerOnly var only when a spec bumps it. */
	verse::entity* ServerEntity = nullptr;
	verse::predicts_timeout_probe* ServerProbe = nullptr;
	verse::predicts_timeout_probe* ClientProbe = nullptr;

	static constexpr int32 MaxSetupTicks = 300;
	static constexpr int32 MaxArrivalTicks = 120;
	/** Long enough for the heartbeat's last change to leave the server, so that no replication pass is queued. */
	static constexpr int32 QuietTicks = 30;

	virtual bool SetUpWorlds() override
	{
		ServerEntity = nullptr;
		ServerProbe = nullptr;
		ClientProbe = nullptr;

		SetupNetTests.SetReplicationSystem(EReplicationSystem::Iris);
		SetupNetTests.BeforeEach();
		if (!TestNotNull(TEXT("Verse.Predicts.Enabled cvar exists"), IConsoleManager::Get().FindConsoleVariable(TEXT("Verse.Predicts.Enabled"))))
		{
			return false;
		}
		Fixture.CVars.SetInt(TEXT("Verse.Predicts.Enabled"), 1);
		/** With a delay, the pass would not run in the tick the var changes in. */
		Fixture.CVars.SetString(TEXT("Verse.Predicts.ReplicationDelaySeconds"), TEXT("0"));

		UE::Cadence::Tests::FFixtureOptions Options = FixtureOptions();
		Options.OnWorldsCreated = [this](UE::Net::FTestWorlds& TestWorld) { SetupNetTests.OnTestWorldCreated(TestWorld); };
		if (!Fixture.SetUp(*this, Options))
		{
			return false;
		}

		{
			/** Predicts reads GWorld to tell server from client, and the probe is a server object. */
			UE::Cadence::Tests::FScopedGWorld ServerGWorld(Fixture.ServerContext.World);
			verse::simulation_entity* ServerSim = ASimulationEntity::GetSimulationEntity(Fixture.ServerContext.World, Fixture.ServerContext.World->PersistentLevel);
			if (!TestNotNull(TEXT("Fixture setup: server simulation entity"), ServerSim))
			{
				return false;
			}
			ServerEntity = FEntityAutomationAccess::CreateEntity(ServerSim);
			if (!TestNotNull(TEXT("Fixture setup: the probe entity"), ServerEntity))
			{
				return false;
			}
			/** Replicated, so the client owns the probe object a replicated <predicts> handler's Self resolves to. */
			UE::SceneGraphAPI::GetOrCreateTransientComponentByType<verse::replication_component>(ServerEntity);
			ServerEntity->CreateComponentNative<verse::transform_component>();
			ServerProbe = ServerEntity->CreateComponentNative<verse::predicts_timeout_probe>();
			if (!TestNotNull(TEXT("Fixture setup: the probe"), ServerProbe))
			{
				return false;
			}
		}
		SetHeartbeat(true);

		if (!TestTrue(FString::Printf(TEXT("Fixture setup: Cadence engaged on the server and the client within %d ticks"), MaxSetupTicks), Fixture.TickUntilEngaged(MaxSetupTicks)))
		{
			return false;
		}

		/** The entity must replicate, Predicts must deliver the handler and the client must have run it. */
		const bool bClientReady = Fixture.TickUntil([this]()
		{
			if (ClientProbe == nullptr)
			{
				verse::entity* ClientEntity = Cast<verse::entity>(Fixture.TestWorld->FindReplicatedObjectOnClient(ServerEntity, Fixture.ClientId));
				ClientProbe = ClientEntity != nullptr ? ClientEntity->GetComponentByType<verse::predicts_timeout_probe>() : nullptr;
			}
			return ClientProbe != nullptr && ReadHeartbeat(Fixture.ClientContext.World, ClientProbe) > 0;
		}, MaxSetupTicks);
		if (!TestTrue(FString::Printf(TEXT("Fixture setup: the client has the probe and runs its <predicts> handler within %d ticks"), MaxSetupTicks), bClientReady))
		{
			return false;
		}

		return true;
	}

	/** Runs Call under World's GWorld and simulation entity scope, the way a spec reaches a probe's native-callable. */
	void CallOn(UWorld* World, TFunctionRef<void()> Call)
	{
		UE::Cadence::Tests::FScopedGWorld ScopedGWorld(World);
		verse::simulation_entity* Sim = ASimulationEntity::GetSimulationEntity(World, World->PersistentLevel);
		UContentScopeRepository::FScopeGuard ScopeGuard(UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), Sim);
		Call();
	}

	void SetHeartbeat(bool bOn)
	{
		CallOn(Fixture.ServerContext.World, [this, bOn]() { ServerProbe->SetHeartbeatOn(verse::FExecutionContext::GetActiveContext(), bOn); });
	}

	int64 ReadHeartbeat(UWorld* World, verse::predicts_timeout_probe* Probe)
	{
		int64 Value = 0;
		CallOn(World, [Probe, &Value]() { Value = Probe->ReadHeartbeat(verse::FExecutionContext::GetActiveContext()).Get(0); });
		return Value;
	}

	int64 ReadServerOnly(UWorld* World, verse::predicts_timeout_probe* Probe)
	{
		int64 Value = 0;
		CallOn(World, [Probe, &Value]() { Value = Probe->ReadServerOnly(verse::FExecutionContext::GetActiveContext()).Get(0); });
		return Value;
	}

	/** Whether the server still has the probe's ServerOnly var to give to a replication pass. */
	bool IsServerOnlyDirty()
	{
		return VersePredicts().DebugServerIsObjectFieldDirty(ServerProbe, FAnsiString("ServerOnly"));
	}

	void TearDownWorlds()
	{
		/** Shutting the worlds down cancels the probe's subscription outside a server GWorld scope, which Predicts ensures on (see PredictsInputDispatchTest). */
		FEnsureScope IgnoreTeardownUnregisterEnsure([](const FEnsureHandlerArgs& Args)
		{
			return FCStringAnsi::Strstr(Args.Expression, "IsServerWorld(GWorld)") != nullptr;
		});
		ServerEntity = nullptr;
		ServerProbe = nullptr;
		ClientProbe = nullptr;
		Fixture.TearDown();
		/** Predicts keeps per-client state with no per-world cleanup, so drop it or the destroyed test worlds leak. */
		VersePredicts().ResetAllDataAndCallbacks();
		SetupNetTests.AfterEach();
	}

END_DEFINE_CADENCE_SPEC(FPredictsSendTimingTest)

void FPredictsSendTimingTest::Define()
{
	AfterEach([this]()
	{
		TearDownWorlds();
	});

	DefineForEachCadenceMode([this]()
	{
		It("a var the server changes after sending nothing is taken by a replication pass in the same tick, and reaches the client", [this]()
		{
			SetHeartbeat(false);
			Fixture.Tick(QuietTicks);

			CallOn(Fixture.ServerContext.World, [this]() { ServerProbe->BumpServerOnly(verse::FExecutionContext::GetActiveContext()); });
			const int64 ServerValue = ReadServerOnly(Fixture.ServerContext.World, ServerProbe);
			TestTrue(TEXT("the var is dirty on the server once it has changed"), IsServerOnlyDirty());

			Fixture.Tick(1);
			TestFalse(TEXT("the var is dirty on the server after the tick it changed in"), IsServerOnlyDirty());

			const bool bArrived = Fixture.TickUntil([this, ServerValue]() { return ReadServerOnly(Fixture.ClientContext.World, ClientProbe) == ServerValue; }, MaxArrivalTicks);
			TestTrue(FString::Printf(TEXT("the client holds the new value within %d ticks"), MaxArrivalTicks), bArrived);
		});
	});
}

} // namespace CadenceSceneGraphTests

#endif // WITH_AUTOMATION_WORKER
#endif // WITH_EDITOR
