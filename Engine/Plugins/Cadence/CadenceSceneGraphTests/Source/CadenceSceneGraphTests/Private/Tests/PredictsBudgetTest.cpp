// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
// Cadence.SceneGraph.PredictsBudget: against the real predicts circuit breaker, a <predicts> handler of a known cost that every resim step
// re-runs stays inside the per-tick budget with the budget-driven resim on, and never fills the breaker's bucket even when crossing the per-tick budget.

#include "PredictsTimeoutProbe.h"

#include "Cadence/CadenceSubsystem.h"
#include "CadenceTestWorlds.h"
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
#include "VersePredictsContext.h"

#if WITH_EDITOR
#if WITH_AUTOMATION_WORKER

namespace CadenceSceneGraphTests
{

/** One replicated probe whose heartbeat moves its entity every frame on both sides, so a server state arrives and resims every frame, and whose handler burns a set cost per client run: what a resim charges the breaker's per-tick budget is known. */
BEGIN_DEFINE_CADENCE_SPEC(FPredictsBudgetTest, UE::Cadence::Tests::FWorldsSpecBase, "Cadence.SceneGraph.PredictsBudget", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	FSetupEntityNetTests SetupNetTests;
	verse::entity* ServerEntity = nullptr;
	verse::predicts_timeout_probe* ServerProbe = nullptr;
	verse::predicts_timeout_probe* ClientProbe = nullptr;

	static constexpr int32 MaxSetupTicks = 300;
	/** The lag the server's states arrive with: the depth every frame's resim re-runs the handler over. */
	static constexpr uint32 LagFrames = 6;
	/** The handler's cost per client run (about 0.85 ms with the call's own overhead), the per-tick budget and the reserve Cadence keeps from it: a forward run, the partial step, the head step and one group fit the budget with the reserve to spare; a forward run and a step per lagged frame do not. */
	static constexpr int64 BurnMicroseconds = 500;
	static constexpr float BudgetSeconds = 0.005f;
	static constexpr float ReserveMs = 0.6f;
	/** A budget the resim cannot fit even folded into one group: the forward run and the partial step leave less than a step, so the head step itself crosses it. */
	static constexpr float TightBudgetSeconds = 0.002f;
	static constexpr int32 JudgedTicks = 90;

	/** What JudgedTicks frames showed: the breaker's highest bucket level and spend, whether it tripped, and the driver's counters over them. */
	struct FJudged
	{
		double HighestLevel = 0.0;
		double HighestSpentMs = 0.0;
		bool bTripped = false;
		/** The judged tick the breaker was first seen tripped on, JudgedTicks when it never was. */
		int32 TripTick = JudgedTicks;
		uint64 Resims = 0;
		uint64 ResimFrames = 0;
		/** Frames folded into another's step, for whatever reason, and those of them folded for a budget. */
		uint64 Coalesced = 0;
		uint64 CoalescedByBudget = 0;
		uint64 Stopped = 0;
		uint64 Drops = 0;
		/** Resims that ran in slices, the slices run, and ticks the breaker reported as over its budget. */
		uint64 ResimSpreads = 0;
		uint64 Slices = 0;
		int32 TicksDropped = 0;
	};

	virtual bool SetUpWorlds() override
	{
		Fixture.LagFrames = LagFrames;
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
		Fixture.CVars.SetString(TEXT("Verse.Predicts.ClientPerTickBudgetSeconds"), *FString::SanitizeFloat(BudgetSeconds));
		/** Every arriving state resims, so the handler re-runs for every lagged frame; no keyframes, so the heartbeat alone drives the arrivals. */
		Fixture.CVars.SetString(TEXT("cadence.Resim.SkipWithinCm"), TEXT("0"));
		Fixture.CVars.SetInt(TEXT("cadence.StateCache.EntityKeyframeFrames"), 0);
		Fixture.CVars.SetString(TEXT("cadence.Perf.BudgetReserveMs"), *FString::SanitizeFloat(ReserveMs));
		/** One accurate frame and no time cap: the budget alone shapes the groups. */
		Fixture.CVars.SetInt(TEXT("cadence.Resim.Coalescing.AccurateHeadFrames"), 1);
		Fixture.CVars.SetString(TEXT("cadence.Resim.Coalescing.MaxStepMs"), TEXT("0"));
		/** No landing window: the budget's one-group fits are what these cases judge. */
		Fixture.CVars.SetInt(TEXT("cadence.Resim.Coalescing.LandingWindowGroupFrames"), 0);
		/** Stops uncapped while the worlds settle, so no resim runs into the budget and trips the breaker before a test judges; each test sets its own cap. */
		Fixture.CVars.SetInt(TEXT("cadence.Perf.MaxBudgetDeferFrames"), 1000);
		/** The budget log's lines in this spec's log: what the comparison script of the map runs reads. */
		Fixture.CVars.SetInt(TEXT("cadence.Debug.BudgetLog"), 1);
		/** The stop cases judge the hard stop; the run-on case turns it off itself. */
		Fixture.CVars.SetInt(TEXT("cadence.Perf.PredictsBudgetStops"), 1);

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
			/** Replicated, so the client owns the probe object a replicated <predicts> handler's Self resolves to, and a transform the state cache tracks. */
			UE::SceneGraphAPI::GetOrCreateTransientComponentByType<verse::replication_component>(ServerEntity);
			ServerEntity->CreateComponentNative<verse::transform_component>();
			ServerProbe = ServerEntity->CreateComponentNative<verse::predicts_timeout_probe>();
			if (!TestNotNull(TEXT("Fixture setup: the probe"), ServerProbe))
			{
				return false;
			}
		}
		/** The heartbeat moves the entity every frame on both sides, so a server state arrives every frame; the burn is the handler's cost on the client. */
		CallOn(Fixture.ServerContext.World, [this]()
		{
			ServerProbe->SetHeartbeatOn(verse::FExecutionContext::GetActiveContext(), true);
			ServerProbe->SetBurnMicroseconds(verse::FExecutionContext::GetActiveContext(), BurnMicroseconds);
		});

		if (!TestTrue(FString::Printf(TEXT("Fixture setup: Cadence engaged on the server and the client within %d ticks"), MaxSetupTicks), Fixture.TickUntilEngaged(MaxSetupTicks)))
		{
			return false;
		}
		const bool bClientReady = Fixture.TickUntil([this]()
		{
			FindClientProbe();
			return ClientProbe != nullptr && ReadHeartbeat(Fixture.ClientContext.World, ClientProbe) > 0;
		}, MaxSetupTicks);
		if (!TestTrue(FString::Printf(TEXT("Fixture setup: the client has the probe and runs its <predicts> handler within %d ticks"), MaxSetupTicks), bClientReady))
		{
			return false;
		}
		/** Past the first corrections after engaging, which reach back to the entity's first frames. */
		Fixture.Tick(60);
		return true;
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
		/** Predicts keeps per-client state with no per-world cleanup, the tripped breaker among it, so drop it or the destroyed test worlds leak. */
		VersePredicts().ResetAllDataAndCallbacks();
		SetupNetTests.AfterEach();
	}

	void FindClientProbe()
	{
		if (ClientProbe != nullptr || !Fixture.TestWorld.IsValid() || ServerEntity == nullptr)
		{
			return;
		}
		verse::entity* ClientEntity = Cast<verse::entity>(Fixture.TestWorld->FindReplicatedObjectOnClient(ServerEntity, Fixture.ClientId));
		ClientProbe = ClientEntity != nullptr ? ClientEntity->GetComponentByType<verse::predicts_timeout_probe>() : nullptr;
	}

	/** Runs Call under World's GWorld and simulation entity scope, the way a spec reaches a probe's native-callable. */
	void CallOn(UWorld* World, TFunctionRef<void()> Call)
	{
		UE::Cadence::Tests::FScopedGWorld ScopedGWorld(World);
		verse::simulation_entity* Sim = ASimulationEntity::GetSimulationEntity(World, World->PersistentLevel);
		UContentScopeRepository::FScopeGuard ScopeGuard(UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), Sim);
		Call();
	}

	int64 ReadHeartbeat(UWorld* World, verse::predicts_timeout_probe* Probe)
	{
		int64 Value = 0;
		CallOn(World, [Probe, &Value]() { Value = Probe->ReadHeartbeat(verse::FExecutionContext::GetActiveContext()).Get(0); });
		return Value;
	}

	bool ReadBreaker(verse::FClientCircuitBreakerState& Out) const
	{
		return verse::FPredictsContextDelegates::GetClientCircuitBreakerState.IsBound() && verse::FPredictsContextDelegates::GetClientCircuitBreakerState.Execute(Fixture.ClientContext.World, Out);
	}

	/** Ticks JudgedTicks frames, reading the breaker after each (the fixture resets its budget at the start of the next), and the driver's counters over them. */
	FJudged Judge()
	{
		FJudged Out;
		const UCadenceSubsystem* Client = Fixture.ClientContext.World->GetSubsystem<UCadenceSubsystem>();
		const uint64 ResimsBefore = Client->GetDriverStats().TotalGameThreadResims;
		const uint64 ResimFramesBefore = Client->GetDriverStats().TotalGTReplayFrames;
		const uint64 AllCoalescedBefore = Client->GetDriverStats().TotalCoalescedFrames;
		const uint64 CoalescedBefore = Client->GetDriverStats().TotalCoalescedByBudgetFrames;
		const uint64 StoppedBefore = Client->GetDriverStats().TotalResimStoppedForPredicts;
		const uint64 DropsBefore = Client->GetDriverStats().TotalResimRecordedDrops;
		const uint64 ResimSpreadsBefore = Client->GetDriverStats().TotalResimSpreads;
		const uint64 SlicesBefore = Client->GetDriverStats().TotalResimSlices;
		for (int32 Tick = 0; Tick < JudgedTicks; ++Tick)
		{
			Fixture.Tick(1);
			verse::FClientCircuitBreakerState State;
			if (ReadBreaker(State))
			{
				Out.HighestLevel = FMath::Max(Out.HighestLevel, State.Level);
				Out.HighestSpentMs = FMath::Max(Out.HighestSpentMs, State.SpentSeconds * 1000.0);
				if (State.bTripped && !Out.bTripped)
				{
					Out.TripTick = Tick;
				}
				Out.bTripped |= State.bTripped;
				Out.TicksDropped += State.bAbortedThisFrame ? 1 : 0;
			}
		}
		Out.Resims = Client->GetDriverStats().TotalGameThreadResims - ResimsBefore;
		Out.ResimFrames = Client->GetDriverStats().TotalGTReplayFrames - ResimFramesBefore;
		Out.Coalesced = Client->GetDriverStats().TotalCoalescedFrames - AllCoalescedBefore;
		Out.CoalescedByBudget = Client->GetDriverStats().TotalCoalescedByBudgetFrames - CoalescedBefore;
		Out.Stopped = Client->GetDriverStats().TotalResimStoppedForPredicts - StoppedBefore;
		Out.Drops = Client->GetDriverStats().TotalResimRecordedDrops - DropsBefore;
		Out.ResimSpreads = Client->GetDriverStats().TotalResimSpreads - ResimSpreadsBefore;
		Out.Slices = Client->GetDriverStats().TotalResimSlices - SlicesBefore;
		return Out;
	}

	FString Describe(const FJudged& Judged) const
	{
		return FString::Printf(TEXT("%llu resim(s) over %llu frame(s), %llu of them ResimSpreads in %llu slice(s), %llu folded for the budget, %llu stopped for it, %llu step(s) took a tick over the budget; the breaker's bucket peaked at %.1f, its tick spend at %.2f ms, %d tick(s) over the budget%ls"),
			static_cast<unsigned long long>(Judged.Resims), static_cast<unsigned long long>(Judged.ResimFrames), static_cast<unsigned long long>(Judged.ResimSpreads), static_cast<unsigned long long>(Judged.Slices), static_cast<unsigned long long>(Judged.CoalescedByBudget),
			static_cast<unsigned long long>(Judged.Stopped), static_cast<unsigned long long>(Judged.Drops), Judged.HighestLevel, Judged.HighestSpentMs, Judged.TicksDropped,
			Judged.bTripped ? *FString::Printf(TEXT(", tripped on judged tick %d"), Judged.TripTick) : TEXT(""));
	}
END_DEFINE_CADENCE_SPEC(FPredictsBudgetTest)

void FPredictsBudgetTest::Define()
{
	AfterEach([this]()
	{
		TearDownWorlds();
	});

	DefineForCadenceMode(UE::Cadence::Tests::ECadenceMode::VariableTick, [this]()
	{
		It("with the predicts budget driving the resim, a handler re-run by every step folds the lagged frames into one group and never crosses the breaker's per-tick budget", [this]()
		{
			verse::FClientCircuitBreakerState State;
			if (!TestTrue(TEXT("the breaker's state can be read for the client world"), ReadBreaker(State)))
			{
				return;
			}
			TestTrue(FString::Printf(TEXT("the per-tick budget is the test's (%.4f s)"), State.BudgetSeconds), FMath::IsNearlyEqual(State.BudgetSeconds, static_cast<double>(BudgetSeconds), 1e-6));
			Fixture.CVars.SetInt(TEXT("cadence.Perf.UsePredictsBudget"), 1);
			Fixture.CVars.SetInt(TEXT("cadence.Resim.Coalescing.Enable"), 1);
			Fixture.CVars.SetInt(TEXT("cadence.Perf.MaxBudgetDeferFrames"), 1000);
			const FJudged On = Judge();
			AddInfo(FString::Printf(TEXT("PREDICTSBUDGET|on|%s"), *Describe(On)));
			TestTrue(FString::Printf(TEXT("the resims ran and re-ran the handler (%s)"), *Describe(On)), On.Resims > 0 && On.ResimFrames > 0);
			TestTrue(FString::Printf(TEXT("the budget folded frames (%s)"), *Describe(On)), On.CoalescedByBudget > 0);
			TestEqual(FString::Printf(TEXT("no step recorded a drop (%s)"), *Describe(On)), static_cast<int64>(On.Drops), static_cast<int64>(0));
			TestTrue(FString::Printf(TEXT("the breaker's bucket stayed empty (%s)"), *Describe(On)), On.HighestLevel <= 0.0 && !On.bTripped);
			TestTrue(FString::Printf(TEXT("no tick spent the whole budget (%s)"), *Describe(On)), On.HighestSpentMs < static_cast<double>(BudgetSeconds) * 1000.0);
		});

		/** A budget the head step alone nearly spends: every resim stops until the cap, then one runs through without filling the breaker's bucket. */
		It("with the stops capped at cadence.Perf.MaxBudgetDeferFrames, a resim that can never fit runs through every third frame without filling the breaker's bucket", [this]()
		{
			Fixture.CVars.SetString(TEXT("Verse.Predicts.ClientPerTickBudgetSeconds"), *FString::SanitizeFloat(TightBudgetSeconds));
			Fixture.CVars.SetInt(TEXT("cadence.Perf.UsePredictsBudget"), 1);
			Fixture.CVars.SetInt(TEXT("cadence.Resim.Coalescing.Enable"), 1);
			Fixture.CVars.SetInt(TEXT("cadence.Perf.MaxBudgetDeferFrames"), 2);
			const FJudged Capped = Judge();
			AddInfo(FString::Printf(TEXT("PREDICTSBUDGET|capped|%s"), *Describe(Capped)));
			TestTrue(FString::Printf(TEXT("resims stopped for the budget (%s)"), *Describe(Capped)), Capped.Stopped > 0);
			TestTrue(FString::Printf(TEXT("past the cap resims ran through (%s)"), *Describe(Capped)), Capped.Resims > Capped.Stopped);
			TestEqual(FString::Printf(TEXT("no step recorded a drop without a stall (%s)"), *Describe(Capped)), static_cast<int64>(Capped.Drops), static_cast<int64>(0));
			TestTrue(FString::Printf(TEXT("the breaker's bucket stayed empty (%s)"), *Describe(Capped)), Capped.HighestLevel <= 0.0 && !Capped.bTripped);
		});

		/** Without the stops, a resim the budget cannot fit runs on to the head without filling the breaker's bucket and keeps the depth at the lag instead of growing with stops. */
		It("without the stops, a resim that cannot fit runs on to the head without filling the breaker's bucket and keeps the depth at the lag", [this]()
		{
			Fixture.CVars.SetString(TEXT("Verse.Predicts.ClientPerTickBudgetSeconds"), *FString::SanitizeFloat(TightBudgetSeconds));
			Fixture.CVars.SetInt(TEXT("cadence.Perf.UsePredictsBudget"), 1);
			Fixture.CVars.SetInt(TEXT("cadence.Resim.Coalescing.Enable"), 1);
			Fixture.CVars.SetInt(TEXT("cadence.Perf.PredictsBudgetStops"), 0);
			const FJudged RanOn = Judge();
			AddInfo(FString::Printf(TEXT("PREDICTSBUDGET|ranon|%s"), *Describe(RanOn)));
			TestTrue(FString::Printf(TEXT("the resims ran (%s)"), *Describe(RanOn)), RanOn.Resims > 0 && RanOn.ResimFrames > 0);
			TestEqual(FString::Printf(TEXT("no resim stopped (%s)"), *Describe(RanOn)), static_cast<int64>(RanOn.Stopped), static_cast<int64>(0));
			TestEqual(FString::Printf(TEXT("no step recorded a drop without a stall (%s)"), *Describe(RanOn)), static_cast<int64>(RanOn.Drops), static_cast<int64>(0));
			TestTrue(FString::Printf(TEXT("the breaker's bucket stayed empty (%s)"), *Describe(RanOn)), RanOn.HighestLevel <= 0.0 && !RanOn.bTripped);
			TestTrue(FString::Printf(TEXT("the depth stayed at the lag: under 12 frames a resim on average (%s)"), *Describe(RanOn)), RanOn.Resims > 0 && static_cast<double>(RanOn.ResimFrames) / static_cast<double>(RanOn.Resims) < 12.0);
		});

		It("without the predicts budget, a non-stalling handler re-run frame by frame crosses the per-tick budget without filling the breaker's bucket", [this]()
		{
			Fixture.CVars.SetInt(TEXT("cadence.Perf.UsePredictsBudget"), 0);
			Fixture.CVars.SetInt(TEXT("cadence.Resim.Coalescing.Enable"), 0);
			const FJudged Off = Judge();
			AddInfo(FString::Printf(TEXT("PREDICTSBUDGET|off|%s"), *Describe(Off)));
			TestTrue(FString::Printf(TEXT("the resims ran (%s)"), *Describe(Off)), Off.Resims > 0);
			TestTrue(FString::Printf(TEXT("the tick spend crossed the per-tick budget (%s)"), *Describe(Off)), Off.HighestSpentMs >= static_cast<double>(BudgetSeconds) * 1000.0);
			TestTrue(FString::Printf(TEXT("the breaker's bucket stayed empty and never tripped (%s)"), *Describe(Off)), Off.HighestLevel <= 0.0 && !Off.bTripped);
		});

		/** ResimSpread against the real breaker: the slices end before the step the budget cannot pay, so the lagged frames are resimulated over several ticks. */
		It("with ResimSpread on, a handler re-run by every step is resimulated in slices and the breaker does not trip", [this]()
		{
			Fixture.CVars.SetInt(TEXT("cadence.Perf.UsePredictsBudget"), 1);
			/** Coalescing stays on and nothing forces a group: within its eight frames the ResimSpread is to fold nothing. */
			Fixture.CVars.SetInt(TEXT("cadence.Resim.Coalescing.Enable"), 1);
			Fixture.CVars.SetInt(TEXT("cadence.Resim.Coalescing.ForceGroupFrames"), 0);
			Fixture.CVars.SetString(TEXT("cadence.Resim.Coalescing.ForceGroupMs"), TEXT("0"));
			Fixture.CVars.SetInt(TEXT("cadence.Resim.ResimSpread.Enable"), 1);
			Fixture.CVars.SetInt(TEXT("cadence.Resim.ResimSpread.MaxFrames"), 8);
			Fixture.CVars.SetString(TEXT("cadence.Resim.ResimSpread.MaxMs"), TEXT("0"));
			Fixture.CVars.SetString(TEXT("cadence.Perf.PredictsBudgetMarginMs"), *FString::SanitizeFloat(ReserveMs));
			/** The slices are the budget's here, whatever a fixture pass forces. */
			Fixture.CVars.SetInt(TEXT("cadence.Resim.ResimSpread.ForceSlices"), 0);
			const FJudged Sliced = Judge();
			AddInfo(FString::Printf(TEXT("PREDICTSBUDGET|resimspread|%s"), *Describe(Sliced)));
			TestTrue(FString::Printf(TEXT("the resims ran as ResimSpreads (%s)"), *Describe(Sliced)), Sliced.ResimSpreads > 0 && Sliced.Slices > Sliced.ResimSpreads);
			TestEqual(FString::Printf(TEXT("nothing was folded, for the budget or for anything else: the slices carried the resim exact (%s)"), *Describe(Sliced)), static_cast<int64>(Sliced.Coalesced), static_cast<int64>(0));
			TestTrue(FString::Printf(TEXT("the breaker did not trip and its bucket stayed low (%s)"), *Describe(Sliced)), !Sliced.bTripped && Sliced.HighestLevel < 3.0);
		});
	});
}

} // namespace CadenceSceneGraphTests

#endif // WITH_AUTOMATION_WORKER
#endif // WITH_EDITOR
