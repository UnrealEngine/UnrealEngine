// Copyright Epic Games, Inc. All Rights Reserved.

#include "PredictsTimeoutProbe.h"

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

/** A change a client's <predicts> code makes that the server never makes is taken back to the last real state at the head once it goes unconfirmed, while another source shows the server still sends or the server's own reported frames show it ran on; state in sync is never touched. */
BEGIN_DEFINE_CADENCE_SPEC(FMispredictTimeoutTest, UE::Cadence::Tests::FWorldsSpecBase, "Cadence.SceneGraph.MispredictTimeout", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	FSetupEntityNetTests SetupNetTests;

	/** Three replicated probe entities: the clock keeps a heartbeat var changing on the server, the silent and the moving one change only on the client when told to. */
	verse::entity* ServerClockEntity = nullptr;
	verse::entity* ServerSilentEntity = nullptr;
	verse::entity* ServerMoverEntity = nullptr;
	verse::predicts_timeout_probe* ServerClock = nullptr;
	verse::predicts_timeout_probe* ServerSilent = nullptr;
	verse::predicts_timeout_probe* ServerMover = nullptr;
	verse::predicts_timeout_probe* ClientClock = nullptr;
	verse::predicts_timeout_probe* ClientSilent = nullptr;
	verse::predicts_timeout_probe* ClientMover = nullptr;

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
		Fixture.CVars.SetInt(TEXT("cadence.StateCache.MispredictTimeout.Enable"), 1);
		/** Fixed Tick keyframes every tracked entity's state to every client: a server that is meant to stay silent would speak. */
		Fixture.CVars.SetInt(TEXT("cadence.StateCache.EntityKeyframeFrames"), 0);
		/** CADENCE_TIMEOUT_DIAG in the environment: every arrival, misprediction-timeout correction and resim of every world in the log. */
		if (!FPlatformMisc::GetEnvironmentVariable(TEXT("CADENCE_TIMEOUT_DIAG")).IsEmpty())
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

	verse::entity* CreateProbeEntity(verse::simulation_entity* ServerSim, verse::predicts_timeout_probe*& OutProbe)
	{
		verse::entity* Entity = FEntityAutomationAccess::CreateEntity(ServerSim);
		if (Entity == nullptr)
		{
			return nullptr;
		}
		/** Replicated, so the client owns the probe object a replicated <predicts> handler's Self resolves to, and a transform the state cache tracks. */
		UE::SceneGraphAPI::GetOrCreateTransientComponentByType<verse::replication_component>(Entity);
		Entity->CreateComponentNative<verse::transform_component>();
		OutProbe = Entity->CreateComponentNative<verse::predicts_timeout_probe>();
		return Entity;
	}

	void FindClientProbes()
	{
		if (!Fixture.TestWorld.IsValid())
		{
			return;
		}
		auto Find = [this](verse::entity* ServerEntity) -> verse::predicts_timeout_probe*
		{
			verse::entity* ClientEntity = ServerEntity != nullptr ? Cast<verse::entity>(Fixture.TestWorld->FindReplicatedObjectOnClient(ServerEntity, Fixture.ClientId)) : nullptr;
			return ClientEntity != nullptr ? ClientEntity->GetComponentByType<verse::predicts_timeout_probe>() : nullptr;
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

	int64 ReadClientOnly(UWorld* World, verse::predicts_timeout_probe* Probe)
	{
		int64 Value = 0;
		CallOn(World, [Probe, &Value]() { Value = Probe->ReadClientOnly(verse::FExecutionContext::GetActiveContext()).Get(0); });
		return Value;
	}

	int64 ReadHeartbeat(UWorld* World, verse::predicts_timeout_probe* Probe)
	{
		int64 Value = 0;
		CallOn(World, [Probe, &Value]() { Value = Probe->ReadHeartbeat(verse::FExecutionContext::GetActiveContext()).Get(0); });
		return Value;
	}

	static double EntityX(const verse::predicts_timeout_probe* Probe)
	{
		const verse::transform_component* Transform = Probe != nullptr && Probe->GetEntity() != nullptr ? Probe->GetEntity()->GetComponentByType<verse::transform_component>() : nullptr;
		return Transform != nullptr ? Transform->GetGlobalFTransform().GetLocation().X : 0.0;
	}

	static double EntityZ(const verse::predicts_timeout_probe* Probe)
	{
		const verse::transform_component* Transform = Probe != nullptr && Probe->GetEntity() != nullptr ? Probe->GetEntity()->GetComponentByType<verse::transform_component>() : nullptr;
		return Transform != nullptr ? Transform->GetGlobalFTransform().GetLocation().Z : 0.0;
	}

	int32 NumTimeoutCorrectionsFor(const UObject* Object) const
	{
		int32 Num = 0;
		for (const FCadenceCorrectionReport& Report : ClientCorrections)
		{
			Num += (Report.bTimeoutCorrected && (Object == nullptr || Report.Object == Object)) ? 1 : 0;
		}
		return Num;
	}

	/** The slot the first misprediction-timeout correction of Object landed at, Max when none did. */
	uint64 FirstTimeoutLandingFor(const UObject* Object) const
	{
		for (const FCadenceCorrectionReport& Report : ClientCorrections)
		{
			if (Report.bTimeoutCorrected && Report.Object == Object)
			{
				return Report.LocalFrame;
			}
		}
		return TNumericLimits<uint64>::Max();
	}
	/** The frames the landing resimulated, which re-run the client's handler: from the landing to the head the correction was judged at. */
	static uint64 ResimulatedFrames(uint64 CorrectionHead, uint64 Landing)
	{
		return (CorrectionHead != TNumericLimits<uint64>::Max() && Landing != TNumericLimits<uint64>::Max() && CorrectionHead > Landing) ? CorrectionHead - Landing : 0;
	}
	uint64 ClientFrame() const
	{
		return UCadenceSubsystem::GetCadenceFrameNumber(Fixture.ClientContext.World);
	}
	FString DescribeCorrections() const
	{
		FString Text;
		for (const FCadenceCorrectionReport& Report : ClientCorrections)
		{
			Text += FString::Printf(TEXT(" [lf=%llu %s %s%s pos=%.1f]"), (unsigned long long)Report.LocalFrame, *GetNameSafe(Report.Object), Report.bOpaque ? TEXT("opaque") : TEXT("summary"), Report.bTimeoutCorrected ? TEXT(" timed out") : TEXT(""), Report.PosErrCm);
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

END_DEFINE_CADENCE_SPEC(FMispredictTimeoutTest)

void FMispredictTimeoutTest::Define()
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
			TestEqual(FString::Printf(TEXT("no misprediction-timeout correction in 120 frames of silence that agrees with the server:%s"), *DescribeCorrections()), NumTimeoutCorrectionsFor(nullptr), 0);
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

			/** The correction restores the var and the client's runs bump it again, one per frame the landing resimulated and the next, so the restore shows as the value falling back under what it had climbed to. */
			int64 Lowest = ReadClientOnly(Fixture.ClientContext.World, ClientSilent);
			int64 Highest = Lowest;
			uint64 CorrectionHead = TNumericLimits<uint64>::Max();
			const bool bCorrected = Fixture.TickUntil([this, &Lowest, &Highest, &CorrectionHead]()
			{
				const int64 Value = ReadClientOnly(Fixture.ClientContext.World, ClientSilent);
				Highest = FMath::Max(Highest, Value);
				Lowest = NumTimeoutCorrectionsFor(ClientSilent) > 0 ? FMath::Min(Lowest, Value) : Value;
				if (CorrectionHead == TNumericLimits<uint64>::Max() && NumTimeoutCorrectionsFor(ClientSilent) > 0)
				{
					CorrectionHead = ClientFrame();
				}
				return NumTimeoutCorrectionsFor(ClientSilent) > 0;
			}, MaxCorrectionTicks);
			TestTrue(FString::Printf(TEXT("the silent probe's var was corrected by the misprediction timeout within %d frames:%s"), MaxCorrectionTicks, *DescribeCorrections()), bCorrected);
			Fixture.Tick(2);
			Lowest = FMath::Min(Lowest, ReadClientOnly(Fixture.ClientContext.World, ClientSilent));
			const uint64 Resimulated = ResimulatedFrames(CorrectionHead, FirstTimeoutLandingFor(ClientSilent));
			const int64 BumpsAllowed = static_cast<int64>(Resimulated) + 1;
			TestTrue(FString::Printf(TEXT("the var had climbed to %lld before the correction and fell back to %lld, the server's 0 plus a bump per frame the landing resimulated and the next (%lld at most)"), (long long)Highest, (long long)Lowest, (long long)BumpsAllowed), Highest >= 3 && Lowest <= BumpsAllowed && Lowest < Highest);
			TestEqual(FString::Printf(TEXT("the clock, whose payloads keep arriving, was never timed out:%s"), *DescribeCorrections()), NumTimeoutCorrectionsFor(ClientClock), 0);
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
			/** Slots the client holds a received (not timed out) summary of the clock's transform in: the arrivals that date the mover's silence. */
			TSet<uint64> ClockSummaryFrames;
			Fixture.TickUntil([this, ClientStateCache, ClientClockTransform, &ClockSummaryFrames]()
			{
				const uint64 Head = UCadenceSubsystem::GetCadenceFrameNumber(Fixture.ClientContext.World);
				for (uint64 Frame = (Head > 40) ? Head - 40 : 0; Frame <= Head; ++Frame)
				{
					FCadenceAuthoritativeSlot Slot;
					if (ClientStateCache != nullptr && ClientStateCache->ReadAuthoritativeSlot(ClientClockTransform, Frame, Slot) && Slot.bSummaryAuthoritative && !Slot.bTimeoutCorrected)
					{
						ClockSummaryFrames.Add(Frame);
					}
				}
				return false;
			}, 30);
			AddInfo(FString::Printf(TEXT("TIMEOUT|clock|server Z %.1f -> %.1f, client Z %.1f -> %.1f over 30 frames, received summaries in %d slots"), ServerClockZBefore, EntityZ(ServerClock), ClientClockZBefore, EntityZ(ClientClock), ClockSummaryFrames.Num()));
			TestTrue(TEXT("the clock's entity moves on the server"), EntityZ(ServerClock) > ServerClockZBefore + 5.0);
			TestTrue(TEXT("the client tracks the clock's transform"), ClientStateCache != nullptr && ClientStateCache->IsTracked(ClientClockTransform));
			TestTrue(TEXT("the client receives the clock's transform as stamped states"), ClockSummaryFrames.Num() > 0);
			ClientCorrections.Reset();
			CallOn(Fixture.ServerContext.World, [this]() { ServerMover->SetMoveOnClient(verse::FExecutionContext::GetActiveContext(), true); });
			FString Trajectory;
			const uint64 MoveStartFrame = ClientFrame();
			const bool bMoved = Fixture.TickUntil([this, ServerX, &Trajectory]()
			{
				Trajectory += FString::Printf(TEXT(" %.0f"), EntityX(ClientMover) - ServerX);
				return EntityX(ClientMover) - ServerX > 30.0;
			}, 120);
			AddInfo(FString::Printf(TEXT("TIMEOUT|mover|client X minus server X per frame until it moved 30 cm:%s"), *Trajectory));
			if (!TestTrue(TEXT("the client's handler moved the entity the server never moves within 120 frames"), bMoved))
			{
				return;
			}
			const double DriftPerFrame = (EntityX(ClientMover) - ServerX) / static_cast<double>(FMath::Max<uint64>(ClientFrame() - MoveStartFrame, 1));
			ClientCorrections.Reset();

			/** The nearest the entity comes back, counted from the first misprediction-timeout correction on: the samples before it only drift away. */
			double Nearest = TNumericLimits<double>::Max();
			uint64 CorrectionHead = TNumericLimits<uint64>::Max();
			Trajectory.Reset();
			const bool bCorrected = Fixture.TickUntil([this, ServerX, ClientTransform, &Nearest, &Trajectory, &CorrectionHead]()
			{
				if (Trajectory.Len() < 400)
				{
					Trajectory += FString::Printf(TEXT(" %.0f"), EntityX(ClientMover) - ServerX);
				}
				if (NumTimeoutCorrectionsFor(ClientTransform) > 0)
				{
					if (CorrectionHead == TNumericLimits<uint64>::Max())
					{
						CorrectionHead = ClientFrame();
					}
					Nearest = FMath::Min(Nearest, FMath::Abs(EntityX(ClientMover) - ServerX));
				}
				return NumTimeoutCorrectionsFor(ClientTransform) > 0;
			}, MaxCorrectionTicks);
			AddInfo(FString::Printf(TEXT("TIMEOUT|mover|client X minus server X per frame afterwards:%s"), *Trajectory));
			TestTrue(FString::Printf(TEXT("the mover's transform was corrected by the misprediction timeout within %d frames:%s"), MaxCorrectionTicks, *DescribeCorrections()), bCorrected);
			Fixture.Tick(2);
			Nearest = FMath::Min(Nearest, FMath::Abs(EntityX(ClientMover) - ServerX));
			/** The landing resims the frames from the newest capture the server is known past, and the client's handler moves the entity again over them. */
			const uint64 Resimulated = ResimulatedFrames(CorrectionHead, FirstTimeoutLandingFor(ClientTransform));
			const double Allowed = 12.0 + DriftPerFrame * static_cast<double>(Resimulated + 1);
			TestTrue(FString::Printf(TEXT("the entity went back to within %.1f cm of the server's position at least once (nearest %.1f cm; %.1f cm per frame over the frames the landing resimulated, plus 12)"), Allowed, Nearest, DriftPerFrame), Nearest < Allowed);
			TestTrue(FString::Printf(TEXT("the server's copy never moved (%.1f -> %.1f)"), ServerX, EntityX(ServerMover)), FMath::IsNearlyEqual(EntityX(ServerMover), ServerX, 0.01));
		});

		auto RunSilentVar = [this](bool bResim)
		{
			Fixture.CVars.SetInt(TEXT("cadence.StateCache.MispredictTimeout.Resim"), bResim ? 1 : 0);
			/** The clock falls silent too, so no payload dates the silence: the server's own frames, heard through its manager's progress, the input heartbeat and the tick offset ack, have to. */
			CallOn(Fixture.ServerContext.World, [this]() { ServerClock->SetHeartbeatOn(verse::FExecutionContext::GetActiveContext(), false); });
			Fixture.Tick(30);
			const int64 ClockBefore = ReadHeartbeat(Fixture.ClientContext.World, ClientClock);
			CallOn(Fixture.ServerContext.World, [this]() { ServerSilent->SetBumpOnClient(verse::FExecutionContext::GetActiveContext(), true); });
			const bool bBumped = Fixture.TickUntil([this]() { return ReadClientOnly(Fixture.ClientContext.World, ClientSilent) > 0; }, 120);
			if (!TestTrue(TEXT("the client's handler bumped the var the server never changes within 120 frames"), bBumped))
			{
				return;
			}
			const UCadenceSubsystem* ClientDriver = Fixture.ClientContext.World->GetSubsystem<UCadenceSubsystem>();
			const uint64 ResimFramesBefore = ClientDriver ? ClientDriver->GetDriverStats().TotalGTReplayFrames : 0;
			ClientCorrections.Reset();

			/** The restore shows as the value falling back under what it had climbed to, as above. */
			int64 Lowest = ReadClientOnly(Fixture.ClientContext.World, ClientSilent);
			int64 Highest = Lowest;
			uint64 CorrectionHead = TNumericLimits<uint64>::Max();
			const bool bCorrected = Fixture.TickUntil([this, &Lowest, &Highest, &CorrectionHead]()
			{
				const int64 Value = ReadClientOnly(Fixture.ClientContext.World, ClientSilent);
				Highest = FMath::Max(Highest, Value);
				Lowest = NumTimeoutCorrectionsFor(ClientSilent) > 0 ? FMath::Min(Lowest, Value) : Value;
				if (CorrectionHead == TNumericLimits<uint64>::Max() && NumTimeoutCorrectionsFor(ClientSilent) > 0)
				{
					CorrectionHead = ClientFrame();
				}
				return NumTimeoutCorrectionsFor(ClientSilent) > 0;
			}, MaxCorrectionTicks);
			TestTrue(FString::Printf(TEXT("the silent probe's var was corrected by the misprediction timeout within %d frames with no payload arriving for anything:%s"), MaxCorrectionTicks, *DescribeCorrections()), bCorrected);
			Fixture.Tick(2);
			Lowest = FMath::Min(Lowest, ReadClientOnly(Fixture.ClientContext.World, ClientSilent));
			/** The resim from the landing re-runs a bump per frame after it and the next; the stomp at the head falls back to the server's 0 plus the next bump at most. */
			const uint64 Resimulated = ResimulatedFrames(CorrectionHead, FirstTimeoutLandingFor(ClientSilent));
			const int64 BumpsAllowed = static_cast<int64>(Resimulated) + 1;
			TestTrue(FString::Printf(TEXT("the var had climbed to %lld before the correction and fell back to %lld, the server's 0 plus a bump per frame the landing resimulated and the next (%lld at most)"), (long long)Highest, (long long)Lowest, (long long)BumpsAllowed), Highest >= 3 && Lowest <= BumpsAllowed && Lowest < Highest);
			TestEqual(TEXT("the clock stayed silent"), ReadHeartbeat(Fixture.ClientContext.World, ClientClock), ClockBefore);
			TestEqual(TEXT("the server's copy of the var never changed"), ReadClientOnly(Fixture.ServerContext.World, ServerSilent), (int64)0);
			const uint64 ReplayFrames = ClientDriver ? ClientDriver->GetDriverStats().TotalGTReplayFrames : 0;
			if (bResim)
			{
				TestTrue(FString::Printf(TEXT("the misprediction-timeout correction resimulated from the newest capture the server is known past (%llu frame(s) resimulated)"), static_cast<unsigned long long>(ReplayFrames - ResimFramesBefore)), ReplayFrames > ResimFramesBefore);
				TestTrue(FString::Printf(TEXT("the misprediction-timeout correction landed below the head it was judged at (%llu frame(s))"), static_cast<unsigned long long>(Resimulated)), Resimulated > 0);
			}
			else
			{
				TestTrue(FString::Printf(TEXT("the misprediction-timeout correction stood at the head with no resim (%llu frame(s) resimulated)"), static_cast<unsigned long long>(ReplayFrames - ResimFramesBefore)), ReplayFrames == ResimFramesBefore);
			}
			{
				/** The heard clock must trail the server, never lead it: a stamp mistaken for a step or a step not yet run would both show here. */
				const UCadenceSubsystem* ServerCadence = Fixture.ServerContext.World->GetSubsystem<UCadenceSubsystem>();
				const UCadenceSubsystem* ClientCadence = Fixture.ClientContext.World->GetSubsystem<UCadenceSubsystem>();
				uint64 ServerProgress = ServerCadence ? ServerCadence->GetCadenceFrameNumber() : 0;
				if (ServerCadence != nullptr && UCadenceSubsystem::IsVariableFrame(Fixture.ServerContext.World))
				{
					int64 Step = 0;
					double Fraction = 0.0;
					UCadenceSubsystem::DecodeStamp(static_cast<int64>(ServerCadence->GetPhysicsStateFrame()), Step, Fraction);
					ServerProgress = static_cast<uint64>(FMath::Max<int64>(Step, 0));
				}
				const uint64 Heard = ClientCadence ? ClientCadence->GetNewestServerFrameHeard() : TNumericLimits<uint64>::Max();
				TestTrue(FString::Printf(TEXT("the client's heard server frame (%llu) trails the server's progress (%llu) by less than 90 frames"), static_cast<unsigned long long>(Heard), static_cast<unsigned long long>(ServerProgress)), Heard != TNumericLimits<uint64>::Max() && Heard <= ServerProgress && Heard + 90 >= ServerProgress);
			}
		};
		It("a var only the client changes is corrected while the server sends nothing at all", [this, RunSilentVar]()
		{
			RunSilentVar(/*bResim*/ true);
		});
		It("a var only the client changes is corrected while the server sends nothing at all and no input reaches the proxies", [this, RunSilentVar]()
		{
			/** No input heartbeat either, and the variable frame has no dilation ack: the manager's replicated progress is all that dates the silence. */
			Fixture.CVars.SetInt(TEXT("cadence.Input.ReplicateToSimProxies"), 0);
			RunSilentVar(/*bResim*/ true);
		});
		It("a var only the client changes is corrected at the head with no resim under cadence.StateCache.MispredictTimeout.Resim 0", [this, RunSilentVar]()
		{
			RunSilentVar(/*bResim*/ false);
		});

		It("a move only the client makes is corrected while the server sends nothing at all", [this]()
		{
			CallOn(Fixture.ServerContext.World, [this]() { ServerClock->SetHeartbeatOn(verse::FExecutionContext::GetActiveContext(), false); });
			Fixture.Tick(30);
			const double ServerX = EntityX(ServerMover);
			const double ServerClockZ = EntityZ(ServerClock);
			const UObject* ClientTransform = ClientMover->GetEntity()->GetComponentByType<verse::transform_component>();
			const UCadenceSubsystem* ClientDriver = Fixture.ClientContext.World->GetSubsystem<UCadenceSubsystem>();
			ClientCorrections.Reset();
			CallOn(Fixture.ServerContext.World, [this]() { ServerMover->SetMoveOnClient(verse::FExecutionContext::GetActiveContext(), true); });
			const uint64 MoveStartFrame = ClientFrame();
			const bool bMoved = Fixture.TickUntil([this, ServerX]() { return EntityX(ClientMover) - ServerX > 30.0; }, 120);
			if (!TestTrue(TEXT("the client's handler moved the entity the server never moves within 120 frames"), bMoved))
			{
				return;
			}
			const double DriftPerFrame = (EntityX(ClientMover) - ServerX) / static_cast<double>(FMath::Max<uint64>(ClientFrame() - MoveStartFrame, 1));
			/** Sampled once the move is under way, so only the correction's resim counts. */
			const uint64 ResimFramesBefore = ClientDriver ? ClientDriver->GetDriverStats().TotalGTReplayFrames : 0;
			ClientCorrections.Reset();

			/** The nearest the entity comes back, counted from the first misprediction-timeout correction on: the samples before it only drift away. */
			double Nearest = TNumericLimits<double>::Max();
			uint64 CorrectionHead = TNumericLimits<uint64>::Max();
			const bool bCorrected = Fixture.TickUntil([this, ServerX, ClientTransform, &Nearest, &CorrectionHead]()
			{
				if (NumTimeoutCorrectionsFor(ClientTransform) > 0)
				{
					if (CorrectionHead == TNumericLimits<uint64>::Max())
					{
						CorrectionHead = ClientFrame();
					}
					Nearest = FMath::Min(Nearest, FMath::Abs(EntityX(ClientMover) - ServerX));
				}
				return NumTimeoutCorrectionsFor(ClientTransform) > 0;
			}, MaxCorrectionTicks);
			TestTrue(FString::Printf(TEXT("the mover's transform was corrected by the misprediction timeout within %d frames with no state arriving for anything:%s"), MaxCorrectionTicks, *DescribeCorrections()), bCorrected);
			Fixture.Tick(2);
			Nearest = FMath::Min(Nearest, FMath::Abs(EntityX(ClientMover) - ServerX));
			const uint64 Resimulated = ResimulatedFrames(CorrectionHead, FirstTimeoutLandingFor(ClientTransform));
			const double Allowed = 12.0 + DriftPerFrame * static_cast<double>(Resimulated + 1);
			TestTrue(FString::Printf(TEXT("the entity went back to within %.1f cm of the server's position at least once (nearest %.1f cm; %.1f cm per frame over the frames the landing resimulated, plus 12)"), Allowed, Nearest, DriftPerFrame), Nearest < Allowed);
			TestTrue(FString::Printf(TEXT("the server's copy never moved (%.1f -> %.1f)"), ServerX, EntityX(ServerMover)), FMath::IsNearlyEqual(EntityX(ServerMover), ServerX, 0.01));
			TestTrue(FString::Printf(TEXT("the clock's entity stayed still on the server (%.1f -> %.1f)"), ServerClockZ, EntityZ(ServerClock)), FMath::IsNearlyEqual(EntityZ(ServerClock), ServerClockZ, 0.01));
			const uint64 ReplayFrames = ClientDriver ? ClientDriver->GetDriverStats().TotalGTReplayFrames : 0;
			TestTrue(FString::Printf(TEXT("the misprediction-timeout correction resimulated from the newest capture the server is known past (%llu frame(s) resimulated)"), static_cast<unsigned long long>(ReplayFrames - ResimFramesBefore)), ReplayFrames > ResimFramesBefore);
			TestTrue(FString::Printf(TEXT("the misprediction-timeout correction landed below the head it was judged at (%llu frame(s))"), static_cast<unsigned long long>(Resimulated)), Resimulated > 0);
		});
	});
}

} // namespace CadenceSceneGraphTests

#endif // WITH_AUTOMATION_WORKER
#endif // WITH_EDITOR
