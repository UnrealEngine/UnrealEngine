// Copyright Epic Games, Inc. All Rights Reserved.

#include "PredictsAssumedProbe.h"

#include "Cadence/CadenceReports.h"
#include "Cadence/CadenceStateCacheSubsystem.h"
#include "Cadence/CadenceSubsystem.h"
#include "CadenceTestWorlds.h"
#include "Entity.h"
#include "EntityTestUtils.h"
#include "EntityVerseEngineSubsystem.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMisc.h"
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

/** A change a client's <predicts> code makes that the server never makes is taken back to the last real state at the head once it goes unconfirmed, while another source shows the server still sends; state in sync is never touched. */
BEGIN_DEFINE_CADENCE_SPEC(FAssumedCorrectionTest, UE::Cadence::Tests::FWorldsSpecBase, "Cadence.SceneGraph.AssumedCorrection", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	FSetupEntityNetTests SetupNetTests;

	/** Three replicated probe entities: the clock keeps a heartbeat var changing on the server, the silent and the moving one change only on the client when told to. */
	verse::entity* ServerClockEntity = nullptr;
	verse::entity* ServerSilentEntity = nullptr;
	verse::entity* ServerMoverEntity = nullptr;
	verse::predicts_assumed_probe* ServerClock = nullptr;
	verse::predicts_assumed_probe* ServerSilent = nullptr;
	verse::predicts_assumed_probe* ServerMover = nullptr;
	verse::predicts_assumed_probe* ClientClock = nullptr;
	verse::predicts_assumed_probe* ClientSilent = nullptr;
	verse::predicts_assumed_probe* ClientMover = nullptr;

	/** Every correction the client's state cache reported since the worlds were set up. */
	TArray<FCadenceCorrectionReport> ClientCorrections;
	FDelegateHandle CorrectionHandle;

	static constexpr int32 MaxSetupTicks = 300;
	/** Frames each side holds its packets back under Cadence. */
	static constexpr uint32 LagFrames = 4;
	/** How long the pass may take to judge a change unconfirmed: the source's lag and gap, the margin, and the clock's payload interval on top. */
	static constexpr int32 MaxCorrectionTicks = 150;

	virtual bool SetUpWorlds() override
	{
		Fixture.LagFrames = LagFrames;
		ServerClockEntity = nullptr;
		ServerSilentEntity = nullptr;
		ServerMoverEntity = nullptr;
		ServerClock = nullptr;
		ServerSilent = nullptr;
		ServerMover = nullptr;
		ClientClock = nullptr;
		ClientSilent = nullptr;
		ClientMover = nullptr;
		ClientCorrections.Reset();

		SetupNetTests.SetReplicationSystem(EReplicationSystem::Iris);
		SetupNetTests.BeforeEach();
		if (!TestNotNull(TEXT("Verse.Predicts.Enabled cvar exists"), IConsoleManager::Get().FindConsoleVariable(TEXT("Verse.Predicts.Enabled"))))
		{
			return false;
		}
		Fixture.CVars.SetInt(TEXT("Verse.Predicts.Enabled"), 1);
		Fixture.CVars.SetInt(TEXT("cadence.Debug.Reports"), 1);
		Fixture.CVars.SetInt(TEXT("cadence.StateCache.AssumeUnchanged"), 1);
		/** Fixed Tick keyframes every tracked entity's state to every client: a server that is meant to stay silent would speak. */
		Fixture.CVars.SetInt(TEXT("cadence.StateCache.EntityKeyframeFrames"), 0);
		/** CADENCE_ASSUMED_DIAG in the environment: every arrival, assumed correction and resim of every world in the log. */
		if (!FPlatformMisc::GetEnvironmentVariable(TEXT("CADENCE_ASSUMED_DIAG")).IsEmpty())
		{
			Fixture.CVars.SetInt(TEXT("cadence.StateCache.Debug.Log"), 1);
			Fixture.CVars.SetInt(TEXT("cadence.GTResim.Debug.Log"), 1);
		}

		UE::Cadence::Tests::FFixtureOptions Options = FixtureOptions();
		Options.OnWorldsCreated = [this](UE::Net::FTestWorlds& TestWorld) { SetupNetTests.OnTestWorldCreated(TestWorld); };
		if (!Fixture.SetUp(*this, Options))
		{
			return false;
		}

		{
			/** Predicts reads GWorld to tell server from client, and the probes are server objects. */
			UE::Cadence::Tests::FScopedGWorld ServerGWorld(Fixture.ServerContext.World);
			verse::simulation_entity* ServerSim = ASimulationEntity::GetSimulationEntity(Fixture.ServerContext.World, Fixture.ServerContext.World->PersistentLevel);
			if (!TestNotNull(TEXT("Fixture setup: server simulation entity"), ServerSim))
			{
				return false;
			}
			ServerClockEntity = CreateProbeEntity(ServerSim, ServerClock);
			ServerSilentEntity = CreateProbeEntity(ServerSim, ServerSilent);
			ServerMoverEntity = CreateProbeEntity(ServerSim, ServerMover);
			if (!TestTrue(TEXT("Fixture setup: the three probe entities"), ServerClock != nullptr && ServerSilent != nullptr && ServerMover != nullptr))
			{
				return false;
			}
		}
		/** The clock's heartbeat keeps real payloads arriving for one object: that is what dates the silence of the others. */
		CallOn(Fixture.ServerContext.World, [this]() { ServerClock->SetHeartbeatOn(verse::FExecutionContext::GetActiveContext(), true); });

		if (!TestTrue(FString::Printf(TEXT("Fixture setup: Cadence engaged on the server and the client within %d ticks"), MaxSetupTicks), Fixture.TickUntilEngaged(MaxSetupTicks)))
		{
			return false;
		}

		CorrectionHandle = UE::Cadence::Reports::OnCorrection().AddLambda([this](const FCadenceCorrectionReport& Report)
		{
			if (Fixture.ClientContext.World != nullptr && Report.World == Fixture.ClientContext.World)
			{
				ClientCorrections.Add(Report);
			}
		});

		/** Every entity must replicate, Predicts must deliver the handlers and the client must have run the clock's. */
		const bool bClientReady = Fixture.TickUntil([this]()
		{
			FindClientProbes();
			return ClientClock != nullptr && ClientSilent != nullptr && ClientMover != nullptr && ReadHeartbeat(Fixture.ClientContext.World, ClientClock) > 0;
		}, MaxSetupTicks);
		if (!TestTrue(FString::Printf(TEXT("Fixture setup: the client has the three probes and runs the clock's <predicts> handler within %d ticks"), MaxSetupTicks), bClientReady))
		{
			return false;
		}

		/** Past the first corrections after engaging, which reach back to the entities' first frames. */
		Fixture.Tick(60);
		/** Two real moves of the mover, the interval the judge needs before silence means anything, and the silent probe's first payload after tracking began: the real states a later silence is judged against. */
		CallOn(Fixture.ServerContext.World, [this]()
		{
			ServerMover->NudgeServer(verse::FExecutionContext::GetActiveContext());
			ServerSilent->SetHeartbeatOn(verse::FExecutionContext::GetActiveContext(), false);
		});
		Fixture.Tick(15);
		CallOn(Fixture.ServerContext.World, [this]() { ServerMover->NudgeServer(verse::FExecutionContext::GetActiveContext()); });
		Fixture.Tick(15);
		ClientCorrections.Reset();
		return true;
	}

	verse::entity* CreateProbeEntity(verse::simulation_entity* ServerSim, verse::predicts_assumed_probe*& OutProbe)
	{
		verse::entity* Entity = FEntityAutomationAccess::CreateEntity(ServerSim);
		if (Entity == nullptr)
		{
			return nullptr;
		}
		/** Replicated, so the client owns the probe object a replicated <predicts> handler's Self resolves to, and a transform the state cache tracks. */
		UE::SceneGraphAPI::GetOrCreateTransientComponentByType<verse::replication_component>(Entity);
		Entity->CreateComponentNative<verse::transform_component>();
		OutProbe = Entity->CreateComponentNative<verse::predicts_assumed_probe>();
		return Entity;
	}

	void FindClientProbes()
	{
		if (!Fixture.TestWorld.IsValid())
		{
			return;
		}
		auto Find = [this](verse::entity* ServerEntity) -> verse::predicts_assumed_probe*
		{
			verse::entity* ClientEntity = ServerEntity != nullptr ? Cast<verse::entity>(Fixture.TestWorld->FindReplicatedObjectOnClient(ServerEntity, Fixture.ClientId)) : nullptr;
			return ClientEntity != nullptr ? ClientEntity->GetComponentByType<verse::predicts_assumed_probe>() : nullptr;
		};
		if (ClientClock == nullptr)
		{
			ClientClock = Find(ServerClockEntity);
		}
		if (ClientSilent == nullptr)
		{
			ClientSilent = Find(ServerSilentEntity);
		}
		if (ClientMover == nullptr)
		{
			ClientMover = Find(ServerMoverEntity);
		}
	}

	/** Runs Call under World's GWorld and simulation entity scope, the way a spec reaches a probe's native-callable. */
	void CallOn(UWorld* World, TFunctionRef<void()> Call)
	{
		UE::Cadence::Tests::FScopedGWorld ScopedGWorld(World);
		verse::simulation_entity* Sim = ASimulationEntity::GetSimulationEntity(World, World->PersistentLevel);
		UContentScopeRepository::FScopeGuard ScopeGuard(UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), Sim);
		Call();
	}

	int64 ReadClientOnly(UWorld* World, verse::predicts_assumed_probe* Probe)
	{
		int64 Value = 0;
		CallOn(World, [Probe, &Value]() { Value = Probe->ReadClientOnly(verse::FExecutionContext::GetActiveContext()).Get(0); });
		return Value;
	}

	int64 ReadHeartbeat(UWorld* World, verse::predicts_assumed_probe* Probe)
	{
		int64 Value = 0;
		CallOn(World, [Probe, &Value]() { Value = Probe->ReadHeartbeat(verse::FExecutionContext::GetActiveContext()).Get(0); });
		return Value;
	}

	static double EntityX(const verse::predicts_assumed_probe* Probe)
	{
		const verse::transform_component* Transform = Probe != nullptr && Probe->GetEntity() != nullptr ? Probe->GetEntity()->GetComponentByType<verse::transform_component>() : nullptr;
		return Transform != nullptr ? Transform->GetGlobalFTransform().GetLocation().X : 0.0;
	}

	static double EntityZ(const verse::predicts_assumed_probe* Probe)
	{
		const verse::transform_component* Transform = Probe != nullptr && Probe->GetEntity() != nullptr ? Probe->GetEntity()->GetComponentByType<verse::transform_component>() : nullptr;
		return Transform != nullptr ? Transform->GetGlobalFTransform().GetLocation().Z : 0.0;
	}

	int32 NumAssumedFor(const UObject* Object) const
	{
		int32 Num = 0;
		for (const FCadenceCorrectionReport& Report : ClientCorrections)
		{
			Num += (Report.bAssumed && (Object == nullptr || Report.Object == Object)) ? 1 : 0;
		}
		return Num;
	}

	FString DescribeCorrections() const
	{
		FString Text;
		for (const FCadenceCorrectionReport& Report : ClientCorrections)
		{
			Text += FString::Printf(TEXT(" [lf=%llu %s %s%s pos=%.1f]"), (unsigned long long)Report.LocalFrame, *GetNameSafe(Report.Object), Report.bOpaque ? TEXT("opaque") : TEXT("summary"), Report.bAssumed ? TEXT(" assumed") : TEXT(""), Report.PosErrCm);
		}
		return Text;
	}

	void TearDownWorlds()
	{
		UE::Cadence::Reports::OnCorrection().Remove(CorrectionHandle);
		CorrectionHandle.Reset();
		/** Shutting the worlds down cancels the probes' subscriptions outside a server GWorld scope, which Predicts ensures on (see PredictsInputDispatchTest). */
		FEnsureScope IgnoreTeardownUnregisterEnsure([](const FEnsureHandlerArgs& Args)
		{
			return FCStringAnsi::Strstr(Args.Expression, "IsServerWorld(GWorld)") != nullptr;
		});
		ServerClockEntity = nullptr;
		ServerSilentEntity = nullptr;
		ServerMoverEntity = nullptr;
		ServerClock = nullptr;
		ServerSilent = nullptr;
		ServerMover = nullptr;
		ClientClock = nullptr;
		ClientSilent = nullptr;
		ClientMover = nullptr;
		Fixture.TearDown();
		/** Predicts keeps per-client state with no per-world cleanup, so drop it or the destroyed test worlds leak. */
		VersePredicts().ResetAllDataAndCallbacks();
		SetupNetTests.AfterEach();
	}

END_DEFINE_CADENCE_SPEC(FAssumedCorrectionTest)

void FAssumedCorrectionTest::Define()
{
	AfterEach([this]()
	{
		TearDownWorlds();
	});

	DefineForEachCadenceMode([this]()
	{
		It("state that stays in sync is never corrected", [this]()
		{
			Fixture.Tick(120);
			TestEqual(FString::Printf(TEXT("no assumed correction in 120 frames of silence that agrees with the server:%s"), *DescribeCorrections()), NumAssumedFor(nullptr), 0);
			TestTrue(TEXT("the clock's heartbeat kept arriving"), ReadHeartbeat(Fixture.ClientContext.World, ClientClock) > 0);
		});

		It("a var only the client changes is corrected once its change goes unconfirmed", [this]()
		{
			CallOn(Fixture.ServerContext.World, [this]() { ServerSilent->SetBumpOnClient(verse::FExecutionContext::GetActiveContext(), true); });
			const bool bBumped = Fixture.TickUntil([this]() { return ReadClientOnly(Fixture.ClientContext.World, ClientSilent) > 0; }, 120);
			if (!TestTrue(TEXT("the client's handler bumped the var the server never changes within 120 frames"), bBumped))
			{
				return;
			}
			ClientCorrections.Reset();

			/** The stomp restores the var; the next client run bumps it again, so the restore shows as the value dropping back. */
			int64 Lowest = ReadClientOnly(Fixture.ClientContext.World, ClientSilent);
			const bool bCorrected = Fixture.TickUntil([this, &Lowest]()
			{
				Lowest = FMath::Min(Lowest, ReadClientOnly(Fixture.ClientContext.World, ClientSilent));
				return NumAssumedFor(ClientSilent) > 0;
			}, MaxCorrectionTicks);
			TestTrue(FString::Printf(TEXT("the silent probe's var was corrected at the head as assumed within %d frames:%s"), MaxCorrectionTicks, *DescribeCorrections()), bCorrected);
			Fixture.Tick(2);
			Lowest = FMath::Min(Lowest, ReadClientOnly(Fixture.ClientContext.World, ClientSilent));
			TestTrue(FString::Printf(TEXT("the var went back to the server's 0 at least once (lowest seen %lld)"), (long long)Lowest), Lowest <= 1);
			TestEqual(FString::Printf(TEXT("the clock, whose payloads keep arriving, was never assumed:%s"), *DescribeCorrections()), NumAssumedFor(ClientClock), 0);
			TestEqual(TEXT("the server's copy of the var never changed"), ReadClientOnly(Fixture.ServerContext.World, ServerSilent), (int64)0);
		});

		It("a move only the client makes is corrected once its change goes unconfirmed", [this]()
		{
			const double ServerX = EntityX(ServerMover);
			const UObject* ClientTransform = ClientMover->GetEntity()->GetComponentByType<verse::transform_component>();
			const UCadenceStateCacheSubsystem* ClientStateCache = UCadenceStateCacheSubsystem::GetActiveFor(Fixture.ClientContext.World);
			TestTrue(TEXT("the client tracks the mover's transform"), ClientStateCache != nullptr && ClientStateCache->IsTracked(ClientTransform));
			/** The clock's transform must keep arriving: it is what dates the mover's silence. */
			const UObject* ClientClockTransform = ClientClock->GetEntity()->GetComponentByType<verse::transform_component>();
			const double ServerClockZBefore = EntityZ(ServerClock);
			const double ClientClockZBefore = EntityZ(ClientClock);
			/** Slots the client holds a received (not assumed) summary of the clock's transform in: the arrivals that date the mover's silence. */
			TSet<uint64> ClockSummaryFrames;
			Fixture.TickUntil([this, ClientStateCache, ClientClockTransform, &ClockSummaryFrames]()
			{
				const uint64 Head = UCadenceSubsystem::GetCadenceFrameNumber(Fixture.ClientContext.World);
				for (uint64 Frame = (Head > 40) ? Head - 40 : 0; Frame <= Head; ++Frame)
				{
					FCadenceAuthoritativeSlot Slot;
					if (ClientStateCache != nullptr && ClientStateCache->ReadAuthoritativeSlot(ClientClockTransform, Frame, Slot) && Slot.bSummaryAuthoritative && !Slot.bAssumed)
					{
						ClockSummaryFrames.Add(Frame);
					}
				}
				return false;
			}, 30);
			AddInfo(FString::Printf(TEXT("ASSUMED|clock|server Z %.1f -> %.1f, client Z %.1f -> %.1f over 30 frames, received summaries in %d slots"), ServerClockZBefore, EntityZ(ServerClock), ClientClockZBefore, EntityZ(ClientClock), ClockSummaryFrames.Num()));
			TestTrue(TEXT("the clock's entity moves on the server"), EntityZ(ServerClock) > ServerClockZBefore + 5.0);
			TestTrue(TEXT("the client tracks the clock's transform"), ClientStateCache != nullptr && ClientStateCache->IsTracked(ClientClockTransform));
			TestTrue(TEXT("the client receives the clock's transform as stamped states"), ClockSummaryFrames.Num() > 0);
			ClientCorrections.Reset();
			CallOn(Fixture.ServerContext.World, [this]() { ServerMover->SetMoveOnClient(verse::FExecutionContext::GetActiveContext(), true); });
			FString Trajectory;
			const bool bMoved = Fixture.TickUntil([this, ServerX, &Trajectory]()
			{
				Trajectory += FString::Printf(TEXT(" %.0f"), EntityX(ClientMover) - ServerX);
				return EntityX(ClientMover) - ServerX > 30.0;
			}, 120);
			AddInfo(FString::Printf(TEXT("ASSUMED|mover|client X minus server X per frame until it moved 30 cm:%s"), *Trajectory));
			if (!TestTrue(TEXT("the client's handler moved the entity the server never moves within 120 frames"), bMoved))
			{
				return;
			}
			ClientCorrections.Reset();

			double Nearest = FMath::Abs(EntityX(ClientMover) - ServerX);
			Trajectory.Reset();
			const bool bCorrected = Fixture.TickUntil([this, ServerX, ClientTransform, &Nearest, &Trajectory]()
			{
				Nearest = FMath::Min(Nearest, FMath::Abs(EntityX(ClientMover) - ServerX));
				if (Trajectory.Len() < 400)
				{
					Trajectory += FString::Printf(TEXT(" %.0f"), EntityX(ClientMover) - ServerX);
				}
				return NumAssumedFor(ClientTransform) > 0;
			}, MaxCorrectionTicks);
			AddInfo(FString::Printf(TEXT("ASSUMED|mover|client X minus server X per frame afterwards:%s"), *Trajectory));
			TestTrue(FString::Printf(TEXT("the mover's transform was corrected at the head as assumed within %d frames:%s"), MaxCorrectionTicks, *DescribeCorrections()), bCorrected);
			Fixture.Tick(2);
			Nearest = FMath::Min(Nearest, FMath::Abs(EntityX(ClientMover) - ServerX));
			TestTrue(FString::Printf(TEXT("the entity went back to within 12 cm of the server's position at least once (nearest %.1f cm)"), Nearest), Nearest < 12.0);
			TestTrue(FString::Printf(TEXT("the server's copy never moved (%.1f -> %.1f)"), ServerX, EntityX(ServerMover)), FMath::IsNearlyEqual(EntityX(ServerMover), ServerX, 0.01));
		});
	});
}

} // namespace CadenceSceneGraphTests

#endif // WITH_AUTOMATION_WORKER
#endif // WITH_EDITOR
