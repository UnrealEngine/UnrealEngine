// Copyright Epic Games, Inc. All Rights Reserved.

#include "PredictsDeltaTimeProbe.h"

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
#include "ReplicationEntityComponent.h"
#include "SimulationEntity.h"
#include "Tests/NetTestHelpers.h"
#include "TransformEntityComponent.h"
#include "Utils/ContentScopeRepository.h"
#include "VerseExecution.h"

#if WITH_EDITOR
#if WITH_AUTOMATION_WORKER

namespace CadenceSceneGraphTests
{

/** <predicts> floats a handler integrates by DeltaTime on both sides alike: the server's landing is judged against the prediction after alignment to the slot's instant, so a confirming landing skips the resim, while a change only the server makes still resims. */
BEGIN_DEFINE_CADENCE_SPEC(FPredictsDeltaTimeVarsTest, UE::Cadence::Tests::FSpecBase, "Cadence.SceneGraph.DeltaTimeVars", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	FSetupEntityNetTests SetupNetTests;

	/** Two replicated probe entities: the parked one never writes its transform, the moving one writes it from its vars every run. */
	verse::entity* ServerParkedEntity = nullptr;
	verse::entity* ServerMovingEntity = nullptr;
	verse::predicts_deltatime_probe* ServerParked = nullptr;
	verse::predicts_deltatime_probe* ServerMoving = nullptr;
	verse::predicts_deltatime_probe* ClientParked = nullptr;
	verse::predicts_deltatime_probe* ClientMoving = nullptr;

	/** Every correction and resim the client reported since the worlds were set up. */
	TArray<FCadenceCorrectionReport> ClientCorrections;
	TArray<FCadenceResimReport> ClientResims;
	FDelegateHandle CorrectionHandle;
	FDelegateHandle ResimHandle;

	static constexpr int32 MaxSetupTicks = 300;
	/** Frames each side holds its packets back under Cadence, so a landing rewinds several frames. */
	static constexpr uint32 LagFrames = 4;
	/** Frames past the first landings after the vars start integrating, which reach back to the start. */
	static constexpr int32 WarmUpFrames = 60;
	/** Frames a case measures: about 2.5 s of 16 ms frames, two or three wraps of the probe's timer. */
	static constexpr int32 MeasuredFrames = 150;
	/** Frames every resimulated step folds in the coalesced cases: fewer than a landing's lag back, so the next landings fall in captures a step passed over. */
	static constexpr int32 FoldedGroupFrames = 4;

	/** What the client's resims did over a measured window. */
	struct FWindow
	{
		int32 Replayed = 0;
		int32 Skipped = 0;
		int32 ReplayedFrames = 0;
		int32 OpaqueLandings = 0;
		int32 Wraps = 0;
		int32 CapturesInterpolated = 0;
		int32 JudgedAgainstBlend = 0;
	};

	/** FoldGroupFrames above 0 folds that many recorded frames into every resimulated step (cadence.Resim.Coalescing.ForceGroupFrames); InterpolatedOpaque at 0 or above sets cadence.Resim.Coalescing.InterpolatedOpaque. */
	bool SetUpWorlds(UE::Cadence::Tests::FFrameTimes::EMode Mode, const TCHAR* FractionTolerance, int32 JudgeSkipPerSlot, int32 JudgeVarsAligned = -1, bool bMoveEntity = false, int32 FoldGroupFrames = 0, int32 InterpolatedOpaque = -1)
	{
		ServerParkedEntity = nullptr;
		ServerMovingEntity = nullptr;
		ServerParked = nullptr;
		ServerMoving = nullptr;
		ClientParked = nullptr;
		ClientMoving = nullptr;
		ClientCorrections.Reset();
		ClientResims.Reset();

		SetupNetTests.SetReplicationSystem(EReplicationSystem::Iris);
		SetupNetTests.BeforeEach();
		if (!TestNotNull(TEXT("Verse.Predicts.Enabled cvar exists"), IConsoleManager::Get().FindConsoleVariable(TEXT("Verse.Predicts.Enabled"))))
		{
			return false;
		}
		Fixture.CVars.SetInt(TEXT("Verse.Predicts.Enabled"), 1);
		Fixture.CVars.SetInt(TEXT("cadence.Debug.Reports"), 1);
		if (FractionTolerance != nullptr)
		{
			Fixture.CVars.SetString(TEXT("cadence.Resim.SkipVarFractionTolerance"), FractionTolerance);
		}
		if (JudgeSkipPerSlot >= 0)
		{
			Fixture.CVars.SetInt(TEXT("cadence.VariableFrame.JudgeSkipPerSlot"), JudgeSkipPerSlot);
		}
		if (JudgeVarsAligned >= 0)
		{
			Fixture.CVars.SetInt(TEXT("cadence.Resim.JudgeVarsAligned"), JudgeVarsAligned);
		}
		/** CADENCE_VERSE_DIAG in the environment: every landing, judge and resim of every world in the log. */
		if (!FPlatformMisc::GetEnvironmentVariable(TEXT("CADENCE_VERSE_DIAG")).IsEmpty())
		{
			Fixture.CVars.SetInt(TEXT("cadence.StateCache.Debug.Log"), 1);
			Fixture.CVars.SetInt(TEXT("cadence.GTResim.Debug.Log"), 1);
			Fixture.CVars.SetInt(TEXT("cadence.SceneGraph.LogPredictsVarCorrections"), 1);
		}
		Fixture.LagFrames = LagFrames;
		Fixture.FrameTimes.Reset(Mode);

		UE::Cadence::Tests::FFixtureOptions Options = FixtureOptions();
		Options.OnWorldsCreated = [this](UE::Net::FTestWorlds& TestWorld) { SetupNetTests.OnTestWorldCreated(TestWorld); };
		if (!Fixture.SetUp(*this, Options))
		{
			return false;
		}
		/** Set once the worlds exist: the fixture's variable tick turns coalescing off on the way. */
		if (FoldGroupFrames > 0)
		{
			Fixture.CVars.SetInt(TEXT("cadence.Resim.Coalescing.Enable"), 1);
			Fixture.CVars.SetInt(TEXT("cadence.Resim.Coalescing.ForceGroupFrames"), FoldGroupFrames);
			Fixture.CVars.SetInt(TEXT("cadence.Resim.Coalescing.InterpolateFoldedCaptures"), 1);
			/** A resim waiting out the guard on a slow machine merges landings, which the counts here would read as skips. */
			Fixture.CVars.SetInt(TEXT("cadence.Resim.GuardFromPerformanceCollapse"), 0);
		}
		if (InterpolatedOpaque >= 0)
		{
			Fixture.CVars.SetInt(TEXT("cadence.Resim.Coalescing.InterpolatedOpaque"), InterpolatedOpaque);
		}

		{
			/** Predicts reads GWorld to tell server from client, and the probes are server objects. */
			UE::Cadence::Tests::FScopedGWorld ServerGWorld(Fixture.ServerContext.World);
			verse::simulation_entity* ServerSim = ASimulationEntity::GetSimulationEntity(Fixture.ServerContext.World, Fixture.ServerContext.World->PersistentLevel);
			if (!TestNotNull(TEXT("Fixture setup: server simulation entity"), ServerSim))
			{
				return false;
			}
			ServerParkedEntity = CreateProbeEntity(ServerSim, ServerParked);
			ServerMovingEntity = CreateProbeEntity(ServerSim, ServerMoving);
			if (!TestTrue(TEXT("Fixture setup: the two probe entities"), ServerParked != nullptr && ServerMoving != nullptr))
			{
				return false;
			}
		}
		/** A moving entity's transform also replicates on its own, a frame ahead of the payload, so its landings sit at two slots per frame: the per-slot judge's case, kept out of the parked ones. */
		CallOn(Fixture.ServerContext.World, [this, bMoveEntity]() { ServerMoving->SetMoveEntity(verse::FExecutionContext::GetActiveContext(), bMoveEntity); });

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
		ResimHandle = UE::Cadence::Reports::OnResim().AddLambda([this](const FCadenceResimReport& Report)
		{
			if (Fixture.ClientContext.World != nullptr && Report.World == Fixture.ClientContext.World)
			{
				ClientResims.Add(Report);
			}
		});

		/** Both entities must replicate and Predicts must deliver the handlers before the vars start integrating. */
		const bool bClientReady = Fixture.TickUntil([this]()
		{
			FindClientProbes();
			return ClientParked != nullptr && ClientMoving != nullptr;
		}, MaxSetupTicks);
		return TestTrue(FString::Printf(TEXT("Fixture setup: the client has the two probes within %d ticks"), MaxSetupTicks), bClientReady);
	}

	verse::entity* CreateProbeEntity(verse::simulation_entity* ServerSim, verse::predicts_deltatime_probe*& OutProbe)
	{
		verse::entity* Entity = FEntityAutomationAccess::CreateEntity(ServerSim);
		if (Entity == nullptr)
		{
			return nullptr;
		}
		/** Replicated, so the client owns the probe object a replicated <predicts> handler's Self resolves to, and a transform the state cache tracks. */
		UE::SceneGraphAPI::GetOrCreateTransientComponentByType<verse::replication_component>(Entity);
		Entity->CreateComponentNative<verse::transform_component>();
		OutProbe = Entity->CreateComponentNative<verse::predicts_deltatime_probe>();
		return Entity;
	}

	void FindClientProbes()
	{
		if (!Fixture.TestWorld.IsValid())
		{
			return;
		}
		auto Find = [this](verse::entity* ServerEntity) -> verse::predicts_deltatime_probe*
		{
			verse::entity* ClientEntity = ServerEntity != nullptr ? Cast<verse::entity>(Fixture.TestWorld->FindReplicatedObjectOnClient(ServerEntity, Fixture.ClientId)) : nullptr;
			return ClientEntity != nullptr ? ClientEntity->GetComponentByType<verse::predicts_deltatime_probe>() : nullptr;
		};
		if (ClientParked == nullptr)
		{
			ClientParked = Find(ServerParkedEntity);
		}
		if (ClientMoving == nullptr)
		{
			ClientMoving = Find(ServerMovingEntity);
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

	double ReadOn(UWorld* World, TFunctionRef<double()> Read)
	{
		double Value = 0.0;
		CallOn(World, [&Value, &Read]() { Value = Read(); });
		return Value;
	}

	double Travel(UWorld* World, verse::predicts_deltatime_probe* Probe) { return ReadOn(World, [Probe]() { return Probe->ReadTravel(verse::FExecutionContext::GetActiveContext()).Get(0.0); }); }
	int32 Wraps(UWorld* World, verse::predicts_deltatime_probe* Probe) { return static_cast<int32>(ReadOn(World, [Probe]() { return static_cast<double>(Probe->ReadWraps(verse::FExecutionContext::GetActiveContext()).Get(0)); })); }
	double StructTravel(UWorld* World, verse::predicts_deltatime_probe* Probe) { return ReadOn(World, [Probe]() { return Probe->ReadStructTravelForward(verse::FExecutionContext::GetActiveContext()).Get(0.0); }); }

	const UCadenceSubsystem* ClientDriver() const
	{
		return Fixture.ClientContext.World != nullptr ? Fixture.ClientContext.World->GetSubsystem<UCadenceSubsystem>() : nullptr;
	}

	/** Starts the vars integrating on the server, the frame-length-dependent ones and the struct var too when asked, lets the first landings settle, then measures MeasuredFrames frames. */
	bool RunWindow(FWindow& OutWindow, bool bSecondOrder = false, bool bIntegrateStruct = false)
	{
		CallOn(Fixture.ServerContext.World, [this, bSecondOrder, bIntegrateStruct]()
		{
			ServerParked->SetSecondOrder(verse::FExecutionContext::GetActiveContext(), bSecondOrder);
			ServerMoving->SetSecondOrder(verse::FExecutionContext::GetActiveContext(), bSecondOrder);
			ServerParked->SetIntegrateStruct(verse::FExecutionContext::GetActiveContext(), bIntegrateStruct);
			ServerMoving->SetIntegrateStruct(verse::FExecutionContext::GetActiveContext(), bIntegrateStruct);
			ServerParked->SetIntegrate(verse::FExecutionContext::GetActiveContext(), true);
			ServerMoving->SetIntegrate(verse::FExecutionContext::GetActiveContext(), true);
		});
		Fixture.Tick(WarmUpFrames);
		return MeasureWindow(MeasuredFrames, OutWindow);
	}

	bool MeasureWindow(int32 Frames, FWindow& OutWindow)
	{
		const UCadenceSubsystem* Driver = ClientDriver();
		if (!TestNotNull(TEXT("the client's Cadence driver"), Driver))
		{
			return false;
		}
		const uint64 ReplayedBefore = Driver->GetDriverStats().TotalGameThreadResims;
		const uint64 SkippedBefore = Driver->GetDriverStats().TotalSkippedGameThreadResims;
		const uint64 FramesBefore = Driver->GetDriverStats().TotalGTReplayFrames;
		const uint64 InterpolatedBefore = Driver->GetDriverStats().TotalCapturesInterpolated;
		const UCadenceStateCacheSubsystem* StateCache = UCadenceStateCacheSubsystem::GetActiveFor(Fixture.ClientContext.World);
		const uint64 JudgedAgainstBlendBefore = StateCache != nullptr ? StateCache->GetCounters().NumOpaqueJudgedAgainstBlend : 0;
		const int32 WrapsBefore = FMath::Max(Wraps(Fixture.ClientContext.World, ClientParked), Wraps(Fixture.ClientContext.World, ClientMoving));
		ClientCorrections.Reset();
		ClientResims.Reset();
		Fixture.Tick(Frames);
		OutWindow.Replayed = static_cast<int32>(Driver->GetDriverStats().TotalGameThreadResims - ReplayedBefore);
		OutWindow.Skipped = static_cast<int32>(Driver->GetDriverStats().TotalSkippedGameThreadResims - SkippedBefore);
		OutWindow.ReplayedFrames = static_cast<int32>(Driver->GetDriverStats().TotalGTReplayFrames - FramesBefore);
		OutWindow.CapturesInterpolated = static_cast<int32>(Driver->GetDriverStats().TotalCapturesInterpolated - InterpolatedBefore);
		OutWindow.JudgedAgainstBlend = StateCache != nullptr ? static_cast<int32>(StateCache->GetCounters().NumOpaqueJudgedAgainstBlend - JudgedAgainstBlendBefore) : 0;
		OutWindow.Wraps = FMath::Max(Wraps(Fixture.ClientContext.World, ClientParked), Wraps(Fixture.ClientContext.World, ClientMoving)) - WrapsBefore;
		for (const FCadenceCorrectionReport& Report : ClientCorrections)
		{
			OutWindow.OpaqueLandings += (Report.bOpaque && (Report.Object == ClientParked || Report.Object == ClientMoving)) ? 1 : 0;
		}
		return true;
	}

	FString Describe(const FWindow& Window) const
	{
		return FString::Printf(TEXT("%d resim(s) replayed %d frame(s), %d skipped, %d opaque landing(s), %d wrap(s), %d capture(s) interpolated, %d landing(s) judged against a blend"), Window.Replayed, Window.ReplayedFrames, Window.Skipped, Window.OpaqueLandings, Window.Wraps, Window.CapturesInterpolated, Window.JudgedAgainstBlend);
	}

	/** The integrating vars confirm the prediction at every landing but the one after a wrap, which each side times on its own clock, and the first after they started. */
	void ExpectConfirmed(const FWindow& Window)
	{
		TestTrue(FString::Printf(TEXT("the landings compared the vars (%s)"), *Describe(Window)), Window.OpaqueLandings > 0);
		TestTrue(FString::Printf(TEXT("at most a resim per wrap plus one replayed (%s)"), *Describe(Window)), Window.Replayed <= Window.Wraps + 1);
		TestTrue(FString::Printf(TEXT("the confirming landings skipped their resims (%s)"), *Describe(Window)), Window.Skipped > 0);
		TestTrue(FString::Printf(TEXT("the client's wraps follow the server's (parked %d vs %d, moving %d vs %d)"),
			Wraps(Fixture.ClientContext.World, ClientParked), Wraps(Fixture.ServerContext.World, ServerParked), Wraps(Fixture.ClientContext.World, ClientMoving), Wraps(Fixture.ServerContext.World, ServerMoving)),
			FMath::Abs(Wraps(Fixture.ClientContext.World, ClientParked) - Wraps(Fixture.ServerContext.World, ServerParked)) <= 1
			&& FMath::Abs(Wraps(Fixture.ClientContext.World, ClientMoving) - Wraps(Fixture.ServerContext.World, ServerMoving)) <= 1);
	}

	void TearDownWorlds()
	{
		UE::Cadence::Reports::OnCorrection().Remove(CorrectionHandle);
		UE::Cadence::Reports::OnResim().Remove(ResimHandle);
		CorrectionHandle.Reset();
		ResimHandle.Reset();
		ServerParkedEntity = nullptr;
		ServerMovingEntity = nullptr;
		ServerParked = nullptr;
		ServerMoving = nullptr;
		ClientParked = nullptr;
		ClientMoving = nullptr;
		Fixture.TearDown();
		/** Predicts keeps per-client state with no per-world cleanup, so drop it or the destroyed test worlds leak. */
		VersePredicts().ResetAllDataAndCallbacks();
		SetupNetTests.AfterEach();
	}

END_DEFINE_CADENCE_SPEC(FPredictsDeltaTimeVarsTest)

void FPredictsDeltaTimeVarsTest::Define()
{
	using namespace UE::Cadence::Tests;

	AfterEach([this]()
	{
		TearDownWorlds();
	});

	DefineForCadenceMode(ECadenceMode::FixedTick, [this]()
	{
		It("integrating vars never resim under the fixed tick, where both sides step the same deltas", [this]()
		{
			FWindow Window;
			if (!SetUpWorlds(FFrameTimes::EMode::Fixed, nullptr, -1) || !RunWindow(Window))
			{
				return;
			}
			TestTrue(FString::Printf(TEXT("the landings compared the vars (%s)"), *Describe(Window)), Window.OpaqueLandings > 0);
			TestTrue(FString::Printf(TEXT("no resim replayed (%s)"), *Describe(Window)), Window.Replayed == 0);
		});
	});

	DefineForCadenceMode(ECadenceMode::VariableTick, [this]()
	{
		const TPair<FFrameTimes::EMode, const TCHAR*> Modes[] =
		{
			{ FFrameTimes::EMode::VariableIndependent, TEXT("independent frame times") },
			{ FFrameTimes::EMode::VariableFast, TEXT("2 to 5 ms client frames") },
			{ FFrameTimes::EMode::VariableSlow, TEXT("50 to 100 ms client frames") },
		};
		for (const TPair<FFrameTimes::EMode, const TCHAR*>& Mode : Modes)
		{
			const FFrameTimes::EMode FrameMode = Mode.Key;
			It(FString::Printf(TEXT("integrating vars confirm the prediction and skip the resim under %s"), Mode.Value), [this, FrameMode]()
			{
				FWindow Window;
				if (!SetUpWorlds(FrameMode, nullptr, -1) || !RunWindow(Window))
				{
					return;
				}
				ExpectConfirmed(Window);
			});
		}

		It("a struct var's floats integrate by DeltaTime and confirm the prediction as float vars do", [this]()
		{
			FWindow Window;
			if (!SetUpWorlds(FFrameTimes::EMode::VariableIndependent, nullptr, -1) || !RunWindow(Window, /*bSecondOrder*/ false, /*bIntegrateStruct*/ true))
			{
				return;
			}
			const double ClientStructTravel = StructTravel(Fixture.ClientContext.World, ClientParked);
			TestTrue(FString::Printf(TEXT("the struct's float integrated on the client (%.1f, the server's %.1f)"), ClientStructTravel, StructTravel(Fixture.ServerContext.World, ServerParked)), ClientStructTravel > 450.0);
			ExpectConfirmed(Window);
		});

		It("a change only the server makes resims once and the client takes it", [this]()
		{
			FWindow Window;
			if (!SetUpWorlds(FFrameTimes::EMode::VariableIndependent, nullptr, -1) || !RunWindow(Window))
			{
				return;
			}
			/** The client runs ahead of the server by its lead, so the two distances differ by a steady amount the bump then moves by 100. */
			const double LeadBefore = Travel(Fixture.ClientContext.World, ClientParked) - Travel(Fixture.ServerContext.World, ServerParked);
			CallOn(Fixture.ServerContext.World, [this]() { ServerParked->ServerBump(verse::FExecutionContext::GetActiveContext()); });
			FWindow After;
			if (!MeasureWindow(60, After))
			{
				return;
			}
			const double LeadAfter = Travel(Fixture.ClientContext.World, ClientParked) - Travel(Fixture.ServerContext.World, ServerParked);
			TestTrue(FString::Printf(TEXT("the bump resimulated (%s)"), *Describe(After)), After.Replayed >= 1);
			TestTrue(FString::Printf(TEXT("the client took the server's 100 (lead %.1f before, %.1f after)"), LeadBefore, LeadAfter), FMath::Abs(LeadAfter - LeadBefore) <= 30.0);
		});

		It("with cadence.Resim.JudgeVarsAligned 0 nearly every landing resims, as before the aligned judge", [this]()
		{
			FWindow Window;
			if (!SetUpWorlds(FFrameTimes::EMode::VariableIndependent, nullptr, -1, 0) || !RunWindow(Window))
			{
				return;
			}
			TestTrue(FString::Printf(TEXT("the landing's compare alone makes the integrating vars resim at nearly every landing (%s)"), *Describe(Window)), Window.Replayed > Window.Wraps + 1 && Window.Replayed * 2 >= Window.OpaqueLandings);
		});

		It("vars whose integration depends on the frame length confirm the prediction at most landings and correct at the rest", [this]()
		{
			FWindow Window;
			if (!SetUpWorlds(FFrameTimes::EMode::VariableIndependent, nullptr, -1) || !RunWindow(Window, /*bSecondOrder*/ true))
			{
				return;
			}
			/** A 30 Hz server and a faster client integrate a turning path or a decay differently, so these drift apart and need a correction now and then; the aligned judge still skips most landings. */
			TestTrue(FString::Printf(TEXT("the landings compared the vars (%s)"), *Describe(Window)), Window.OpaqueLandings > 0);
			TestTrue(FString::Printf(TEXT("fewer than half the landings resimulated (%s)"), *Describe(Window)), Window.Replayed * 2 < Window.OpaqueLandings);
			TestTrue(FString::Printf(TEXT("the confirming landings skipped their resims (%s)"), *Describe(Window)), Window.Skipped > 0);
		});

		It("with cadence.Resim.SkipVarFractionTolerance 0 the frame-length-dependent vars resim at nearly every landing", [this]()
		{
			FWindow Window;
			if (!SetUpWorlds(FFrameTimes::EMode::VariableIndependent, TEXT("0"), -1) || !RunWindow(Window, /*bSecondOrder*/ true))
			{
				return;
			}
			TestTrue(FString::Printf(TEXT("the exact compare rejects the aligned frame-length-dependent vars (%s)"), *Describe(Window)), Window.Replayed > Window.Wraps + 1);
		});

		It("a moving entity, whose transform lands a slot ahead of its vars, confirms the prediction under the per-slot judge", [this]()
		{
			FWindow Window;
			if (!SetUpWorlds(FFrameTimes::EMode::VariableIndependent, nullptr, 1, -1, /*bMoveEntity*/ true) || !RunWindow(Window))
			{
				return;
			}
			ExpectConfirmed(Window);
		});

		It("under 50 to 100 ms client frames the per-slot judge skips the resim of a moving entity's landings at several slots", [this]()
		{
			FWindow Window;
			if (!SetUpWorlds(FFrameTimes::EMode::VariableSlow, nullptr, 1, -1, /*bMoveEntity*/ true) || !RunWindow(Window))
			{
				return;
			}
			ExpectConfirmed(Window);
		});

		It("with resims folded into coalesced steps, a landing in a capture a step passed over is judged against the vars blended to its instant and confirms the prediction", [this]()
		{
			FWindow Window;
			if (!SetUpWorlds(FFrameTimes::EMode::VariableIndependent, nullptr, -1, -1, /*bMoveEntity*/ false, FoldedGroupFrames) || !RunWindow(Window))
			{
				return;
			}
			TestTrue(FString::Printf(TEXT("the coalesced steps interpolated the captures they passed over (%s)"), *Describe(Window)), Window.CapturesInterpolated > 0);
			TestTrue(FString::Printf(TEXT("landings in those captures were judged against the blended vars (%s)"), *Describe(Window)), Window.JudgedAgainstBlend > 0);
			ExpectConfirmed(Window);
		});

		It("with resims folded into coalesced steps and cadence.Resim.Coalescing.InterpolatedOpaque 2, a landing in a capture a step passed over is judged against the step's starting vars and nearly every landing resims", [this]()
		{
			FWindow Window;
			if (!SetUpWorlds(FFrameTimes::EMode::VariableIndependent, nullptr, -1, -1, /*bMoveEntity*/ false, FoldedGroupFrames, 2) || !RunWindow(Window))
			{
				return;
			}
			TestTrue(FString::Printf(TEXT("the coalesced steps interpolated the captures they passed over (%s)"), *Describe(Window)), Window.CapturesInterpolated > 0);
			TestTrue(FString::Printf(TEXT("the landings judged against the starting vars resim at nearly every landing (%s)"), *Describe(Window)), Window.OpaqueLandings > 0 && Window.Replayed > Window.Wraps + 1 && Window.Replayed * 2 >= Window.OpaqueLandings);
		});
	});
}

} // namespace CadenceSceneGraphTests

#endif // WITH_AUTOMATION_WORKER
#endif // WITH_EDITOR
