// Copyright Epic Games, Inc. All Rights Reserved.

#include "PredictsTransformProbe.h"

#include "Cadence/CadenceInputSubsystem.h"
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
#include "IVersePredictsModule.h"
#include "Math/Transform.h"
#include "Math/UnrealMathUtility.h"
#include "Math/Vector.h"
#include "Misc/AutomationTest.h"
#include "Misc/CString.h"
#include "Misc/EnumClassFlags.h"
#include "Misc/Optional.h"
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

// What both transform suites share.
// Every wait and every expectation is written against the server clock, in seconds: ticks
// and frames differ between a server and its clients and between the two Cadence tick models,
// and the client's predicted clock may run ahead of or behind wall time.
// The late correction makes a client resimulate from a chosen depth under either model.
// Under Fixed Tick a client that predicts right never resimulates on its own.
class FTransformSpecBase : public UE::Cadence::Tests::FSpecBase
{
public:
	explicit FTransformSpecBase(const FString& InName)
		: UE::Cadence::Tests::FSpecBase(InName)
	{
	}

	// How often a spec hands the client a late correction,
	// and how far behind the head it lands: deeper than a landing trails the head by.
	static constexpr double CorrectionEverySeconds = 0.33;
	static constexpr double CorrectionSecondsBack = 0.5;
	// Positions are compared within what the longest frames can move between a measurement
	// and the state it is compared to: the slot's frame, the landing's frame and the lag's jitter on each side.
	static constexpr double ToleranceSeconds = 4.0 * UE::Cadence::Tests::FFrameTimes::MaxSeconds;
	// Frames each side holds its packets back under Cadence, so a correction rewinds several frames.
	static constexpr uint32 LagFrames = 4;

	// Seconds the server world has simulated.
	double ServerSeconds() const
	{
		return Fixture.ServerContext.World->GetTimeSeconds();
	}

	// Ticks the worlds until the server clock advanced by Seconds.
	void TickForSeconds(double Seconds)
	{
		TickForSeconds(Seconds, []() {});
	}

	// Ticks the worlds until the server clock advanced by Seconds, OnTick after each tick.
	void TickForSeconds(double Seconds, TFunctionRef<void()> OnTick)
	{
		const double Until = ServerSeconds() + Seconds;
		for (int32 Guard = MaxTicksFor(Seconds); ServerSeconds() < Until && Guard > 0; --Guard)
		{
			Fixture.Tick();
			OnTick();
		}
	}

	// Ticks until Predicate holds, giving up once MaxSeconds of server time passed.
	// Returns the predicate's last value.
	bool TickUntilWithin(TFunctionRef<bool()> Predicate, double MaxSeconds)
	{
		return TickUntilWithin(Predicate, MaxSeconds, []() {});
	}

	// The same, OnTick after each tick.
	bool TickUntilWithin(TFunctionRef<bool()> Predicate, double MaxSeconds, TFunctionRef<void()> OnTick)
	{
		const double Until = ServerSeconds() + MaxSeconds;
		for (int32 Guard = MaxTicksFor(MaxSeconds); Guard > 0; --Guard)
		{
			if (Predicate())
			{
				return true;
			}
			if (ServerSeconds() >= Until)
			{
				break;
			}
			Fixture.Tick();
			OnTick();
		}
		return Predicate();
	}

	// The fixture under the Describe's Cadence mode, with Iris replication,
	// Predicts on, and the server and the client drawing their frame times separately,
	// as two processes do: an expectation that holds only with equal frames fails here.
	bool SetUpFixture(FSetupEntityNetTests& SetupNetTests)
	{
		SetupNetTests.SetReplicationSystem(EReplicationSystem::Iris);
		SetupNetTests.BeforeEach();
		if (!TestNotNull(TEXT("Verse.Predicts.Enabled cvar exists"), IConsoleManager::Get().FindConsoleVariable(TEXT("Verse.Predicts.Enabled"))))
		{
			return false;
		}
		// Through the fixture's scoped cvars: at teardown they unset the priority they raised,
		// so a later spec can still scope the cvar at a lower priority.
		Fixture.CVars.SetInt(TEXT("Verse.Predicts.Enabled"), 1);
		/** The replays here reach half a second behind the newest landing on top of the client's lead: deeper than the default depth. */
		Fixture.CVars.SetString(TEXT("cadence.History.MaxResimDepthTime"), TEXT("1.5"));
		Fixture.LagFrames = LagFrames;
		Fixture.FrameTimes.Reset(UE::Cadence::Tests::FFrameTimes::EMode::VariableIndependent);

		UE::Cadence::Tests::FFixtureOptions Options = FixtureOptions();
		Options.OnWorldsCreated = [&SetupNetTests](UE::Net::FTestWorlds& TestWorld) { SetupNetTests.OnTestWorldCreated(TestWorld); };
		return Fixture.SetUp(*this, Options);
	}

	// Shutting the worlds down cancels the probes' subscriptions outside a server GWorld scope,
	// so Predicts ensures IsServerWorld(GWorld) in ServerUnregisterPredictsFunc
	// once per <predicts> subscription (see PredictsInputDispatchTest).
	// Predicts keeps per-client state with no per-world cleanup, so drop it or the destroyed test worlds leak.
	void TearDownFixture(FSetupEntityNetTests& SetupNetTests)
	{
		FEnsureScope IgnoreTeardownUnregisterEnsure([](const FEnsureHandlerArgs& Args)
		{
			return FCStringAnsi::Strstr(Args.Expression, "IsServerWorld(GWorld)") != nullptr;
		});
		Fixture.TearDown();
		VersePredicts().ResetAllDataAndCallbacks();
		SetupNetTests.AfterEach();
	}

	// Runs Call under World's GWorld and simulation entity scope, the way a spec reaches a probe's native-callable.
	void CallOn(UWorld* World, TFunctionRef<void()> Call)
	{
		UE::Cadence::Tests::FScopedGWorld ScopedGWorld(World);
		verse::simulation_entity* Sim = ASimulationEntity::GetSimulationEntity(World, World->PersistentLevel);
		UContentScopeRepository::FScopeGuard ScopeGuard(UEntityVerseEngineSubsystem::Get()->GetContentScopeRepository(), Sim);
		Call();
	}

	// A server state for Probe's predicted vars SecondsBack behind the head,
	// unlike what the client predicted, as a dropped-then-resent Predicts payload would be:
	// the client's state cache queues a resimulation from that slot.
	void CorrectPredictedVarsSecondsBehindHead(verse::predicts_transform_probe* Probe, double SecondsBack)
	{
		UWorld* ClientWorld = Fixture.ClientContext.World;
		UCadenceStateCacheSubsystem* StateCache = UCadenceStateCacheSubsystem::GetActiveFor(ClientWorld);
		if (StateCache == nullptr || Probe == nullptr)
		{
			return;
		}
		const TOptional<uint64> Frame = SlotSecondsBehindHead(*StateCache, ClientWorld, SecondsBack);
		TArray<uint8> Bytes;
		if (Frame.IsSet() && StateCache->ReadOpaqueState(Probe, Frame.GetValue(), Bytes) && !Bytes.IsEmpty())
		{
			// Another value than the client predicted for the first var: a divergence whatever the thresholds.
			Bytes[0] ^= 0x01;
			StateCache->TryConsumeAuthoritativeOpaqueState(Probe, Frame.GetValue(), Bytes);
		}
	}

	// The client slot SecondsBack behind the head.
	// Under the variable frame each slot records the clock its frame ran at; Fixed Tick records none,
	// and a slot there is one physics step, so the depth converts through the step.
	static TOptional<uint64> SlotSecondsBehindHead(const UCadenceStateCacheSubsystem& StateCache, UWorld* ClientWorld, double SecondsBack)
	{
		const uint64 Head = UCadenceSubsystem::GetCadenceFrameNumber(ClientWorld);
		if (UCadenceSubsystem::IsVariableFrame(ClientWorld))
		{
			const double HeadSeconds = ClientWorld->GetTimeSeconds();
			for (uint64 Frame = Head; Frame > 0 && Head - Frame < static_cast<uint64>(UE::Cadence::HistoryFrames); --Frame)
			{
				const FCadenceFrameMeta* Meta = StateCache.FindFrameMeta(Frame);
				if (Meta != nullptr && Meta->FrameDt > 0.0 && Meta->TimeSeconds <= HeadSeconds - SecondsBack)
				{
					return Frame;
				}
			}
			return TOptional<uint64>();
		}
		const double StepSeconds = UCadenceSubsystem::GetPhysicsStepSeconds(ClientWorld);
		const uint64 FramesBack = StepSeconds > 0.0 ? static_cast<uint64>(FMath::RoundToDouble(SecondsBack / StepSeconds)) : 0;
		return (FramesBack > 0 && Head > FramesBack) ? TOptional<uint64>(Head - FramesBack) : TOptional<uint64>();
	}

private:
	// A bound on the ticks Seconds can take at the shortest frames,
	// so a stalled clock ends a wait instead of hanging it.
	static int32 MaxTicksFor(double Seconds)
	{
		return static_cast<int32>(Seconds / UE::Cadence::Tests::FFrameTimes::MinSeconds) + 60;
	}
};

// What a SceneGraph child's global transform holds at the instant a Cadence rewind restored its parent on the client.
// The parent is a predicted mover, so a rewind restores it to an older position and the replay moves it again.
// The restore sets the parent's own transform and signals its dependents, and a replayed frame runs no transform graph,
// so a child's cached global keeps the last forward value until a game-thread getter read heals it.
// The client probe's first replayed run after a rewind observes the child before anything in that run moves.
BEGIN_DEFINE_CADENCE_SPEC(FTransformTests, FTransformSpecBase, "Cadence.SceneGraph.Transform", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	// The locations one client run of the probe saw.
	// The child's direct read comes first, so no getter heal precedes it.
	struct FObservation
	{
		uint64 Frame = 0;
		FVector ParentGlobal = FVector::ZeroVector;
		FVector ChildDirectGlobal = FVector::ZeroVector;
		FVector ChildGetterGlobal = FVector::ZeroVector;
	};

	FSetupEntityNetTests SetupNetTests;

	verse::entity* ServerParentEntity = nullptr;
	verse::entity* ServerChildEntity = nullptr;
	verse::predicts_transform_probe* ServerProbe = nullptr;
	verse::predicts_transform_probe* ClientProbe = nullptr;
	verse::transform_component* ClientParentTransform = nullptr;
	verse::transform_component* ClientChildTransform = nullptr;

	// The state the last forward run before the observed rewind left behind, the first replayed run after it,
	// the state the forward run after that left, and the state once the frame holding that forward run completed.
	TOptional<FObservation> ForwardBeforeRewind;
	TOptional<FObservation> FirstReplayed;
	TOptional<FObservation> AfterFrame;
	TOptional<FObservation> LastForward;
	bool bPreviousRunResimulating = false;
	bool bForwardRunAfterReplay = false;
	double NextCorrectionSeconds = 0.0;

	// Moves of the parent between the end of a forward run and the start of the next with no replay in between:
	// neither the handler nor a replay made them, so only the stock apply at head can have.
	// Counted while bCountHeadMoves is set, along with the replayed runs seen.
	bool bCountHeadMoves = false;
	int32 HeadMovesWithoutReplay = 0;
	int32 ReplayedRunsWhileCounting = 0;
	FString HeadMoveSummary;

	// The largest head correction a resim report attributed to the parent
	// while subscribed: what a replay, not the stock apply, moved it by.
	FDelegateHandle ResimReportHandle;
	int32 ResimReports = 0;
	double ParentHeadCorrectionCm = 0.0;

	static constexpr double MaxSetupSeconds = 5.0;
	// Past the first rewinds after engaging: those map every landing onto the oldest slot
	// and reach back to the entities' first frames.
	static constexpr double SettleSeconds = 1.0;
	static constexpr double MaxRewindSeconds = 10.0;
	// Time a mover that stopped is watched for how its corrections arrive.
	static constexpr double IdleSeconds = 1.0;
	// How far the server moves the idle mover by itself, well past the correction thresholds.
	static constexpr double ServerNudgeX = 200.0;
	// Off the positions the probe finds its targets at,
	// so the parent's handler never reads the child and nothing registers it.
	const FVector ChildLocalOffset = FVector(0.0, 50.0, 0.0);

	// Server and one client under Cadence.
	// The server has a replicated parent entity carrying a transform
	// and the transform probe told to move its own entity, a predicted mover the client's state cache tracks
	// and whose rewind restores an older position, and under it a replicated child entity at ChildLocalOffset.
	// With bProbeOnChild the child carries a probe too,
	// so the client's state cache tracks the child's transform as well as the parent's.
	bool SetUpWorlds(bool bProbeOnChild)
	{
		ServerParentEntity = nullptr;
		ServerChildEntity = nullptr;
		ServerProbe = nullptr;
		ClientProbe = nullptr;
		ClientParentTransform = nullptr;
		ClientChildTransform = nullptr;
		ForwardBeforeRewind.Reset();
		FirstReplayed.Reset();
		AfterFrame.Reset();
		LastForward.Reset();
		bPreviousRunResimulating = false;
		bForwardRunAfterReplay = false;
		bCountHeadMoves = false;
		HeadMovesWithoutReplay = 0;
		ReplayedRunsWhileCounting = 0;
		HeadMoveSummary.Reset();
		ResimReports = 0;
		ParentHeadCorrectionCm = 0.0;

		if (!SetUpFixture(SetupNetTests))
		{
			return false;
		}
		// Every rewind here must be a real replay:
		// aligned-and-skipped resims would leave only the partial step to observe.
		Fixture.CVars.SetInt(TEXT("cadence.VariableFrame.SkipResimWithinCm"), 0);
		// The observations read the child through its getter inside the handler, a client <predicts> read:
		// tracked, it would get the child restored at the rewind, the very thing the untracked spec observes the absence of.
		Fixture.CVars.SetInt(TEXT("cadence.StateCache.TrackPredictedReads"), 0);

		{
			// Predicts reads GWorld to tell server from client, and the probes are server objects.
			UE::Cadence::Tests::FScopedGWorld ServerGWorld(Fixture.ServerContext.World);

			verse::simulation_entity* ServerSim = ASimulationEntity::GetSimulationEntity(Fixture.ServerContext.World, Fixture.ServerContext.World->PersistentLevel);
			if (!TestNotNull(TEXT("Fixture setup: server simulation entity"), ServerSim))
			{
				return false;
			}
			ServerParentEntity = FEntityAutomationAccess::CreateEntity(ServerSim);
			if (!TestNotNull(TEXT("Fixture setup: parent entity"), ServerParentEntity))
			{
				return false;
			}
			// Replicated, so the client owns the probe object a replicated <predicts> handler's Self resolves to,
			// and with it the entity transform the client's state cache tracks and rewinds.
			UE::SceneGraphAPI::GetOrCreateTransientComponentByType<verse::replication_component>(ServerParentEntity);
			ServerParentEntity->CreateComponentNative<verse::transform_component>();
			ServerProbe = ServerParentEntity->CreateComponentNative<verse::predicts_transform_probe>();

			ServerChildEntity = FEntityAutomationAccess::CreateEntity(ServerParentEntity);
			if (!TestNotNull(TEXT("Fixture setup: child entity"), ServerChildEntity))
			{
				return false;
			}
			UE::SceneGraphAPI::GetOrCreateTransientComponentByType<verse::replication_component>(ServerChildEntity);
			ServerChildEntity->CreateComponentNative<verse::transform_component>()->SetLocalFTransform(FTransform(ChildLocalOffset));
			if (bProbeOnChild)
			{
				ServerChildEntity->CreateComponentNative<verse::predicts_transform_probe>();
			}
		}
		// Before Predicts first carries the probe's vars to the client,
		// so the client moves the parent from its first run.
		CallOn(Fixture.ServerContext.World, [this]() { ServerProbe->SetMovesSelf(verse::FExecutionContext::GetActiveContext(), true); });

		const bool bEngaged = TickUntilWithin([this]()
		{
			return UCadenceSubsystem::GetActiveFor(Fixture.ServerContext.World) != nullptr && UCadenceSubsystem::GetActiveFor(Fixture.ClientContext.World) != nullptr;
		}, MaxSetupSeconds);
		if (!TestTrue(FString::Printf(TEXT("Fixture setup: Cadence engaged on the server and the client within %.0f s"), MaxSetupSeconds), bEngaged))
		{
			return false;
		}

		// Both entities must replicate, Predicts must deliver the handlers (batched every 0.1 s)
		// and the client must move the parent,
		// and the state cache must have picked the entities up from the replayed handlers' owners.
		const bool bClientReady = TickUntilWithin([this, bProbeOnChild]()
		{
			FindClientObjects();
			const UCadenceStateCacheSubsystem* StateCache = UCadenceStateCacheSubsystem::GetActiveFor(Fixture.ClientContext.World);
			return ClientProbe != nullptr && ClientParentTransform != nullptr && ClientChildTransform != nullptr && StateCache != nullptr
				&& ClientProbe->CountAccesses(EPredictedTransformTarget::SelfWrite, /*bResimulating*/ false) > 0
				&& StateCache->IsTracked(ClientParentTransform)
				&& (!bProbeOnChild || StateCache->IsTracked(ClientChildTransform));
		}, MaxSetupSeconds);
		if (!TestTrue(FString::Printf(TEXT("Fixture setup: the client has both entities, moves the parent from the <predicts> handler and tracks the parent%s within %.0f s.\n%s"),
			bProbeOnChild ? TEXT(" and the child") : TEXT(""), MaxSetupSeconds, ClientProbe ? *ClientProbe->Dump() : TEXT("<no client probe>")), bClientReady))
		{
			return false;
		}
		if (!TestTrue(TEXT("Fixture setup: the client child is under the client parent"), ClientChildTransform->GetEntity()->GetParentNative() == ClientParentTransform->GetEntity()))
		{
			return false;
		}

		TickForSeconds(SettleSeconds);
		ClientProbe->OnRunBegin = [this](uint64 Frame, bool bResimulating) { ObserveRunBegin(Frame, bResimulating); };
		ClientProbe->OnRunEnd = [this](uint64 Frame, bool bResimulating) { ObserveRunEnd(Frame, bResimulating); };
		NextCorrectionSeconds = ServerSeconds();
		return true;
	}

	void FindClientObjects()
	{
		if (!Fixture.TestWorld.IsValid())
		{
			return;
		}
		if (ServerParentEntity != nullptr && (ClientProbe == nullptr || ClientParentTransform == nullptr))
		{
			if (verse::entity* ClientParent = Fixture.TestWorld->FindReplicatedObjectOnClient(ServerParentEntity, Fixture.ClientId))
			{
				ClientProbe = ClientParent->GetComponentByType<verse::predicts_transform_probe>();
				ClientParentTransform = ClientParent->GetComponentByType<verse::transform_component>();
			}
		}
		if (ServerChildEntity != nullptr && ClientChildTransform == nullptr)
		{
			if (verse::entity* ClientChild = Fixture.TestWorld->FindReplicatedObjectOnClient(ServerChildEntity, Fixture.ClientId))
			{
				ClientChildTransform = ClientChild->GetComponentByType<verse::transform_component>();
			}
		}
	}

	// The child's direct read first: the getters heal a pending parent change,
	// and the value before the heal is the point.
	// Inside a handler run the child's getter read is a client <predicts> read, left untracked by the fixture's cvar.
	FObservation Observe(uint64 Frame) const
	{
		FObservation Seen;
		Seen.Frame = Frame;
		Seen.ChildDirectGlobal = ClientChildTransform->GetGlobalFTransformDirect().GetLocation();
		Seen.ParentGlobal = ClientParentTransform->GetGlobalFTransform().GetLocation();
		Seen.ChildGetterGlobal = ClientChildTransform->GetGlobalFTransform().GetLocation();
		return Seen;
	}

	// Called at the start of every client run of the probe, before it moves anything.
	// A rewind shows as the first resimulated run after forward ones.
	// A rewind that restored the parent where it already stood shows nothing about the child,
	// so it is skipped and the next one observed.
	void ObserveRunBegin(uint64 Frame, bool bResimulating)
	{
		const bool bFirstReplayed = bResimulating && !bPreviousRunResimulating;
		if (bCountHeadMoves && bResimulating)
		{
			++ReplayedRunsWhileCounting;
		}
		if (bCountHeadMoves && !bResimulating && !bPreviousRunResimulating && LastForward.IsSet())
		{
			const FVector Parent = ClientParentTransform->GetGlobalFTransform().GetLocation();
			if (!Parent.Equals(LastForward->ParentGlobal))
			{
				++HeadMovesWithoutReplay;
				if (HeadMovesWithoutReplay <= 6)
				{
					HeadMoveSummary += FString::Printf(TEXT(" [frame %llu: %s to %s]"), (unsigned long long)Frame, *LastForward->ParentGlobal.ToString(), *Parent.ToString());
				}
			}
		}
		bPreviousRunResimulating = bResimulating;
		if (bFirstReplayed && LastForward.IsSet() && !FirstReplayed.IsSet())
		{
			const FObservation Seen = Observe(Frame);
			if (!Seen.ParentGlobal.Equals(LastForward->ParentGlobal))
			{
				ForwardBeforeRewind = LastForward;
				FirstReplayed = Seen;
			}
		}
	}

	// Called at the end of every client run of the probe, after it moved the parent:
	// what a forward run leaves behind is the state a rewind then departs from.
	void ObserveRunEnd(uint64 Frame, bool bResimulating)
	{
		if (bResimulating)
		{
			return;
		}
		LastForward = Observe(Frame);
		bForwardRunAfterReplay |= FirstReplayed.IsSet();
	}

	// Ticks until a client rewind that moved the parent was observed
	// and a forward run followed it, then reads the state the frame holding that forward run left.
	// A late correction every CorrectionEverySeconds rewinds the client CorrectionSecondsBack whatever the tick model:
	// under Fixed Tick a client predicting the mover right never resimulates on its own.
	bool TickUntilRewindObserved()
	{
		const bool bObserved = TickUntilWithin([this]()
		{
			if (ServerSeconds() >= NextCorrectionSeconds)
			{
				CorrectPredictedVarsSecondsBehindHead(ClientProbe, CorrectionSecondsBack);
				NextCorrectionSeconds += CorrectionEverySeconds;
			}
			return FirstReplayed.IsSet() && bForwardRunAfterReplay;
		}, MaxRewindSeconds);
		if (!TestTrue(FString::Printf(TEXT("a client rewind moved the parent and a forward run followed within %.0f s\n%s"), MaxRewindSeconds, *ClientProbe->Dump()), bObserved))
		{
			return false;
		}
		AfterFrame = Observe(UCadenceSubsystem::GetCadenceFrameNumber(Fixture.ClientContext.World));
		AddInfo(FString::Printf(TEXT("after forward frame %llu: parent %s, child %s; first replayed run of frame %llu: parent %s, child direct %s, getter %s; the next forward run (frame %llu) left the parent at %s; after its frame: parent %s, child direct %s, getter %s"),
			(unsigned long long)ForwardBeforeRewind->Frame, *ForwardBeforeRewind->ParentGlobal.ToString(), *ForwardBeforeRewind->ChildGetterGlobal.ToString(),
			(unsigned long long)FirstReplayed->Frame, *FirstReplayed->ParentGlobal.ToString(), *FirstReplayed->ChildDirectGlobal.ToString(), *FirstReplayed->ChildGetterGlobal.ToString(),
			(unsigned long long)LastForward->Frame, *LastForward->ParentGlobal.ToString(),
			*AfterFrame->ParentGlobal.ToString(), *AfterFrame->ChildDirectGlobal.ToString(), *AfterFrame->ChildGetterGlobal.ToString()));
		return true;
	}

	void TearDownWorlds()
	{
		if (ClientProbe != nullptr)
		{
			ClientProbe->OnRunBegin = nullptr;
			ClientProbe->OnRunEnd = nullptr;
		}
		if (ResimReportHandle.IsValid())
		{
			UE::Cadence::Reports::OnResim().Remove(ResimReportHandle);
			ResimReportHandle.Reset();
		}
		ServerParentEntity = nullptr;
		ServerChildEntity = nullptr;
		ServerProbe = nullptr;
		ClientProbe = nullptr;
		ClientParentTransform = nullptr;
		ClientChildTransform = nullptr;
		TearDownFixture(SetupNetTests);
	}

END_DEFINE_CADENCE_SPEC(FTransformTests)

void FTransformTests::Define()
{
	AfterEach([this]()
	{
		TearDownWorlds();
	});

	DefineForEachCadenceMode([this]()
	{
		// A characterization of today's behaviour, not a requirement:
		// a change that propagates a restore to dependents would make the direct read heal at the rewind,
		// and should update this spec rather than be held back by it.
		It("untracked child heals on read", [this]()
		{
			if (!SetUpWorlds(/*bProbeOnChild*/ false) || !TickUntilRewindObserved())
			{
				return;
			}
			const FObservation& Before = ForwardBeforeRewind.GetValue();
			const FObservation& Replayed = FirstReplayed.GetValue();
			const FObservation& ForwardEnd = LastForward.GetValue();
			const FObservation& After = AfterFrame.GetValue();

			TestTrue(FString::Printf(TEXT("the direct read at the first replayed run (frame %llu) still holds the global the last forward frame left, %s, while the parent was restored from %s to %s; got %s"),
				(unsigned long long)Replayed.Frame, *Before.ChildGetterGlobal.ToString(), *Before.ParentGlobal.ToString(), *Replayed.ParentGlobal.ToString(), *Replayed.ChildDirectGlobal.ToString()),
				Replayed.ChildDirectGlobal.Equals(Before.ChildGetterGlobal));
			TestTrue(FString::Printf(TEXT("the getter read at the first replayed run is the restored parent plus the child's offset %s; got %s"),
				*(Replayed.ParentGlobal + ChildLocalOffset).ToString(), *Replayed.ChildGetterGlobal.ToString()),
				Replayed.ChildGetterGlobal.Equals(Replayed.ParentGlobal + ChildLocalOffset));
			// Cadence may move a tracked parent after the frame's last transform graph
			// (the variable frame's alignment step does),
			// so once the frame completed the child's cache holds the parent as the forward run left it,
			// until the next graph or a getter read heals it.
			TestTrue(FString::Printf(TEXT("once the frame of the next forward run completed (frame %llu) the direct read holds the parent as that run left it plus the offset %s; got %s"),
				(unsigned long long)After.Frame, *(ForwardEnd.ParentGlobal + ChildLocalOffset).ToString(), *After.ChildDirectGlobal.ToString()),
				After.ChildDirectGlobal.Equals(ForwardEnd.ParentGlobal + ChildLocalOffset));
			TestTrue(FString::Printf(TEXT("the getter read then heals to the current parent plus the offset %s; got %s"),
				*(After.ParentGlobal + ChildLocalOffset).ToString(), *After.ChildGetterGlobal.ToString()),
				After.ChildGetterGlobal.Equals(After.ParentGlobal + ChildLocalOffset));
		});

		// A tracked child is restored right after its parent,
		// and the restore reads the child's local through the healing getter.
		It("tracked child heals on restore", [this]()
		{
			if (!SetUpWorlds(/*bProbeOnChild*/ true) || !TickUntilRewindObserved())
			{
				return;
			}
			const FObservation& Before = ForwardBeforeRewind.GetValue();
			const FObservation& Replayed = FirstReplayed.GetValue();
			const FVector Expected = Replayed.ParentGlobal + ChildLocalOffset;

			TestTrue(FString::Printf(TEXT("the direct read at the first replayed run (frame %llu) is already the restored parent plus the child's offset %s, the last forward global being %s; got %s"),
				(unsigned long long)Replayed.Frame, *Expected.ToString(), *Before.ChildGetterGlobal.ToString(), *Replayed.ChildDirectGlobal.ToString()),
				Replayed.ChildDirectGlobal.Equals(Expected));
			TestTrue(FString::Printf(TEXT("the getter read agrees; got %s"), *Replayed.ChildGetterGlobal.ToString()), Replayed.ChildGetterGlobal.Equals(Expected));
		});

		// A predicted mover that stopped writing, which the server then moves on its own while the mover's last write
		// is still inside the ring: that landing disagrees with the idle client
		// and must be applied through a replay, not at head by the stock path.
		// Replays only on a judged divergence here,
		// so a declined landing cannot hide behind the per-frame replays of the always-resim cvar.
		// The stop itself converges first, through the predicted var's own landing.
		// A replay reports how far it moved each object's head pose.
		// The stock apply reports nothing, so the parent's largest reported head correction tells
		// which of the two carried the move.
		It("idle mover corrected by replay", [this]()
		{
			if (!SetUpWorlds(/*bProbeOnChild*/ false))
			{
				return;
			}
			Fixture.CVars.SetInt(TEXT("cadence.VariableFrame.ResimAlways"), 0);
			Fixture.CVars.SetInt(TEXT("cadence.Debug.Reports"), 1);
			CallOn(Fixture.ServerContext.World, [this]() { ServerProbe->SetMovesSelf(verse::FExecutionContext::GetActiveContext(), false); });
			TickForSeconds(IdleSeconds);

			// Nothing predicted on the client knows of this move: only the landing carries it.
			verse::transform_component* ServerParentTransform = ServerParentEntity->GetComponentByType<verse::transform_component>();
			FTransform Nudged = ServerParentTransform->GetLocalFTransform();
			Nudged.AddToTranslation(FVector(ServerNudgeX, 0.0, 0.0));
			ServerParentTransform->SetLocalFTransform(Nudged);
			ResimReportHandle = UE::Cadence::Reports::OnResim().AddLambda([this](const FCadenceResimReport& Report)
			{
				++ResimReports;
				for (const FCadenceHeadCorrection& Correction : Report.HeadCorrections)
				{
					if (Correction.Object == ClientParentTransform)
					{
						ParentHeadCorrectionCm = FMath::Max(ParentHeadCorrectionCm, Correction.PosCm);
					}
				}
			});
			HeadMovesWithoutReplay = 0;
			ReplayedRunsWhileCounting = 0;
			HeadMoveSummary.Reset();
			bCountHeadMoves = true;
			TickForSeconds(IdleSeconds);
			bCountHeadMoves = false;
			UE::Cadence::Reports::OnResim().Remove(ResimReportHandle);
			ResimReportHandle.Reset();

			const double Tolerance = UE::CadenceSceneGraphTests::PredictedTransformTargets::WriteSpeedX * ToleranceSeconds;
			const FVector ServerParent = ServerParentEntity->GetComponentByType<verse::transform_component>()->GetGlobalFTransform().GetLocation();
			const FVector ClientParent = ClientParentTransform->GetGlobalFTransform().GetLocation();
			AddInfo(FString::Printf(TEXT("idle %.1f s after the server's %.0f-unit move: %d replayed runs, %d resim reports, the parent's largest reported head correction %.1f units, %d head moves without a replay%s"),
				IdleSeconds, ServerNudgeX, ReplayedRunsWhileCounting, ResimReports, ParentHeadCorrectionCm, HeadMovesWithoutReplay, *HeadMoveSummary));
			TestEqual(FString::Printf(TEXT("the parent never moved between two forward runs without a replay in between during the idle %.1f s: %d times it did%s\n%s"), IdleSeconds, HeadMovesWithoutReplay, *HeadMoveSummary, *ClientProbe->Dump()), HeadMovesWithoutReplay, 0);
			TestTrue(FString::Printf(TEXT("a replay carried the server's %.0f-unit move: the largest head correction a resim reported for the parent is %.1f units, within %.0f of it"), ServerNudgeX, ParentHeadCorrectionCm, Tolerance),
				ParentHeadCorrectionCm >= ServerNudgeX - Tolerance);
			TestTrue(FString::Printf(TEXT("the client's parent converged on the server's position within %.0f units: client %s, server %s"), Tolerance, *ClientParent.ToString(), *ServerParent.ToString()), FVector::Dist(ClientParent, ServerParent) <= Tolerance);
		});
	});
}

// What SetUpWorlds creates besides the read targets, and how the handler writes.
enum class EProbeWorlds : uint8
{
	None = 0,
	// The write target and the unreplicated write target.
	WriteTargets = 1 << 0,
	// The target written a single time, at one heartbeat count.
	OneShotWriteTarget = 1 << 1,
	// The handler moves the write target through the probe's C++ native and the Scene Graph API, never the Verse extensions.
	NativeWrites = 1 << 2,
	// A replicated child without a transform component, for the specs whose write would give it one.
	NoTransformTarget = 1 << 3,
	// Another entity following the origin entity, for the spec whose write to it a client refuses.
	OriginWriteTarget = 1 << 4,
	// An entity at the probe's own place, an origin that moves what follows it nowhere,
	// for the specs that give the descendant parent one.
	IdentityOrigin = 1 << 5,
	// The replicated child without a transform component under the descendant parent instead of the probe's entity,
	// for the specs whose write adds it a component under an origin-based parent.
	NoTransformUnderOrigin = 1 << 6,
	// The target the handler grows through the predicted setter, its transform replication off once the client has it.
	ScaleWriteTarget = 1 << 7,
};
ENUM_CLASS_FLAGS(EProbeWorlds);

// What predicted code does to entities Cadence did not track before it touched them.
// The probe's <predicts> handler reads one target, reads another through its global under a server-moved parent,
// and moves two more at a fixed speed, one of them with its transform replication off.
// A sixth target is read only once a spec exposes it,
// in replayed runs first, so its first access happens inside a replay.
// A seventh has an origin entity, not its parent, as what its global follows,
// read only once a spec exposes it, through the Verse getter or a C++ native, a read a client refuses.
// An eighth is written a single time once a spec arms the probe.
// A ninth, created without a transform component, is written once a spec exposes it.
// A tenth follows the origin entity too and is written, never read, once a spec exposes it, a write a client refuses.
// An eleventh is grown, its scale written each run, by the specs that create it, with its transform replication off.
// The write target also serves the write-policy specs, its predicts-writes bit cleared, moved from Verse or from a C++ native.
// The descendant read target's parent serves the origin refusal specs,
// given an origin at its own place so that nothing moves.
// None of them carries a handler or a possessable, so only the predicted accesses can get them tracked.
BEGIN_DEFINE_CADENCE_SPEC(FPredictedTransformAccessTests, FTransformSpecBase, "Cadence.SceneGraph.Transform", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

	FSetupEntityNetTests SetupNetTests;

	verse::entity* ServerProbeEntity = nullptr;
	verse::predicts_transform_probe* ServerProbe = nullptr;
	verse::predicts_transform_probe* ClientProbe = nullptr;

	// The server targets: read, write, unreplicated write, the descendant read target's parent,
	// the descendant read target, the late read target, the origin read target
	// and the origin entity its global follows, and the one-shot write target.
	verse::entity* ServerRead = nullptr;
	verse::entity* ServerWrite = nullptr;
	verse::entity* ServerUnreplicatedWrite = nullptr;
	verse::entity* ServerDescendantParent = nullptr;
	verse::entity* ServerDescendant = nullptr;
	verse::entity* ServerLateRead = nullptr;
	verse::entity* ServerOriginRead = nullptr;
	verse::entity* ServerOrigin = nullptr;
	verse::entity* ServerOneShotWrite = nullptr;
	// A replicated child created without a transform component, and its client copy, for the spec that writes it.
	verse::entity* ServerNoTransform = nullptr;
	verse::entity* ClientNoTransform = nullptr;
	// The origin write target, another entity following the origin entity, for the spec that writes it.
	verse::entity* ServerOriginWrite = nullptr;
	// An entity at the probe's own place, and its client copy: the origin the refusal specs give the descendant parent.
	verse::entity* ServerIdentityOrigin = nullptr;
	verse::entity* ClientIdentityOrigin = nullptr;
	// The scale write target, which the handler grows each run, for the spec that judges its growth.
	verse::entity* ServerScaleWrite = nullptr;

	// The client transform components of the same entities, the origin write target among them.
	verse::transform_component* ClientRead = nullptr;
	verse::transform_component* ClientWrite = nullptr;
	verse::transform_component* ClientUnreplicatedWrite = nullptr;
	verse::transform_component* ClientDescendantParent = nullptr;
	verse::transform_component* ClientDescendant = nullptr;
	verse::transform_component* ClientLateRead = nullptr;
	verse::transform_component* ClientOriginRead = nullptr;
	verse::transform_component* ClientOrigin = nullptr;
	verse::transform_component* ClientOneShotWrite = nullptr;
	verse::transform_component* ClientOriginWrite = nullptr;
	verse::transform_component* ClientScaleWrite = nullptr;

	static constexpr double MaxSetupSeconds = 5.0;
	// How fast a server-driven target moves along X, in units per second of the server clock.
	static constexpr double ServerSpeedX = 600.0;
	// Time a registration may take, the next tracked-object sync after the first access, plus a ring to fill behind it.
	static constexpr double RegistrationSeconds = 1.0;
	// Time a spec observes resimulations over, several late corrections' worth.
	static constexpr double ObservationSeconds = 1.5;
	// The landed history a read spec's correction reaches behind the target's newest landed state.
	static constexpr double HistorySeconds = 0.5;
	// Seconds between two moves of a stepping server mover:
	// it lands once per step, and its slots in between hold no server state.
	static constexpr double MoverStepSeconds = 0.2;
	// How far the server moves the one-shot write target on its own, and how close the client must then come to it.
	static constexpr double ServerNudgeX = 200.0;
	static constexpr double NudgeTolerance = 5.0;
	// Time within which both sides make the one-shot write,
	// which the probe makes at one heartbeat count a few seconds into a run.
	static constexpr double OneShotWriteSeconds = 6.0;
	// The scale the server gives a predicted target on its own, and how close the client's copy must then come to it.
	static constexpr double ServerScale = 2.0;
	static constexpr double ScaleTolerance = 0.01;
	// How close a forward run's growth must be to the growth of its own delta time:
	// below the smallest step a replay could add, above what a restore leaves alone as equal.
	static constexpr double ScaleStepTolerance = 0.001;

	// A server-driven target the spec moves: placed by the server clock after every tick,
	// so its position is a function of time, never of ticks.
	// Its client copy's landings tell how far the client's head leads the server state it holds.
	struct FServerMover
	{
		verse::transform_component* Transform = nullptr;
		const verse::transform_component* ClientTransform = nullptr;
		double StartX = 0.0;
		double StartSeconds = 0.0;
		// Zero moves continuously.
		// Otherwise the mover jumps once per StepSeconds to where the clock puts it, landing once per step.
		double StepSeconds = 0.0;
	};
	FServerMover Mover;
	double NextCorrectionSeconds = 0.0;

	// A client copy the spec moves after every observed tick by the client clock: local code outside the replay.
	// A fall is the copy found below where it was last placed, which only a replay could have done.
	struct FLocalMover
	{
		verse::transform_component* Transform = nullptr;
		double StartX = 0.0;
		double StartSeconds = 0.0;
		double LastPlacedX = 0.0;
		int32 Falls = 0;
		FString FallSummary;
	};
	FLocalMover LocalMover;
	// The client's lead over the mover's newest landed state at the last correction, for the log.
	TOptional<double> LastLeadSeconds;

	// The largest head correction a resimulation reported for the one-shot write target,
	// and the report subscription that collects it.
	FDelegateHandle ResimReportHandle;
	double OneShotHeadCorrectionCm = 0.0;

	// The largest scale error a correction past the thresholds reported for the write target,
	// and the report subscription that collects it: a played-back target reports no correction.
	FDelegateHandle CorrectionReportHandle;
	double WriteTargetScaleErr = 0.0;

	// What the run-end handler counts while a driven-write policy is under test:
	// the client handler's forward writes to the driven target, and how many of them landed on the client's copy.
	int32 DrivenForwardWrites = 0;
	int32 DrivenWritesLanded = 0;

	// One resimulation as the client probe saw it for a target: the X of its first and last replayed accesses,
	// the X of the last forward access before it, how many runs it replayed and the seconds they covered.
	struct FResimPass
	{
		uint64 Frame = 0;
		double FirstReplayedX = 0.0;
		double LastReplayedX = 0.0;
		double LastForwardX = 0.0;
		int32 ReplayedRuns = 0;
		double ReplayedSeconds = 0.0;
	};

	// Server and one client under Cadence.
	// The server has a replicated probe entity without a transform, so nothing here is tracked by accident,
	// carrying the transform probe, and under it the targets at the positions the probe finds them by.
	// The write targets land server state every frame once tracked,
	// and under the variable frame's always-resim cvar every landing of a predicted slot forces a resimulation,
	// so the read specs leave them out.
	// The one-shot write target is written once it exists, so only its spec creates it.
	// With NativeWrites the handler moves the write target through the probe's C++ native, never through the Verse extensions.
	// With NoTransformTarget a replicated child without a transform component exists for the specs whose write would give it one.
	// With OriginWriteTarget a second entity follows the origin entity, for the spec whose write to it a client refuses.
	// With IdentityOrigin an entity sits at the probe's own place,
	// an origin the refusal specs give the descendant parent without moving it.
	// With NoTransformUnderOrigin the child without a transform component sits under the descendant parent instead.
	// With ScaleWriteTarget a target the handler grows exists, its transform replication off from the end of the setup,
	// so nothing corrects its scale.
	bool SetUpWorlds(EProbeWorlds Worlds)
	{
		const bool bWithWriteTargets = EnumHasAnyFlags(Worlds, EProbeWorlds::WriteTargets);
		const bool bWithOneShotWriteTarget = EnumHasAnyFlags(Worlds, EProbeWorlds::OneShotWriteTarget);
		const bool bWritesNatively = EnumHasAnyFlags(Worlds, EProbeWorlds::NativeWrites);
		const bool bWithNoTransformUnderOrigin = EnumHasAnyFlags(Worlds, EProbeWorlds::NoTransformUnderOrigin);
		const bool bWithNoTransformTarget = EnumHasAnyFlags(Worlds, EProbeWorlds::NoTransformTarget) || bWithNoTransformUnderOrigin;
		const bool bWithOriginWriteTarget = EnumHasAnyFlags(Worlds, EProbeWorlds::OriginWriteTarget);
		const bool bWithIdentityOrigin = EnumHasAnyFlags(Worlds, EProbeWorlds::IdentityOrigin);
		const bool bWithScaleWriteTarget = EnumHasAnyFlags(Worlds, EProbeWorlds::ScaleWriteTarget);
		ServerProbeEntity = nullptr;
		ClientProbe = nullptr;
		ServerRead = nullptr;
		ServerWrite = nullptr;
		ServerUnreplicatedWrite = nullptr;
		ServerDescendantParent = nullptr;
		ServerDescendant = nullptr;
		ClientRead = nullptr;
		ClientWrite = nullptr;
		ClientUnreplicatedWrite = nullptr;
		ClientDescendantParent = nullptr;
		ClientDescendant = nullptr;
		ServerLateRead = nullptr;
		ClientLateRead = nullptr;
		ServerProbe = nullptr;
		ServerOriginRead = nullptr;
		ServerOrigin = nullptr;
		ClientOriginRead = nullptr;
		ClientOrigin = nullptr;
		ServerOneShotWrite = nullptr;
		ClientOneShotWrite = nullptr;
		ServerNoTransform = nullptr;
		ClientNoTransform = nullptr;
		ServerOriginWrite = nullptr;
		ClientOriginWrite = nullptr;
		ServerIdentityOrigin = nullptr;
		ClientIdentityOrigin = nullptr;
		ServerScaleWrite = nullptr;
		ClientScaleWrite = nullptr;
		OneShotHeadCorrectionCm = 0.0;
		WriteTargetScaleErr = 0.0;
		Mover = FServerMover();
		LocalMover = FLocalMover();
		LastLeadSeconds.Reset();

		if (!SetUpFixture(SetupNetTests))
		{
			return false;
		}

		{
			using namespace UE::CadenceSceneGraphTests::PredictedTransformTargets;

			// Predicts reads GWorld to tell server from client, and the probe is a server object.
			UE::Cadence::Tests::FScopedGWorld ServerGWorld(Fixture.ServerContext.World);

			verse::simulation_entity* ServerSim = ASimulationEntity::GetSimulationEntity(Fixture.ServerContext.World, Fixture.ServerContext.World->PersistentLevel);
			if (!TestNotNull(TEXT("Fixture setup: server simulation entity"), ServerSim))
			{
				return false;
			}
			ServerProbeEntity = FEntityAutomationAccess::CreateEntity(ServerSim);
			if (!TestNotNull(TEXT("Fixture setup: probe entity"), ServerProbeEntity))
			{
				return false;
			}
			UE::SceneGraphAPI::GetOrCreateTransientComponentByType<verse::replication_component>(ServerProbeEntity);
			ServerProbe = ServerProbeEntity->CreateComponentNative<verse::predicts_transform_probe>();

			ServerRead = CreateTarget(ServerProbeEntity, ReadY);
			if (bWithWriteTargets)
			{
				ServerWrite = CreateTarget(ServerProbeEntity, WriteY);
				ServerUnreplicatedWrite = CreateTarget(ServerProbeEntity, UnreplicatedWriteY);
			}
			ServerDescendantParent = CreateTarget(ServerProbeEntity, DescendantParentY);
			ServerDescendant = ServerDescendantParent != nullptr ? CreateTarget(ServerDescendantParent, 0.0) : nullptr;
			ServerLateRead = CreateTarget(ServerProbeEntity, LateReadY);
			ServerOrigin = CreateTarget(ServerProbeEntity, OriginY);
			ServerOriginRead = CreateTarget(ServerProbeEntity, OriginReadY);
			if (bWithOneShotWriteTarget)
			{
				ServerOneShotWrite = CreateTarget(ServerProbeEntity, OneShotWriteY);
			}
			if (bWithNoTransformTarget)
			{
				// A replicated child with no transform component: the write under test is what would give it one.
				// Under the descendant parent when a spec wants that component origin-based from its first write.
				verse::entity* NoTransformParent = bWithNoTransformUnderOrigin ? ServerDescendantParent : ServerProbeEntity;
				ServerNoTransform = NoTransformParent != nullptr ? FEntityAutomationAccess::CreateEntity(NoTransformParent) : nullptr;
				if (ServerNoTransform != nullptr)
				{
					UE::SceneGraphAPI::GetOrCreateTransientComponentByType<verse::replication_component>(ServerNoTransform);
				}
			}
			if (bWithOriginWriteTarget)
			{
				ServerOriginWrite = CreateTarget(ServerProbeEntity, OriginWriteY);
			}
			if (bWithIdentityOrigin)
			{
				ServerIdentityOrigin = CreateTarget(ServerProbeEntity, 0.0);
			}
			if (bWithScaleWriteTarget)
			{
				ServerScaleWrite = CreateTarget(ServerProbeEntity, ScaleWriteY);
			}
			if (!TestTrue(TEXT("Fixture setup: the target entities"), ServerRead && ServerDescendantParent && ServerDescendant && ServerLateRead && ServerOrigin && ServerOriginRead && (!bWithWriteTargets || (ServerWrite && ServerUnreplicatedWrite)) && (!bWithOneShotWriteTarget || ServerOneShotWrite) && (!bWithNoTransformTarget || ServerNoTransform) && (!bWithOriginWriteTarget || ServerOriginWrite) && (!bWithIdentityOrigin || ServerIdentityOrigin) && (!bWithScaleWriteTarget || ServerScaleWrite)))
			{
				return false;
			}
		}
		// The origin read target's global, and the origin write target's when it exists,
		// follow the origin entity, a sibling, not their parent.
		// Set on the server, the origin proxy replicates it.
		// Setting an origin keeps the global and re-derives the local against the origin,
		// and the probe finds the target by its local Y, so the local is set again:
		// the targets then sit OriginReadY and OriginWriteY from the origin.
		CallOn(Fixture.ServerContext.World, [this, bWritesNatively]()
		{
			ServerProbe->SetOriginEntity(verse::FExecutionContext::GetActiveContext(), TNonNullPtr<verse::entity>(ServerOriginRead), TNonNullPtr<verse::entity>(ServerOrigin));
			if (ServerOriginWrite != nullptr)
			{
				ServerProbe->SetOriginEntity(verse::FExecutionContext::GetActiveContext(), TNonNullPtr<verse::entity>(ServerOriginWrite), TNonNullPtr<verse::entity>(ServerOrigin));
			}
			if (bWritesNatively)
			{
				ServerProbe->SetWritesNatively(verse::FExecutionContext::GetActiveContext(), true);
			}
		});
		ServerOriginRead->GetComponentByType<verse::transform_component>()->SetLocalFTransform(FTransform(FVector(0.0, UE::CadenceSceneGraphTests::PredictedTransformTargets::OriginReadY, 0.0)));
		if (ServerOriginWrite != nullptr)
		{
			ServerOriginWrite->GetComponentByType<verse::transform_component>()->SetLocalFTransform(FTransform(FVector(0.0, UE::CadenceSceneGraphTests::PredictedTransformTargets::OriginWriteY, 0.0)));
		}

		const bool bEngaged = TickUntilWithin([this]()
		{
			return UCadenceSubsystem::GetActiveFor(Fixture.ServerContext.World) != nullptr && UCadenceSubsystem::GetActiveFor(Fixture.ClientContext.World) != nullptr;
		}, MaxSetupSeconds);
		if (!TestTrue(FString::Printf(TEXT("Fixture setup: Cadence engaged on the server and the client within %.0f s"), MaxSetupSeconds), bEngaged))
		{
			return false;
		}

		// Every entity must replicate, Predicts must deliver the handler (batched every 0.1 s)
		// and the client must have run it against every target the handler touches before a spec exposes anything.
		const EPredictedTransformTarget WriteAccess = bWritesNatively ? EPredictedTransformTarget::NativeWrite : EPredictedTransformTarget::Write;
		const bool bClientReady = TickUntilWithin([this, bWithWriteTargets, bWithOneShotWriteTarget, bWithNoTransformTarget, bWithOriginWriteTarget, bWithIdentityOrigin, bWithScaleWriteTarget, WriteAccess]()
		{
			FindClientObjects();
			if (ClientProbe == nullptr)
			{
				return false;
			}
			const bool bWriteTargetsReady = !bWithWriteTargets || (ClientWrite && ClientUnreplicatedWrite
				&& ClientProbe->CountAccesses(WriteAccess, /*bResimulating*/ false) > 0
				&& ClientProbe->CountAccesses(EPredictedTransformTarget::UnreplicatedWrite, /*bResimulating*/ false) > 0);
			const bool bScaleWriteTargetReady = !bWithScaleWriteTarget || (ClientScaleWrite
				&& ClientProbe->CountAccesses(EPredictedTransformTarget::ScaleWrite, /*bResimulating*/ false) > 0);
			return ClientRead && ClientDescendantParent && ClientDescendant && ClientLateRead && ClientOrigin && ClientOriginRead && (!bWithOneShotWriteTarget || ClientOneShotWrite) && (!bWithNoTransformTarget || ClientNoTransform)
				&& (!bWithOriginWriteTarget || ClientOriginWrite) && (!bWithIdentityOrigin || ClientIdentityOrigin)
				&& ClientProbe->CountAccesses(EPredictedTransformTarget::Read, /*bResimulating*/ false) > 0
				&& ClientProbe->CountAccesses(EPredictedTransformTarget::DescendantRead, /*bResimulating*/ false) > 0
				&& bWriteTargetsReady && bScaleWriteTargetReady;
		}, MaxSetupSeconds);
		if (!TestTrue(FString::Printf(TEXT("Fixture setup: the client has the probe and the targets and ran the <predicts> handler against every one within %.0f s.\n%s"),
			MaxSetupSeconds, ClientProbe ? *ClientProbe->Dump() : TEXT("<no client probe>")), bClientReady))
		{
			return false;
		}
		if (!TestTrue(TEXT("Fixture setup: the client descendant is under the client descendant parent"), ClientDescendant->GetEntity()->GetParentNative() == ClientDescendantParent->GetEntity()))
		{
			return false;
		}

		// Off only now: a transform that never replicated leaves the client's copy at the origin,
		// where the probe cannot find it.
		// From here on the client's copy is driven by the predicted writes alone, and the server never corrects it.
		if (bWithWriteTargets)
		{
			ServerUnreplicatedWrite->GetComponentByType<verse::transform_component>()->DisableTransformReplication();
		}
		if (bWithScaleWriteTarget)
		{
			ServerScaleWrite->GetComponentByType<verse::transform_component>()->DisableTransformReplication();
		}
		NextCorrectionSeconds = ServerSeconds();
		return true;
	}

	// A replicated child of Parent with a transform at (0, Y, 0).
	verse::entity* CreateTarget(verse::entity* Parent, double Y)
	{
		verse::entity* Target = FEntityAutomationAccess::CreateEntity(Parent);
		if (Target == nullptr)
		{
			return nullptr;
		}
		UE::SceneGraphAPI::GetOrCreateTransientComponentByType<verse::replication_component>(Target);
		Target->CreateComponentNative<verse::transform_component>()->SetLocalFTransform(FTransform(FVector(0.0, Y, 0.0)));
		return Target;
	}

	void FindClientObjects()
	{
		if (!Fixture.TestWorld.IsValid())
		{
			return;
		}
		auto ClientTransformOf = [this](verse::entity* ServerEntity) -> verse::transform_component*
		{
			verse::entity* ClientEntity = ServerEntity != nullptr ? Fixture.TestWorld->FindReplicatedObjectOnClient(ServerEntity, Fixture.ClientId) : nullptr;
			return ClientEntity != nullptr ? ClientEntity->GetComponentByType<verse::transform_component>() : nullptr;
		};
		if (ClientProbe == nullptr && ServerProbeEntity != nullptr)
		{
			if (verse::entity* ClientProbeEntity = Fixture.TestWorld->FindReplicatedObjectOnClient(ServerProbeEntity, Fixture.ClientId))
			{
				ClientProbe = ClientProbeEntity->GetComponentByType<verse::predicts_transform_probe>();
			}
		}
		if (ClientRead == nullptr)
		{
			ClientRead = ClientTransformOf(ServerRead);
		}
		if (ClientWrite == nullptr)
		{
			ClientWrite = ClientTransformOf(ServerWrite);
		}
		if (ClientUnreplicatedWrite == nullptr)
		{
			ClientUnreplicatedWrite = ClientTransformOf(ServerUnreplicatedWrite);
		}
		if (ClientDescendantParent == nullptr)
		{
			ClientDescendantParent = ClientTransformOf(ServerDescendantParent);
		}
		if (ClientDescendant == nullptr)
		{
			ClientDescendant = ClientTransformOf(ServerDescendant);
		}
		if (ClientLateRead == nullptr)
		{
			ClientLateRead = ClientTransformOf(ServerLateRead);
		}
		if (ClientOrigin == nullptr)
		{
			ClientOrigin = ClientTransformOf(ServerOrigin);
		}
		if (ClientOriginRead == nullptr)
		{
			ClientOriginRead = ClientTransformOf(ServerOriginRead);
		}
		if (ClientOneShotWrite == nullptr)
		{
			ClientOneShotWrite = ClientTransformOf(ServerOneShotWrite);
		}
		if (ClientNoTransform == nullptr && ServerNoTransform != nullptr)
		{
			ClientNoTransform = Fixture.TestWorld->FindReplicatedObjectOnClient(ServerNoTransform, Fixture.ClientId);
		}
		if (ClientOriginWrite == nullptr)
		{
			ClientOriginWrite = ClientTransformOf(ServerOriginWrite);
		}
		if (ClientIdentityOrigin == nullptr && ServerIdentityOrigin != nullptr)
		{
			ClientIdentityOrigin = Fixture.TestWorld->FindReplicatedObjectOnClient(ServerIdentityOrigin, Fixture.ClientId);
		}
		if (ClientScaleWrite == nullptr)
		{
			ClientScaleWrite = ClientTransformOf(ServerScaleWrite);
		}
	}

	// The origin read target is handed to the handler from here on, on the server and on the client alike.
	void ExposeOriginRead()
	{
		ServerProbe->bOriginReadTargetExposed = true;
		ClientProbe->bOriginReadTargetExposed = true;
	}

	bool IsTrackedOnClient(const verse::transform_component* Transform) const
	{
		const UCadenceStateCacheSubsystem* StateCache = UCadenceStateCacheSubsystem::GetActiveFor(Fixture.ClientContext.World);
		return StateCache != nullptr && StateCache->IsTracked(Transform);
	}

	// Whether the client's ring for Transform holds a server state in any frame it can still hold.
	bool HasLandedSlot(const verse::transform_component* Transform) const
	{
		const UCadenceStateCacheSubsystem* StateCache = UCadenceStateCacheSubsystem::GetActiveFor(Fixture.ClientContext.World);
		const uint64 Newest = UCadenceSubsystem::GetCadenceFrameNumber(Fixture.ClientContext.World) + 1;
		for (uint64 Back = 0; StateCache != nullptr && Back <= Newest && Back < static_cast<uint64>(UE::Cadence::HistoryFrames); ++Back)
		{
			FCadenceAuthoritativeSlot Slot;
			if (StateCache->ReadAuthoritativeSlot(Transform, Newest - Back, Slot) && Slot.bSummaryAuthoritative)
			{
				return true;
			}
		}
		return false;
	}

	// The server gives the descendant parent the identity origin, which moves it nowhere, and the client follows:
	// the descendant parent and everything under it are origin-based from then on.
	// False, the error added, when the change did not land on the client.
	bool GiveDescendantParentTheIdentityOrigin()
	{
		CallOn(Fixture.ServerContext.World, [this]()
		{
			ServerProbe->SetOriginEntity(verse::FExecutionContext::GetActiveContext(), TNonNullPtr<verse::entity>(ServerDescendantParent), TNonNullPtr<verse::entity>(ServerIdentityOrigin));
		});
		const bool bOriginLanded = TickUntilWithin([this]() { return verse::transform_component::GetOriginParentEntity(ClientDescendantParent->GetEntity()) == ClientIdentityOrigin; }, MaxSetupSeconds);
		return TestTrue(FString::Printf(TEXT("the descendant parent's origin landed on the client within %.0f s"), MaxSetupSeconds), bOriginLanded);
	}

	// From now on ServerEntity moves at ServerSpeedX along X by the server clock; ClientTransform is its client copy.
	void StartMoving(verse::entity* ServerEntity, const verse::transform_component* ClientTransform, double StepSeconds = 0.0)
	{
		Mover.Transform = ServerEntity->GetComponentByType<verse::transform_component>();
		Mover.ClientTransform = ClientTransform;
		Mover.StartX = Mover.Transform->GetLocalFTransform().GetLocation().X;
		Mover.StartSeconds = ServerSeconds();
		Mover.StepSeconds = StepSeconds;
		LastLeadSeconds.Reset();
	}

	// From now on the spec moves ClientTransform itself after every observed tick, at ServerSpeedX by the client clock.
	void StartMovingLocally(verse::transform_component* ClientTransform)
	{
		LocalMover.Transform = ClientTransform;
		LocalMover.StartX = ClientTransform->GetLocalFTransform().GetLocation().X;
		LocalMover.StartSeconds = Fixture.ClientContext.World->GetTimeSeconds();
		LocalMover.LastPlacedX = LocalMover.StartX;
		LocalMover.Falls = 0;
		LocalMover.FallSummary.Reset();
	}

	// After each observed tick: the mover where the server clock puts it,
	// and the late correction when its time has come.
	void OnObservedTick()
	{
		if (Mover.Transform != nullptr)
		{
			FTransform Moved = Mover.Transform->GetLocalFTransform();
			FVector Location = Moved.GetLocation();
			const double Elapsed = ServerSeconds() - Mover.StartSeconds;
			const double Travelled = Mover.StepSeconds > 0.0 ? FMath::FloorToDouble(Elapsed / Mover.StepSeconds) * Mover.StepSeconds : Elapsed;
			Location.X = Mover.StartX + ServerSpeedX * Travelled;
			Moved.SetLocation(Location);
			Mover.Transform->SetLocalFTransform(Moved);
		}
		if (LocalMover.Transform != nullptr)
		{
			FTransform Placed = LocalMover.Transform->GetLocalFTransform();
			const double FoundX = Placed.GetLocation().X;
			if (FoundX < LocalMover.LastPlacedX - 0.01)
			{
				++LocalMover.Falls;
				if (LocalMover.Falls <= 6)
				{
					LocalMover.FallSummary += FString::Printf(TEXT(" [%.1f after placing %.1f]"), FoundX, LocalMover.LastPlacedX);
				}
			}
			FVector Location = Placed.GetLocation();
			Location.X = LocalMover.StartX + ServerSpeedX * (Fixture.ClientContext.World->GetTimeSeconds() - LocalMover.StartSeconds);
			Placed.SetLocation(Location);
			LocalMover.Transform->SetLocalFTransform(Placed);
			LocalMover.LastPlacedX = Location.X;
		}
		if (ServerSeconds() >= NextCorrectionSeconds)
		{
			// With a mover the correction reaches HistorySeconds behind its newest landed state:
			// the client's head leads that state by the time its prediction runs ahead of the server,
			// so a depth measured from the head would reach that much less history.
			// While nothing landed for the mover yet, the fixed depth keeps the client resimulating.
			double SecondsBack = CorrectionSecondsBack;
			if (Mover.ClientTransform != nullptr)
			{
				LastLeadSeconds = LeadSecondsOf(Mover.ClientTransform);
				if (LastLeadSeconds.IsSet())
				{
					SecondsBack = LastLeadSeconds.GetValue() + HistorySeconds;
				}
			}
			CorrectPredictedVarsSecondsBehindHead(ClientProbe, SecondsBack);
			NextCorrectionSeconds += CorrectionEverySeconds;
		}
	}

	// Seconds of the mover's motion and of late corrections.
	void ObserveForSeconds(double Seconds)
	{
		TickForSeconds(Seconds, [this]() { OnObservedTick(); });
	}

	// Ticks until Predicate holds or MaxSeconds passed, the mover moving and the corrections firing meanwhile.
	bool ObserveUntilWithin(TFunctionRef<bool()> Predicate, double MaxSeconds)
	{
		return TickUntilWithin(Predicate, MaxSeconds, [this]() { OnObservedTick(); });
	}

	int32 CountLateReads() const
	{
		return ClientProbe->CountAccesses(EPredictedTransformTarget::LateRead, /*bResimulating*/ true) + ClientProbe->CountAccesses(EPredictedTransformTarget::LateRead, /*bResimulating*/ false);
	}

	// Exposes the late read target so that its first access is a replayed one: to replayed runs first and,
	// once that read is recorded, to forward runs too, so the head value a replay is compared with exists.
	// The target moves by the server clock from the start.
	// False, the error added, when it did not come about; OutGateOpened is the access index the gate opened at.
	bool OpenLateReadTargetInAReplay(int32& OutGateOpened)
	{
		StartMoving(ServerLateRead, ClientLateRead);
		ObserveForSeconds(RegistrationSeconds);
		if (!TestFalse(FString::Printf(TEXT("the late target, untouched by predicted code, is not tracked after %.1f s of motion and corrections"), RegistrationSeconds), IsTrackedOnClient(ClientLateRead)))
		{
			return false;
		}
		ClientProbe->bLateReadTargetInReplays = true;
		OutGateOpened = ClientProbe->Accesses.Num();
		const bool bRead = ObserveUntilWithin([this]() { return CountLateReads() > 0; }, RegistrationSeconds);
		if (!TestTrue(FString::Printf(TEXT("the handler read the late target within %.1f s of exposing it to replayed runs\n%s"), RegistrationSeconds, *ClientProbe->Dump()), bRead))
		{
			return false;
		}
		// Judged without the probe's own gate: a rewind runs frames older than the forward run recorded before it.
		const int32 FirstIndex = ClientProbe->Accesses.IndexOfByPredicate([](const FPredictedTransformAccess& Access) { return Access.Target == EPredictedTransformTarget::LateRead; });
		const FPredictedTransformAccess& First = ClientProbe->Accesses[FirstIndex];
		const FPredictedTransformAccess* ForwardBefore = nullptr;
		for (int32 Index = FirstIndex - 1; Index >= 0 && ForwardBefore == nullptr; --Index)
		{
			if (!ClientProbe->Accesses[Index].bResimulating)
			{
				ForwardBefore = &ClientProbe->Accesses[Index];
			}
		}
		if (!TestTrue(FString::Printf(TEXT("the first read of the late target (frame %llu) ran in a rewind, behind the forward run recorded before it (frame %llu)\n%s"),
			(unsigned long long)First.Frame, (unsigned long long)(ForwardBefore != nullptr ? ForwardBefore->Frame : 0), *ClientProbe->Dump()), ForwardBefore != nullptr && First.Frame < ForwardBefore->Frame))
		{
			return false;
		}
		ClientProbe->bLateReadTargetInForwardRuns = true;
		return true;
	}

	// Seconds between two client frames: the variable frame records each frame's dt.
	// A Fixed Tick frame is one physics step.
	static double SecondsBetweenFrames(const UCadenceStateCacheSubsystem& StateCache, UWorld* ClientWorld, uint64 From, uint64 To)
	{
		if (!UCadenceSubsystem::IsVariableFrame(ClientWorld))
		{
			return static_cast<double>(To - From) * UCadenceSubsystem::GetPhysicsStepSeconds(ClientWorld);
		}
		double Seconds = 0.0;
		for (uint64 Frame = From + 1; Frame <= To; ++Frame)
		{
			const FCadenceFrameMeta* Meta = StateCache.FindFrameMeta(Frame);
			Seconds += Meta != nullptr ? Meta->FrameDt : 0.0;
		}
		return Seconds;
	}

	// How far the client's head runs ahead of the newest server state landed for Target,
	// in seconds: the time the client predicts ahead of the server so its inputs reach it in time.
	// Unset while nothing landed.
	TOptional<double> LeadSecondsOf(const verse::transform_component* Target) const
	{
		UWorld* ClientWorld = Fixture.ClientContext.World;
		const UCadenceStateCacheSubsystem* StateCache = UCadenceStateCacheSubsystem::GetActiveFor(ClientWorld);
		const uint64 Head = UCadenceSubsystem::GetCadenceFrameNumber(ClientWorld);
		for (uint64 Frame = Head; StateCache != nullptr && Frame > 0 && Head - Frame < static_cast<uint64>(UE::Cadence::HistoryFrames); --Frame)
		{
			FCadenceAuthoritativeSlot Slot;
			if (StateCache->ReadAuthoritativeSlot(Target, Frame, Slot) && Slot.bSummaryAuthoritative)
			{
				return SecondsBetweenFrames(*StateCache, ClientWorld, Frame, Head);
			}
		}
		return TOptional<double>();
	}

	// Dips in the client's replayed reads of Target from access index From on, a pass being consecutive replayed reads:
	// a replayed read lower than the one before it in the same pass.
	// A server-driven target only moves forward, so a dip is state older than the previous read's.
	// OutClimbingPasses counts the passes whose reads rose at least once, Summary names the first dips.
	int32 CountReplayedDips(EPredictedTransformTarget Target, int32 From, int32& OutClimbingPasses, FString& Summary) const
	{
		int32 Dips = 0;
		OutClimbingPasses = 0;
		bool bClimbed = false;
		TOptional<double> Previous;
		for (int32 Index = From; Index < ClientProbe->Accesses.Num(); ++Index)
		{
			const FPredictedTransformAccess& Access = ClientProbe->Accesses[Index];
			if (Access.Target != Target)
			{
				continue;
			}
			if (!Access.bResimulating)
			{
				OutClimbingPasses += bClimbed ? 1 : 0;
				bClimbed = false;
				Previous.Reset();
				continue;
			}
			if (Previous.IsSet())
			{
				if (Access.X < Previous.GetValue() - 0.01)
				{
					++Dips;
					if (Dips <= 6)
					{
						Summary += FString::Printf(TEXT(" [frame %llu: %.1f after %.1f]"), (unsigned long long)Access.Frame, Access.X, Previous.GetValue());
					}
				}
				else if (Access.X > Previous.GetValue() + 0.01)
				{
					bClimbed = true;
				}
			}
			Previous = Access.X;
		}
		OutClimbingPasses += bClimbed ? 1 : 0;
		return Dips;
	}

	// The resimulations the client probe recorded for Target from access index From on,
	// each one starting at the first replayed access after a forward one.
	TArray<FResimPass> ResimPasses(EPredictedTransformTarget Target, int32 From) const
	{
		TArray<FResimPass> Passes;
		TOptional<double> LastForwardX;
		bool bPreviousResimulating = false;
		bool bPassOpen = false;
		for (int32 Index = 0; Index < ClientProbe->Accesses.Num(); ++Index)
		{
			const FPredictedTransformAccess& Access = ClientProbe->Accesses[Index];
			if (Access.Target != Target)
			{
				continue;
			}
			if (!Access.bResimulating)
			{
				LastForwardX = Access.X;
				bPassOpen = false;
			}
			else if (Index >= From && LastForwardX.IsSet())
			{
				if (!bPreviousResimulating)
				{
					Passes.Add(FResimPass{ Access.Frame, Access.X, Access.X, LastForwardX.GetValue(), 0, 0.0 });
					bPassOpen = true;
				}
				if (bPassOpen)
				{
					FResimPass& Pass = Passes.Last();
					Pass.LastReplayedX = Access.X;
					Pass.ReplayedSeconds += Access.DeltaTime;
					++Pass.ReplayedRuns;
				}
			}
			bPreviousResimulating = Access.bResimulating;
		}
		return Passes;
	}

	// Counts the passes whose first replayed X is not below the head, Strictly, or is past it.
	// Fills Summary with the first offending pass.
	int32 CountPassesNotBehindHead(const TArray<FResimPass>& Passes, bool bStrictly, FString& Summary) const
	{
		int32 Count = 0;
		for (const FResimPass& Pass : Passes)
		{
			const bool bBehind = bStrictly ? (Pass.FirstReplayedX < Pass.LastForwardX) : (Pass.FirstReplayedX <= Pass.LastForwardX + UE_DOUBLE_KINDA_SMALL_NUMBER);
			if (!bBehind)
			{
				if (Count == 0)
				{
					Summary = FString::Printf(TEXT("first offending pass: replayed %.1f at frame %llu, head %.1f"), Pass.FirstReplayedX, (unsigned long long)Pass.Frame, Pass.LastForwardX);
				}
				++Count;
			}
		}
		return Count;
	}

	// ServerEntity moves at ServerSpeedX by the server clock while the probe reads Target.
	// The target's server states land behind the head by the client's lead,
	// and the resimulations the model has of its own rewind no deeper than the newest of them,
	// so a replay never holds an older landing of its own accord.
	// The late correction, landing HistorySeconds behind the newest landed state,
	// is what puts landed history inside the replay window in both models.
	// A replay reaching behind the landings reads the target's history:
	// its first read is the position landed at the rewind slot, below the newest one the head shows by
	// that history's worth of the server's motion, and its reads climb through the landed frames back to the head.
	// A landing for a frame no prediction wrote is applied at head
	// and judged by nothing, so no replay starts above the head.
	void CheckReplayedReadsStartBehindHead(EPredictedTransformTarget Target, verse::entity* ServerEntity, const verse::transform_component* ClientMover)
	{
		StartMoving(ServerEntity, ClientMover);
		// Settle: the registration a read should cause and a ring filled behind it, the target moving all along.
		ObserveForSeconds(RegistrationSeconds);
		const int32 From = ClientProbe->Accesses.Num();
		ObserveForSeconds(ObservationSeconds);
		CheckReadPasses(Target, From);
	}

	// The read expectations over the resimulations recorded for Target from access index From on.
	// The info line lists them all.
	void CheckReadPasses(EPredictedTransformTarget Target, int32 From)
	{
		const TArray<FResimPass> Passes = ResimPasses(Target, From);
		const double Tolerance = ServerSpeedX * ToleranceSeconds;
		int32 AboveHead = 0;
		int32 NotBackAtHead = 0;
		const FResimPass* Deepest = nullptr;
		FString Summary;
		FString PassSummary;
		for (const FResimPass& Pass : Passes)
		{
			const double Depth = Pass.LastForwardX - Pass.FirstReplayedX;
			const bool bAbove = Depth < -Tolerance;
			const bool bNotBack = Depth > Tolerance && FMath::Abs(Pass.LastReplayedX - Pass.LastForwardX) > Tolerance;
			AboveHead += bAbove ? 1 : 0;
			NotBackAtHead += bNotBack ? 1 : 0;
			if (Summary.IsEmpty() && (bAbove || bNotBack))
			{
				Summary = FString::Printf(TEXT("first offending pass: frame %llu, %d runs over %.3f s, head %.1f, replayed %.1f to %.1f"), (unsigned long long)Pass.Frame, Pass.ReplayedRuns, Pass.ReplayedSeconds, Pass.LastForwardX, Pass.FirstReplayedX, Pass.LastReplayedX);
			}
			if (Deepest == nullptr || Depth > Deepest->LastForwardX - Deepest->FirstReplayedX)
			{
				Deepest = &Pass;
			}
			if (PassSummary.Len() < 900)
			{
				PassSummary += FString::Printf(TEXT(" [frame %llu, %d runs over %.3f s: head %.1f, replayed %.1f to %.1f]"), (unsigned long long)Pass.Frame, Pass.ReplayedRuns, Pass.ReplayedSeconds, Pass.LastForwardX, Pass.FirstReplayedX, Pass.LastReplayedX);
			}
		}
		const double DeepestSeconds = Deepest != nullptr ? (Deepest->LastForwardX - Deepest->FirstReplayedX) / ServerSpeedX : 0.0;
		AddInfo(FString::Printf(TEXT("%d resimulations in %.1f s; the client's head leads the target's newest landed state by %.3f s; the deepest replay starts %.3f s of the server's motion below the head, the corrections landing %.2f s behind the newest landing; passes:%s"),
			Passes.Num(), ObservationSeconds, LastLeadSeconds.Get(0.0), DeepestSeconds, HistorySeconds, *PassSummary));

		TestTrue(FString::Printf(TEXT("at least one resimulation replayed the target within %.1f s\n%s"), ObservationSeconds, *ClientProbe->Dump()), Passes.Num() >= 1);
		TestEqual(FString::Printf(TEXT("no replay starts its reads above the head (within %.0f units): %d did; %s\n%s"), Tolerance, AboveHead, *Summary, *ClientProbe->Dump()), AboveHead, 0);
		TestTrue(FString::Printf(TEXT("the deepest replay reads the %.2f s of landed history the correction reached behind the newest landing, within %.2f s; got %.3f s with the head leading by %.3f s\n%s"), HistorySeconds, ToleranceSeconds, DeepestSeconds, LastLeadSeconds.Get(0.0), *ClientProbe->Dump()),
			FMath::Abs(DeepestSeconds - HistorySeconds) <= ToleranceSeconds);
		TestEqual(FString::Printf(TEXT("every replay that starts below the head climbs back to it through the landed frames: %d ended more than %.0f units away; %s\n%s"), NotBackAtHead, Tolerance, *Summary, *ClientProbe->Dump()), NotBackAtHead, 0);
	}

	void TearDownWorlds()
	{
		ServerProbeEntity = nullptr;
		ClientProbe = nullptr;
		ServerRead = nullptr;
		ServerWrite = nullptr;
		ServerUnreplicatedWrite = nullptr;
		ServerDescendantParent = nullptr;
		ServerDescendant = nullptr;
		ClientRead = nullptr;
		ClientWrite = nullptr;
		ClientUnreplicatedWrite = nullptr;
		ClientDescendantParent = nullptr;
		ClientDescendant = nullptr;
		ServerLateRead = nullptr;
		ClientLateRead = nullptr;
		ServerProbe = nullptr;
		ServerOriginRead = nullptr;
		ServerOrigin = nullptr;
		ClientOriginRead = nullptr;
		ClientOrigin = nullptr;
		ServerOneShotWrite = nullptr;
		ClientOneShotWrite = nullptr;
		ServerNoTransform = nullptr;
		ClientNoTransform = nullptr;
		ServerOriginWrite = nullptr;
		ClientOriginWrite = nullptr;
		ServerIdentityOrigin = nullptr;
		ClientIdentityOrigin = nullptr;
		ServerScaleWrite = nullptr;
		ClientScaleWrite = nullptr;
		if (ResimReportHandle.IsValid())
		{
			UE::Cadence::Reports::OnResim().Remove(ResimReportHandle);
			ResimReportHandle.Reset();
		}
		if (CorrectionReportHandle.IsValid())
		{
			UE::Cadence::Reports::OnCorrection().Remove(CorrectionReportHandle);
			CorrectionReportHandle.Reset();
		}
		Mover = FServerMover();
		LocalMover = FLocalMover();
		TearDownFixture(SetupNetTests);
	}

END_DEFINE_CADENCE_SPEC(FPredictedTransformAccessTests)

void FPredictedTransformAccessTests::Define()
{
	AfterEach([this]()
	{
		TearDownWorlds();
	});

	DefineForEachCadenceMode([this]()
	{
		It("read registers the entity", [this]()
		{
			if (!SetUpWorlds(EProbeWorlds::None))
			{
				return;
			}
			const bool bTracked = TickUntilWithin([this]() { return IsTrackedOnClient(ClientRead); }, RegistrationSeconds);
			TestTrue(FString::Printf(TEXT("the client tracks the read target within %.1f s of the first predicted read\n%s"), RegistrationSeconds, *ClientProbe->Dump()), bTracked);
		});

		It("write registers the entity", [this]()
		{
			if (!SetUpWorlds(EProbeWorlds::WriteTargets))
			{
				return;
			}
			const bool bTracked = TickUntilWithin([this]() { return IsTrackedOnClient(ClientWrite) && IsTrackedOnClient(ClientUnreplicatedWrite); }, RegistrationSeconds);
			TestTrue(FString::Printf(TEXT("the client tracks both write targets within %.1f s of the first predicted write (replicated %s, unreplicated %s)\n%s"), RegistrationSeconds,
				IsTrackedOnClient(ClientWrite) ? TEXT("tracked") : TEXT("untracked"), IsTrackedOnClient(ClientUnreplicatedWrite) ? TEXT("tracked") : TEXT("untracked"), *ClientProbe->Dump()), bTracked);
		});

		// The handler moves the write target through a C++ native, read and write both through the Scene Graph API,
		// so nothing passes through the Verse extensions: a write on behalf of <predicts> code registers the target all the same.
		It("native write registers the entity", [this]()
		{
			if (!SetUpWorlds(EProbeWorlds::WriteTargets | EProbeWorlds::NativeWrites))
			{
				return;
			}
			const int32 NativeWrites = ClientProbe->CountAccesses(EPredictedTransformTarget::NativeWrite, /*bResimulating*/ false);
			TestTrue(FString::Printf(TEXT("the client wrote the target natively: %d native writes\n%s"), NativeWrites, *ClientProbe->Dump()), NativeWrites > 0);
			const bool bTracked = TickUntilWithin([this]() { return IsTrackedOnClient(ClientWrite); }, RegistrationSeconds);
			TestTrue(FString::Printf(TEXT("the client tracks the write target within %.1f s of the first native predicted write\n%s"), RegistrationSeconds, *ClientProbe->Dump()), bTracked);
		});

		// The server's run adds the component and writes it, as any write does.
		// A client prediction can't add a component the server will also add and replicate,
		// so the client refuses with a runtime error and keeps the component replication brings.
		// The error trips the client's predicts circuit breaker, so the handler's reads stop: a warning would not stop them.
		It("predicted write adds no transform component", [this]()
		{
			using namespace UE::CadenceSceneGraphTests::PredictedTransformTargets;
			if (!SetUpWorlds(EProbeWorlds::NoTransformTarget))
			{
				return;
			}
			AddExpectedError(TEXT("can't add a transform component"), EAutomationExpectedErrorFlags::Contains, 0);
			const int32 ClientReadsBefore = ClientProbe->CountAccesses(EPredictedTransformTarget::Read, /*bResimulating*/ false) + ClientProbe->CountAccesses(EPredictedTransformTarget::Read, /*bResimulating*/ true);
			ServerProbe->bNoTransformTargetExposed = true;
			ClientProbe->bNoTransformTargetExposed = true;
			const bool bServerWrote = TickUntilWithin([this]() { return ServerNoTransform->GetComponentByType<verse::transform_component>() != nullptr; }, RegistrationSeconds);
			if (!TestTrue(FString::Printf(TEXT("the server's write gave its entity a transform component within %.1f s of exposing the target\n%s"), RegistrationSeconds, *ServerProbe->Dump()), bServerWrote))
			{
				return;
			}
			verse::transform_component* ServerTransform = ServerNoTransform->GetComponentByType<verse::transform_component>();
			const double ServerX = ServerTransform->GetGlobalFTransform().GetLocation().X;
			TestTrue(FString::Printf(TEXT("the server's write landed: the entity sits at X %.0f, got %.1f"), NoTransformWriteX, ServerX), FMath::IsNearlyEqual(ServerX, NoTransformWriteX, 1.0));

			// Replication brings the server's component to the client, which must not have one of its own already.
			const bool bReplicated = TickUntilWithin([this, ServerTransform]() { return Fixture.TestWorld->FindReplicatedObjectOnClient(ServerTransform, Fixture.ClientId) != nullptr; }, RegistrationSeconds);
			verse::transform_component* ReplicatedTransform = Fixture.TestWorld->FindReplicatedObjectOnClient(ServerTransform, Fixture.ClientId);
			verse::transform_component* ClientTransform = ClientNoTransform->GetComponentByType<verse::transform_component>();
			TestTrue(FString::Printf(TEXT("the server's transform component replicated to the client within %.1f s"), RegistrationSeconds), bReplicated);
			TestTrue(TEXT("the client entity's transform component is the replicated one, not one its prediction added"), ClientTransform != nullptr && ClientTransform == ReplicatedTransform);
			const int32 ClientWrites = ClientProbe->CountAccesses(EPredictedTransformTarget::NoTransformWrite, /*bResimulating*/ false) + ClientProbe->CountAccesses(EPredictedTransformTarget::NoTransformWrite, /*bResimulating*/ true);
			TestEqual(FString::Printf(TEXT("the client recorded no write to the target, its run unwound by the runtime error: %d recorded\n%s"), ClientWrites, *ClientProbe->Dump()), ClientWrites, 0);
			const int32 ClientReads = ClientProbe->CountAccesses(EPredictedTransformTarget::Read, /*bResimulating*/ false) + ClientProbe->CountAccesses(EPredictedTransformTarget::Read, /*bResimulating*/ true) - ClientReadsBefore;
			TestTrue(FString::Printf(TEXT("the client ran its handler at most once after the target was exposed, its circuit breaker tripped at the refused write: %d runs\n%s"), ClientReads, *ClientProbe->Dump()), ClientReads <= 1);
		});

		// Under TransformAdd 0 the client's write adds the component, as the server's does.
		// That write is the component's first predicted one, made before the component is in its entity,
		// so the add registers it once it is: the replay must restore what the prediction created.
		It("predicted write adds a tracked transform component under policy 0", [this]()
		{
			using namespace UE::CadenceSceneGraphTests::PredictedTransformTargets;
			if (!SetUpWorlds(EProbeWorlds::NoTransformTarget))
			{
				return;
			}
			Fixture.CVars.SetInt(TEXT("SceneGraph.Predicts.TransformAdd"), 0);
			ServerProbe->bNoTransformTargetExposed = true;
			ClientProbe->bNoTransformTargetExposed = true;
			const bool bClientWrote = TickUntilWithin([this]() { return ClientProbe->CountAccesses(EPredictedTransformTarget::NoTransformWrite, /*bResimulating*/ false) > 0; }, RegistrationSeconds);
			if (!TestTrue(FString::Printf(TEXT("the client's handler wrote the target within %.1f s of exposing it\n%s"), RegistrationSeconds, *ClientProbe->Dump()), bClientWrote))
			{
				return;
			}
			const verse::transform_component* ClientTransform = ClientNoTransform->GetComponentByType<verse::transform_component>();
			if (!TestNotNull(TEXT("the client's write gave its entity a transform component"), ClientTransform))
			{
				return;
			}
			const double ClientX = ClientTransform->GetGlobalFTransform().GetLocation().X;
			TestTrue(FString::Printf(TEXT("the client's write landed: the entity sits at X %.0f, got %.1f"), NoTransformWriteX, ClientX), FMath::IsNearlyEqual(ClientX, NoTransformWriteX, 1.0));
			const bool bTracked = TickUntilWithin([this, ClientTransform]() { return IsTrackedOnClient(ClientTransform); }, RegistrationSeconds);
			TestTrue(FString::Printf(TEXT("the client tracks the component its write added within %.1f s\n%s"), RegistrationSeconds, *ClientProbe->Dump()), bTracked);
		});

		// A child without a transform component under an origin-based parent,
		// written on the client where the add policy lets the write add one:
		// the component the write adds composes over that parent, so it is origin-based from its first write,
		// and the origin-write policy judges it by its parent before the component exists.
		// Reads are let through here, so only the write gate can refuse.
		// The client goes first, with no component anywhere yet, so the write it refuses is the one that would add it.
		// The server, where nothing is refused, then adds the component and replicates it.
		It("origin write refused where it adds the component", [this]()
		{
			using namespace UE::CadenceSceneGraphTests::PredictedTransformTargets;
			if (!SetUpWorlds(EProbeWorlds::NoTransformUnderOrigin | EProbeWorlds::IdentityOrigin))
			{
				return;
			}
			// The policies before the origin: the handler's descendant read runs under it from the moment it lands.
			Fixture.CVars.SetInt(TEXT("SceneGraph.Predicts.TransformAdd"), 0);
			Fixture.CVars.SetInt(TEXT("SceneGraph.Predicts.OriginTransformRead"), 0);
			AddExpectedError(TEXT("can't write the transform"), EAutomationExpectedErrorFlags::Contains, 0);
			if (!GiveDescendantParentTheIdentityOrigin())
			{
				return;
			}
			// The client first, no component anywhere yet: the write it refuses is the one that would add the component.
			const int32 ClientRunsBefore = ClientProbe->CountAccesses(EPredictedTransformTarget::Read, /*bResimulating*/ false) + ClientProbe->CountAccesses(EPredictedTransformTarget::Read, /*bResimulating*/ true);
			ClientProbe->OriginWriteEntity = ClientNoTransform;
			const bool bClientRan = TickUntilWithin([this, ClientRunsBefore]() { return ClientProbe->CountAccesses(EPredictedTransformTarget::Read, /*bResimulating*/ false) + ClientProbe->CountAccesses(EPredictedTransformTarget::Read, /*bResimulating*/ true) > ClientRunsBefore; }, RegistrationSeconds);
			if (!TestTrue(FString::Printf(TEXT("the client's handler ran within %.1f s of exposing the child to it\n%s"), RegistrationSeconds, *ClientProbe->Dump()), bClientRan))
			{
				return;
			}
			TickForSeconds(ObservationSeconds);
			const int32 ClientRuns = ClientProbe->CountAccesses(EPredictedTransformTarget::Read, /*bResimulating*/ false) + ClientProbe->CountAccesses(EPredictedTransformTarget::Read, /*bResimulating*/ true) - ClientRunsBefore;
			TestTrue(FString::Printf(TEXT("the client ran its handler at most once after the child was exposed, its circuit breaker tripped at the refused write: %d runs\n%s"), ClientRuns, *ClientProbe->Dump()), ClientRuns <= 1);
			TestNull(TEXT("the client's prediction added no transform component to the child under the origin-based parent"), ClientNoTransform->GetComponentByType<verse::transform_component>());
			const int32 ClientWrites = ClientProbe->CountAccesses(EPredictedTransformTarget::OriginWrite, /*bResimulating*/ false) + ClientProbe->CountAccesses(EPredictedTransformTarget::OriginWrite, /*bResimulating*/ true);
			TestEqual(FString::Printf(TEXT("the client recorded no write to the child under the origin-based parent, its run unwound by the runtime error: %d recorded\n%s"), ClientWrites, *ClientProbe->Dump()), ClientWrites, 0);

			// The server, where nothing is refused, adds the component and replicates it to the client.
			ServerProbe->OriginWriteEntity = ServerNoTransform;
			const bool bServerWrote = TickUntilWithin([this]() { return ServerNoTransform->GetComponentByType<verse::transform_component>() != nullptr; }, RegistrationSeconds);
			if (!TestTrue(FString::Printf(TEXT("the server's write gave the child a transform component within %.1f s of exposing it\n%s"), RegistrationSeconds, *ServerProbe->Dump()), bServerWrote))
			{
				return;
			}
			verse::transform_component* ServerTransform = ServerNoTransform->GetComponentByType<verse::transform_component>();
			const FVector ServerLocation = ServerTransform->GetGlobalFTransform().GetLocation();
			TestTrue(FString::Printf(TEXT("the server's write landed at the asked global X %.0f; got %s"), OriginWriteX, *ServerLocation.ToString()), ServerLocation.Equals(FVector(OriginWriteX, 0.0, 0.0), 1.0));
			const bool bReplicated = TickUntilWithin([this, ServerTransform]() { return Fixture.TestWorld->FindReplicatedObjectOnClient(ServerTransform, Fixture.ClientId) != nullptr; }, RegistrationSeconds);
			verse::transform_component* ReplicatedTransform = Fixture.TestWorld->FindReplicatedObjectOnClient(ServerTransform, Fixture.ClientId);
			verse::transform_component* ClientTransform = ClientNoTransform->GetComponentByType<verse::transform_component>();
			TestTrue(FString::Printf(TEXT("the server's transform component replicated to the client within %.1f s"), RegistrationSeconds), bReplicated);
			TestTrue(TEXT("the client child's transform component is the replicated one, not one its prediction added under the origin-based parent"), ClientTransform != nullptr && ClientTransform == ReplicatedTransform);
		});

		// The same write with every policy letting it through and reads under an origin answering the identity:
		// the local of the component the write adds is derived against the parent's global by the graph's own read,
		// no <predicts> read of the parent, so the child sits where the write asked.
		// The client alone writes, so no server component replicates in to stand in for the prediction's own.
		It("global write composes over an origin-based parent", [this]()
		{
			using namespace UE::CadenceSceneGraphTests::PredictedTransformTargets;
			if (!SetUpWorlds(EProbeWorlds::NoTransformUnderOrigin | EProbeWorlds::IdentityOrigin))
			{
				return;
			}
			// The policies before the origin: the handler's descendant read runs under it from the moment it lands.
			Fixture.CVars.SetInt(TEXT("SceneGraph.Predicts.TransformAdd"), 0);
			Fixture.CVars.SetInt(TEXT("SceneGraph.Predicts.OriginTransformWrite"), 0);
			Fixture.CVars.SetInt(TEXT("SceneGraph.Predicts.OriginTransformRead"), 2);
			if (!GiveDescendantParentTheIdentityOrigin())
			{
				return;
			}
			ClientProbe->OriginWriteEntity = ClientNoTransform;
			const bool bClientWrote = TickUntilWithin([this]() { return ClientProbe->CountAccesses(EPredictedTransformTarget::OriginWrite, /*bResimulating*/ false) > 0; }, RegistrationSeconds);
			if (!TestTrue(FString::Printf(TEXT("the client's handler wrote the child within %.1f s of exposing it\n%s"), RegistrationSeconds, *ClientProbe->Dump()), bClientWrote))
			{
				return;
			}
			const verse::transform_component* ClientTransform = ClientNoTransform->GetComponentByType<verse::transform_component>();
			ENTITY_TEST_NOT_NULL(TEXT("the client's write gave the child a transform component"), ClientTransform);
			const FVector Asked(OriginWriteX, 0.0, 0.0);
			const FVector ClientLocation = ClientTransform->GetGlobalFTransform().GetLocation();
			TestTrue(FString::Printf(TEXT("the client's write put the child at the asked global %s, its local derived against the origin-based parent at Y %.0f; got %s"), *Asked.ToString(), DescendantParentY, *ClientLocation.ToString()), ClientLocation.Equals(Asked, 1.0));
		});

		// The handler reads the descendant's global and never touches its parent, whose motion the global depends on.
		It("descendant read registers the ancestors", [this]()
		{
			if (!SetUpWorlds(EProbeWorlds::None))
			{
				return;
			}
			const bool bTracked = TickUntilWithin([this]() { return IsTrackedOnClient(ClientDescendant) && IsTrackedOnClient(ClientDescendantParent); }, RegistrationSeconds);
			TestTrue(FString::Printf(TEXT("the client tracks the descendant and its parent within %.1f s of the first predicted global read (descendant %s, parent %s)\n%s"), RegistrationSeconds,
				IsTrackedOnClient(ClientDescendant) ? TEXT("tracked") : TEXT("untracked"), IsTrackedOnClient(ClientDescendantParent) ? TEXT("tracked") : TEXT("untracked"), *ClientProbe->Dump()), bTracked);
		});

		It("replayed read starts behind the head", [this]()
		{
			if (!SetUpWorlds(EProbeWorlds::None))
			{
				return;
			}
			CheckReplayedReadsStartBehindHead(EPredictedTransformTarget::Read, ServerRead, ClientRead);
		});

		// The parent moves.
		// The handler reads the descendant's global, which follows it, and never touches the parent.
		It("replayed descendant read behind head", [this]()
		{
			if (!SetUpWorlds(EProbeWorlds::None))
			{
				return;
			}
			CheckReplayedReadsStartBehindHead(EPredictedTransformTarget::DescendantRead, ServerDescendantParent, ClientDescendantParent);
		});

		// A target predicted code first touches inside a replay: the replayed read registers it
		// as a forward one would, at the next tracked-object sync.
		It("first replayed read registers the entity", [this]()
		{
			int32 GateOpened = 0;
			if (!SetUpWorlds(EProbeWorlds::None) || !OpenLateReadTargetInAReplay(GateOpened))
			{
				return;
			}
			const bool bTracked = ObserveUntilWithin([this]() { return IsTrackedOnClient(ClientLateRead); }, RegistrationSeconds);
			TestTrue(FString::Printf(TEXT("the client tracks the late target within %.1f s of its first replayed read\n%s"), RegistrationSeconds, *ClientProbe->Dump()), bTracked);
		});

		// Once tracked, the late target's ring fills behind the newest landing like any other's
		// and replays read its landed history.
		// The replays before that, which the info line lists first, find no history for it.
		It("entity tracked in replay replays history", [this]()
		{
			int32 GateOpened = 0;
			if (!SetUpWorlds(EProbeWorlds::None) || !OpenLateReadTargetInAReplay(GateOpened))
			{
				return;
			}
			ObserveForSeconds(ObservationSeconds);
			CheckReadPasses(EPredictedTransformTarget::LateRead, GateOpened);
		});

		// The handler reads the origin read target's global,
		// which follows the origin entity, a sibling the handler never touches.
		// Under policy 0 a client may read a transform that follows an origin,
		// the one policy where the origin link still rewinds.
		// The spec exposes the target once the worlds are up.
		It("read registers the origin", [this]()
		{
			if (!SetUpWorlds(EProbeWorlds::None))
			{
				return;
			}
			Fixture.CVars.SetInt(TEXT("SceneGraph.Predicts.OriginTransformRead"), 0);
			ExposeOriginRead();
			const bool bTracked = TickUntilWithin([this]() { return IsTrackedOnClient(ClientOriginRead) && IsTrackedOnClient(ClientOrigin); }, RegistrationSeconds);
			TestTrue(FString::Printf(TEXT("the client tracks the origin read target and its origin within %.1f s of the first predicted global read (target %s, origin %s)\n%s"), RegistrationSeconds,
				IsTrackedOnClient(ClientOriginRead) ? TEXT("tracked") : TEXT("untracked"), IsTrackedOnClient(ClientOrigin) ? TEXT("tracked") : TEXT("untracked"), *ClientProbe->Dump()), bTracked);
		});

		// The origin entity moves.
		// The handler reads the origin read target's global, which follows it,
		// under policy 0 and once the spec exposes the target.
		It("replayed read follows a moving origin", [this]()
		{
			if (!SetUpWorlds(EProbeWorlds::None))
			{
				return;
			}
			Fixture.CVars.SetInt(TEXT("SceneGraph.Predicts.OriginTransformRead"), 0);
			ExposeOriginRead();
			CheckReplayedReadsStartBehindHead(EPredictedTransformTarget::OriginRead, ServerOrigin, ClientOrigin);
		});

		// The server closes the chain on itself: the origin entity's global follows the origin read target,
		// whose global follows the origin entity.
		// Nothing refuses that at runtime and the engine survives it in its transform reevaluation.
		// The client's predicted read must end its walk up the chain as well,
		// with the handler still running and both entities tracked, under policy 0 and once the spec exposes the target.
		It("origin loop ends the walk", [this]()
		{
			if (!SetUpWorlds(EProbeWorlds::None))
			{
				return;
			}
			Fixture.CVars.SetInt(TEXT("SceneGraph.Predicts.OriginTransformRead"), 0);
			ExposeOriginRead();
			CallOn(Fixture.ServerContext.World, [this]()
			{
				ServerProbe->SetOriginEntity(verse::FExecutionContext::GetActiveContext(), TNonNullPtr<verse::entity>(ServerOrigin), TNonNullPtr<verse::entity>(ServerOriginRead));
			});
			const bool bLooped = TickUntilWithin([this]() { return verse::transform_component::GetOriginParentEntity(ClientOrigin->GetEntity()) == ClientOriginRead->GetEntity(); }, MaxSetupSeconds);
			if (!TestTrue(FString::Printf(TEXT("the origin loop landed on the client within %.0f s"), MaxSetupSeconds), bLooped))
			{
				return;
			}
			const int32 ReadsBefore = ClientProbe->CountAccesses(EPredictedTransformTarget::OriginRead, /*bResimulating*/ false);
			TickForSeconds(RegistrationSeconds);
			TestTrue(FString::Printf(TEXT("the client kept reading the origin read target under the loop over %.1f s\n%s"), RegistrationSeconds, *ClientProbe->Dump()),
				ClientProbe->CountAccesses(EPredictedTransformTarget::OriginRead, /*bResimulating*/ false) > ReadsBefore);
			TestTrue(FString::Printf(TEXT("the client tracks the origin read target and its origin under the loop (target %s, origin %s)"),
				IsTrackedOnClient(ClientOriginRead) ? TEXT("tracked") : TEXT("untracked"), IsTrackedOnClient(ClientOrigin) ? TEXT("tracked") : TEXT("untracked")),
				IsTrackedOnClient(ClientOriginRead) && IsTrackedOnClient(ClientOrigin));
		});

		// A transform something outside Scene Graph drives, a pawn root under its movement component say,
		// has its predicts-writes bit cleared by whatever drives it.
		// At the default policy a client <predicts> write to it raises a runtime error, which unwinds the run
		// before the handler records the write, while the server, where nothing is refused, keeps writing.
		// The error trips the client's predicts circuit breaker, so the handler's reads stop: a warning would not stop them.
		It("driven write is refused", [this]()
		{
			if (!SetUpWorlds(EProbeWorlds::WriteTargets))
			{
				return;
			}
			AddExpectedError(TEXT("can't write the transform"), EAutomationExpectedErrorFlags::Contains, 0);
			ClientWrite->SetAllowPredictsWrites(false);
			const int32 ClientReadsBefore = ClientProbe->CountAccesses(EPredictedTransformTarget::Read, /*bResimulating*/ false) + ClientProbe->CountAccesses(EPredictedTransformTarget::Read, /*bResimulating*/ true);
			const int32 ClientWritesBefore = ClientProbe->CountAccesses(EPredictedTransformTarget::Write, /*bResimulating*/ false) + ClientProbe->CountAccesses(EPredictedTransformTarget::Write, /*bResimulating*/ true);
			const int32 ServerWritesBefore = ServerProbe->CountAccesses(EPredictedTransformTarget::Write, /*bResimulating*/ false);
			TickForSeconds(ObservationSeconds);
			const int32 ClientWrites = ClientProbe->CountAccesses(EPredictedTransformTarget::Write, /*bResimulating*/ false) + ClientProbe->CountAccesses(EPredictedTransformTarget::Write, /*bResimulating*/ true) - ClientWritesBefore;
			const int32 ServerWrites = ServerProbe->CountAccesses(EPredictedTransformTarget::Write, /*bResimulating*/ false) - ServerWritesBefore;
			TestTrue(FString::Printf(TEXT("the server kept writing the driven target over %.1f s: %d writes"), ObservationSeconds, ServerWrites), ServerWrites > 0);
			TestEqual(FString::Printf(TEXT("the client recorded no write to the driven target after its bit was cleared, its run unwound by the runtime error: %d recorded\n%s"), ClientWrites, *ClientProbe->Dump()), ClientWrites, 0);
			const int32 ClientReads = ClientProbe->CountAccesses(EPredictedTransformTarget::Read, /*bResimulating*/ false) + ClientProbe->CountAccesses(EPredictedTransformTarget::Read, /*bResimulating*/ true) - ClientReadsBefore;
			TestTrue(FString::Printf(TEXT("the client ran its handler at most once after the bit was cleared, its circuit breaker tripped at the refused write: %d runs\n%s"), ClientReads, *ClientProbe->Dump()), ClientReads <= 1);
		});

		// Under policy 2 the refused write is skipped with a warning and the run goes on:
		// the handler's write leaves the client's copy where it was, while the server keeps moving its own.
		// At policy 0 the writes land again.
		It("driven write skipped under policy 2", [this]()
		{
			if (!SetUpWorlds(EProbeWorlds::WriteTargets))
			{
				return;
			}
			Fixture.CVars.SetInt(TEXT("SceneGraph.Predicts.DrivenTransformWrite"), 2);
			ClientWrite->SetAllowPredictsWrites(false);
			DrivenForwardWrites = 0;
			DrivenWritesLanded = 0;
			ClientProbe->OnRunEnd = [this](uint64 Frame, bool bResimulating)
			{
				if (bResimulating)
				{
					return;
				}
				// This run's write: the last forward Write access of this frame, recorded as the handler wrote it.
				const FPredictedTransformAccess* Written = nullptr;
				for (int32 Index = ClientProbe->Accesses.Num() - 1; Index >= 0 && Written == nullptr; --Index)
				{
					const FPredictedTransformAccess& Access = ClientProbe->Accesses[Index];
					if (Access.Target == EPredictedTransformTarget::Write && Access.Frame == Frame && !Access.bResimulating)
					{
						Written = &Access;
					}
				}
				if (Written != nullptr)
				{
					++DrivenForwardWrites;
					DrivenWritesLanded += FMath::IsNearlyEqual(ClientWrite->GetGlobalFTransform().GetLocation().X, Written->X, 0.01) ? 1 : 0;
				}
			};
			TickForSeconds(ObservationSeconds);
			AddInfo(FString::Printf(TEXT("%.1f s with the bit cleared: %d forward writes, %d of them landed on the client's copy"), ObservationSeconds, DrivenForwardWrites, DrivenWritesLanded));
			TestTrue(FString::Printf(TEXT("the client handler kept writing the driven target over %.1f s: %d forward writes\n%s"), ObservationSeconds, DrivenForwardWrites, *ClientProbe->Dump()), DrivenForwardWrites > 0);
			TestEqual(FString::Printf(TEXT("no forward write landed on the client's copy of the driven target: %d of %d did\n%s"), DrivenWritesLanded, DrivenForwardWrites, *ClientProbe->Dump()), DrivenWritesLanded, 0);

			Fixture.CVars.SetInt(TEXT("SceneGraph.Predicts.DrivenTransformWrite"), 0);
			DrivenForwardWrites = 0;
			DrivenWritesLanded = 0;
			TickForSeconds(ObservationSeconds);
			ClientProbe->OnRunEnd = nullptr;
			TestTrue(FString::Printf(TEXT("with the policy at 0 every forward write lands on the client's copy again: %d of %d did\n%s"), DrivenWritesLanded, DrivenForwardWrites, *ClientProbe->Dump()), DrivenForwardWrites > 0 && DrivenWritesLanded == DrivenForwardWrites);
		});

		// Under policy 3 the refused write aborts the client's run, so nothing after the write in the handler runs,
		// and the run raises no error: the client keeps running its handler, as the read before the write shows.
		It("driven write aborts the run under policy 3", [this]()
		{
			if (!SetUpWorlds(EProbeWorlds::WriteTargets))
			{
				return;
			}
			Fixture.CVars.SetInt(TEXT("SceneGraph.Predicts.DrivenTransformWrite"), 3);
			ClientWrite->SetAllowPredictsWrites(false);
			const int32 ClientReadsBefore = ClientProbe->CountAccesses(EPredictedTransformTarget::Read, /*bResimulating*/ false);
			const int32 ClientWritesBefore = ClientProbe->CountAccesses(EPredictedTransformTarget::Write, /*bResimulating*/ false) + ClientProbe->CountAccesses(EPredictedTransformTarget::Write, /*bResimulating*/ true);
			const int32 ServerWritesBefore = ServerProbe->CountAccesses(EPredictedTransformTarget::Write, /*bResimulating*/ false);
			TickForSeconds(ObservationSeconds);
			const int32 ClientReads = ClientProbe->CountAccesses(EPredictedTransformTarget::Read, /*bResimulating*/ false) - ClientReadsBefore;
			const int32 ClientWrites = ClientProbe->CountAccesses(EPredictedTransformTarget::Write, /*bResimulating*/ false) + ClientProbe->CountAccesses(EPredictedTransformTarget::Write, /*bResimulating*/ true) - ClientWritesBefore;
			const int32 ServerWrites = ServerProbe->CountAccesses(EPredictedTransformTarget::Write, /*bResimulating*/ false) - ServerWritesBefore;
			TestTrue(FString::Printf(TEXT("the server kept writing the driven target over %.1f s: %d writes"), ObservationSeconds, ServerWrites), ServerWrites > 0);
			TestTrue(FString::Printf(TEXT("the client kept running its handler over %.1f s, no circuit breaker tripped: %d reads"), ObservationSeconds, ClientReads), ClientReads > 0);
			TestEqual(FString::Printf(TEXT("the client recorded no write to the driven target, each run aborted at the write: %d recorded\n%s"), ClientWrites, *ClientProbe->Dump()), ClientWrites, 0);
		});

		// The same refusal when the handler writes through the C++ native and the Scene Graph API:
		// the policy sits in the native setter, where a write on behalf of <predicts> code arrives from any path.
		It("driven native write is refused", [this]()
		{
			if (!SetUpWorlds(EProbeWorlds::WriteTargets | EProbeWorlds::NativeWrites))
			{
				return;
			}
			AddExpectedError(TEXT("can't write the transform"), EAutomationExpectedErrorFlags::Contains, 0);
			ClientWrite->SetAllowPredictsWrites(false);
			const int32 ClientReadsBefore = ClientProbe->CountAccesses(EPredictedTransformTarget::Read, /*bResimulating*/ false) + ClientProbe->CountAccesses(EPredictedTransformTarget::Read, /*bResimulating*/ true);
			const int32 ClientWritesBefore = ClientProbe->CountAccesses(EPredictedTransformTarget::NativeWrite, /*bResimulating*/ false) + ClientProbe->CountAccesses(EPredictedTransformTarget::NativeWrite, /*bResimulating*/ true);
			const int32 ServerWritesBefore = ServerProbe->CountAccesses(EPredictedTransformTarget::NativeWrite, /*bResimulating*/ false);
			TickForSeconds(ObservationSeconds);
			const int32 ClientWrites = ClientProbe->CountAccesses(EPredictedTransformTarget::NativeWrite, /*bResimulating*/ false) + ClientProbe->CountAccesses(EPredictedTransformTarget::NativeWrite, /*bResimulating*/ true) - ClientWritesBefore;
			const int32 ServerWrites = ServerProbe->CountAccesses(EPredictedTransformTarget::NativeWrite, /*bResimulating*/ false) - ServerWritesBefore;
			TestTrue(FString::Printf(TEXT("the server kept writing the driven target natively over %.1f s: %d writes"), ObservationSeconds, ServerWrites), ServerWrites > 0);
			TestEqual(FString::Printf(TEXT("the client recorded no native write to the driven target after its bit was cleared, its run unwound by the runtime error: %d recorded\n%s"), ClientWrites, *ClientProbe->Dump()), ClientWrites, 0);
			const int32 ClientReads = ClientProbe->CountAccesses(EPredictedTransformTarget::Read, /*bResimulating*/ false) + ClientProbe->CountAccesses(EPredictedTransformTarget::Read, /*bResimulating*/ true) - ClientReadsBefore;
			TestTrue(FString::Printf(TEXT("the client ran its handler at most once after the bit was cleared, its circuit breaker tripped at the refused write: %d runs\n%s"), ClientReads, *ClientProbe->Dump()), ClientReads <= 1);
		});

		// A transform that follows an origin: a resimulation never rewinds what the origin follows,
		// so a client <predicts> read of it is wrong by construction,
		// and the default policy raises a Verse runtime error at the read.
		// The server, where nothing is refused, keeps reading it.
		It("origin read is refused", [this]()
		{
			if (!SetUpWorlds(EProbeWorlds::None))
			{
				return;
			}
			AddExpectedError(TEXT("can't read the transform"), EAutomationExpectedErrorFlags::Contains, 0);
			const int32 ClientRunsBefore = ClientProbe->CountAccesses(EPredictedTransformTarget::Read, /*bResimulating*/ false) + ClientProbe->CountAccesses(EPredictedTransformTarget::Read, /*bResimulating*/ true);
			ExposeOriginRead();
			const bool bServerReads = TickUntilWithin([this]() { return ServerProbe->CountAccesses(EPredictedTransformTarget::OriginRead, /*bResimulating*/ false) > 0; }, RegistrationSeconds);
			if (!TestTrue(FString::Printf(TEXT("the server handler read the origin read target within %.1f s of exposing it\n%s"), RegistrationSeconds, *ServerProbe->Dump()), bServerReads))
			{
				return;
			}
			const int32 ServerReadsBefore = ServerProbe->CountAccesses(EPredictedTransformTarget::OriginRead, /*bResimulating*/ false);
			TickForSeconds(ObservationSeconds);
			const int32 ServerReads = ServerProbe->CountAccesses(EPredictedTransformTarget::OriginRead, /*bResimulating*/ false) - ServerReadsBefore;
			const int32 ClientReads = ClientProbe->CountAccesses(EPredictedTransformTarget::OriginRead, /*bResimulating*/ false) + ClientProbe->CountAccesses(EPredictedTransformTarget::OriginRead, /*bResimulating*/ true);
			TestTrue(FString::Printf(TEXT("the server kept reading the origin read target over %.1f s: %d reads"), ObservationSeconds, ServerReads), ServerReads > 0);
			TestEqual(FString::Printf(TEXT("the client recorded no read of the origin read target, its run unwound by the runtime error: %d recorded\n%s"), ClientReads, *ClientProbe->Dump()), ClientReads, 0);
			const int32 ClientRuns = ClientProbe->CountAccesses(EPredictedTransformTarget::Read, /*bResimulating*/ false) + ClientProbe->CountAccesses(EPredictedTransformTarget::Read, /*bResimulating*/ true) - ClientRunsBefore;
			TestTrue(FString::Printf(TEXT("the client ran its handler at most once after the target was exposed, its circuit breaker tripped at the refused read: %d runs\n%s"), ClientRuns, *ClientProbe->Dump()), ClientRuns <= 1);
		});

		// The same refusal for a client <predicts> write to a transform that follows an origin, made without reading it:
		// the server's write lands, the client's run unwinds at the write,
		// and a refused write does not get the target tracked.
		It("origin write is refused", [this]()
		{
			using namespace UE::CadenceSceneGraphTests::PredictedTransformTargets;
			if (!SetUpWorlds(EProbeWorlds::OriginWriteTarget))
			{
				return;
			}
			AddExpectedError(TEXT("can't write the transform"), EAutomationExpectedErrorFlags::Contains, 0);
			const int32 ClientRunsBefore = ClientProbe->CountAccesses(EPredictedTransformTarget::Read, /*bResimulating*/ false) + ClientProbe->CountAccesses(EPredictedTransformTarget::Read, /*bResimulating*/ true);
			ServerProbe->OriginWriteEntity = ServerOriginWrite;
			ClientProbe->OriginWriteEntity = ClientOriginWrite->GetEntity();
			const bool bServerWrote = TickUntilWithin([this]() { return ServerProbe->CountAccesses(EPredictedTransformTarget::OriginWrite, /*bResimulating*/ false) > 0; }, RegistrationSeconds);
			if (!TestTrue(FString::Printf(TEXT("the server handler wrote the origin write target within %.1f s of exposing it\n%s"), RegistrationSeconds, *ServerProbe->Dump()), bServerWrote))
			{
				return;
			}
			const double ServerX = ServerOriginWrite->GetComponentByType<verse::transform_component>()->GetGlobalFTransform().GetLocation().X;
			TestTrue(FString::Printf(TEXT("the server's write landed: the target sits at X %.0f, got %.1f"), OriginWriteX, ServerX), FMath::IsNearlyEqual(ServerX, OriginWriteX, 1.0));
			TickForSeconds(ObservationSeconds);
			const int32 ClientWrites = ClientProbe->CountAccesses(EPredictedTransformTarget::OriginWrite, /*bResimulating*/ false) + ClientProbe->CountAccesses(EPredictedTransformTarget::OriginWrite, /*bResimulating*/ true);
			TestEqual(FString::Printf(TEXT("the client recorded no write to the origin write target, its run unwound by the runtime error: %d recorded\n%s"), ClientWrites, *ClientProbe->Dump()), ClientWrites, 0);
			TestFalse(TEXT("a refused write does not get the origin write target tracked on the client"), IsTrackedOnClient(ClientOriginWrite));
			const int32 ClientRuns = ClientProbe->CountAccesses(EPredictedTransformTarget::Read, /*bResimulating*/ false) + ClientProbe->CountAccesses(EPredictedTransformTarget::Read, /*bResimulating*/ true) - ClientRunsBefore;
			TestTrue(FString::Printf(TEXT("the client ran its handler at most once after the target was exposed, its circuit breaker tripped at the refused write: %d runs\n%s"), ClientRuns, *ClientProbe->Dump()), ClientRuns <= 1);
		});

		// A native read on behalf of <predicts> code, through the Scene Graph API rather than the Verse getter,
		// meets the same gate in the healing getter: the client's run unwinds at the read, the server keeps reading.
		It("native origin read is refused", [this]()
		{
			if (!SetUpWorlds(EProbeWorlds::None))
			{
				return;
			}
			AddExpectedError(TEXT("can't read the transform"), EAutomationExpectedErrorFlags::Contains, 0);
			const int32 ClientRunsBefore = ClientProbe->CountAccesses(EPredictedTransformTarget::Read, /*bResimulating*/ false) + ClientProbe->CountAccesses(EPredictedTransformTarget::Read, /*bResimulating*/ true);
			ServerProbe->bOriginNativeReadExposed = true;
			ClientProbe->bOriginNativeReadExposed = true;
			const bool bServerReads = TickUntilWithin([this]() { return ServerProbe->CountAccesses(EPredictedTransformTarget::OriginNativeRead, /*bResimulating*/ false) > 0; }, RegistrationSeconds);
			if (!TestTrue(FString::Printf(TEXT("the server handler read the origin read target natively within %.1f s of exposing it\n%s"), RegistrationSeconds, *ServerProbe->Dump()), bServerReads))
			{
				return;
			}
			TickForSeconds(ObservationSeconds);
			const int32 ClientReads = ClientProbe->CountAccesses(EPredictedTransformTarget::OriginNativeRead, /*bResimulating*/ false) + ClientProbe->CountAccesses(EPredictedTransformTarget::OriginNativeRead, /*bResimulating*/ true);
			TestEqual(FString::Printf(TEXT("the client recorded no native read of the origin read target, its run unwound by the runtime error: %d recorded\n%s"), ClientReads, *ClientProbe->Dump()), ClientReads, 0);
			const int32 ClientRuns = ClientProbe->CountAccesses(EPredictedTransformTarget::Read, /*bResimulating*/ false) + ClientProbe->CountAccesses(EPredictedTransformTarget::Read, /*bResimulating*/ true) - ClientRunsBefore;
			TestTrue(FString::Printf(TEXT("the client ran its handler at most once after the target was exposed, its circuit breaker tripped at the refused native read: %d runs\n%s"), ClientRuns, *ClientProbe->Dump()), ClientRuns <= 1);
		});

		// The refusal reaches the descendants, whose globals compose over the same origin.
		// The server gives the descendant parent an origin at its own place,
		// so nothing moves and only the origin change reaches the client,
		// where the descendant's reads abort the run under policy 3, until the server resets the origin.
		It("read refusal follows the origin", [this]()
		{
			if (!SetUpWorlds(EProbeWorlds::IdentityOrigin))
			{
				return;
			}
			Fixture.CVars.SetInt(TEXT("SceneGraph.Predicts.OriginTransformRead"), 3);
			CallOn(Fixture.ServerContext.World, [this]()
			{
				ServerProbe->SetOriginEntity(verse::FExecutionContext::GetActiveContext(), TNonNullPtr<verse::entity>(ServerDescendantParent), TNonNullPtr<verse::entity>(ServerIdentityOrigin));
			});
			const bool bOriginLanded = TickUntilWithin([this]() { return verse::transform_component::GetOriginParentEntity(ClientDescendantParent->GetEntity()) == ClientIdentityOrigin; }, MaxSetupSeconds);
			if (!TestTrue(FString::Printf(TEXT("the descendant parent's origin landed on the client within %.0f s"), MaxSetupSeconds), bOriginLanded))
			{
				return;
			}
			const int32 ClientReadsBefore = ClientProbe->CountAccesses(EPredictedTransformTarget::Read, /*bResimulating*/ false);
			const int32 DescendantReadsBefore = ClientProbe->CountAccesses(EPredictedTransformTarget::DescendantRead, /*bResimulating*/ false) + ClientProbe->CountAccesses(EPredictedTransformTarget::DescendantRead, /*bResimulating*/ true);
			TickForSeconds(ObservationSeconds);
			const int32 ClientReads = ClientProbe->CountAccesses(EPredictedTransformTarget::Read, /*bResimulating*/ false) - ClientReadsBefore;
			const int32 DescendantReads = ClientProbe->CountAccesses(EPredictedTransformTarget::DescendantRead, /*bResimulating*/ false) + ClientProbe->CountAccesses(EPredictedTransformTarget::DescendantRead, /*bResimulating*/ true) - DescendantReadsBefore;
			TestTrue(FString::Printf(TEXT("the client kept running its handler over %.1f s, no circuit breaker tripped: %d reads of the read target"), ObservationSeconds, ClientReads), ClientReads > 0);
			TestEqual(FString::Printf(TEXT("the client recorded no read of the descendant under the origin, each run aborted at the read: %d recorded\n%s"), DescendantReads, *ClientProbe->Dump()), DescendantReads, 0);
			// Forward reads only, counted right before the reset, so the resume is judged on forward reads alone.
			const int32 ForwardDescendantReadsBeforeReset = ClientProbe->CountAccesses(EPredictedTransformTarget::DescendantRead, /*bResimulating*/ false);
			CallOn(Fixture.ServerContext.World, [this]()
			{
				UE::SceneGraphAPI::ResetTransformOrigin(ServerDescendantParent);
			});
			const bool bReadsResumed = TickUntilWithin([this, ForwardDescendantReadsBeforeReset]() { return ClientProbe->CountAccesses(EPredictedTransformTarget::DescendantRead, /*bResimulating*/ false) > ForwardDescendantReadsBeforeReset; }, MaxSetupSeconds);
			TestTrue(FString::Printf(TEXT("the client read the descendant again within %.0f s of the server resetting the origin\n%s"), MaxSetupSeconds, *ClientProbe->Dump()), bReadsResumed);
		});

		// The same origin change made on the client copy alone, as a client's own code makes it:
		// no rep notify forces the descendant parent's update and nothing moves,
		// so the change of what may be read must reach the descendant by itself.
		It("local origin change reaches the descendant", [this]()
		{
			if (!SetUpWorlds(EProbeWorlds::IdentityOrigin))
			{
				return;
			}
			Fixture.CVars.SetInt(TEXT("SceneGraph.Predicts.OriginTransformRead"), 3);
			CallOn(Fixture.ClientContext.World, [this]()
			{
				ClientProbe->SetOriginEntity(verse::FExecutionContext::GetActiveContext(), TNonNullPtr<verse::entity>(ClientDescendantParent->GetEntity()), TNonNullPtr<verse::entity>(ClientIdentityOrigin));
			});
			if (!TestTrue(TEXT("the descendant parent follows the identity origin on the client"), verse::transform_component::GetOriginParentEntity(ClientDescendantParent->GetEntity()) == ClientIdentityOrigin))
			{
				return;
			}
			const int32 ClientReadsBefore = ClientProbe->CountAccesses(EPredictedTransformTarget::Read, /*bResimulating*/ false);
			const int32 DescendantReadsBefore = ClientProbe->CountAccesses(EPredictedTransformTarget::DescendantRead, /*bResimulating*/ false) + ClientProbe->CountAccesses(EPredictedTransformTarget::DescendantRead, /*bResimulating*/ true);
			TickForSeconds(ObservationSeconds);
			const int32 ClientReads = ClientProbe->CountAccesses(EPredictedTransformTarget::Read, /*bResimulating*/ false) - ClientReadsBefore;
			const int32 DescendantReads = ClientProbe->CountAccesses(EPredictedTransformTarget::DescendantRead, /*bResimulating*/ false) + ClientProbe->CountAccesses(EPredictedTransformTarget::DescendantRead, /*bResimulating*/ true) - DescendantReadsBefore;
			TestTrue(FString::Printf(TEXT("the client kept running its handler over %.1f s, no circuit breaker tripped: %d reads of the read target"), ObservationSeconds, ClientReads), ClientReads > 0);
			TestEqual(FString::Printf(TEXT("the client recorded no read of the descendant under the client-set origin, each run aborted at the read: %d recorded\n%s"), DescendantReads, *ClientProbe->Dump()), DescendantReads, 0);
		});

		// A write predicted code makes a single time, at one heartbeat count on the server
		// and on the client alike, to a target the server then moves on its own.
		// The first write is what gets the target tracked, so it lands before the target's source exists,
		// and it must still make the target the replay's, so the server's later move goes through a replay.
		// Replays only on a judged divergence here,
		// so a declined landing cannot hide behind the per-frame replays of the always-resim cvar.
		// The variable frame's own replays re-run the write once the target is tracked,
		// so only Fixed Tick can show an unmarked first write.
		It("one-shot write corrected by replay", [this]()
		{
			using namespace UE::CadenceSceneGraphTests::PredictedTransformTargets;
			if (!SetUpWorlds(EProbeWorlds::OneShotWriteTarget))
			{
				return;
			}
			Fixture.CVars.SetInt(TEXT("cadence.VariableFrame.ResimAlways"), 0);
			Fixture.CVars.SetInt(TEXT("cadence.Debug.Reports"), 1);
			// One Read access per handler run: the server must still be short of the heartbeat the write happens at.
			const int32 ServerRuns = ServerProbe->CountAccesses(EPredictedTransformTarget::Read, /*bResimulating*/ false);
			if (!TestTrue(FString::Printf(TEXT("the server is short of the one-shot write's heartbeat %d after setup: %d runs"), OneShotWriteHeartbeat, ServerRuns), ServerRuns < OneShotWriteHeartbeat))
			{
				return;
			}
			const bool bWritten = TickUntilWithin([this]()
			{
				return ServerProbe->CountAccesses(EPredictedTransformTarget::OneShotWrite, /*bResimulating*/ false) >= 1
					&& ClientProbe->CountAccesses(EPredictedTransformTarget::OneShotWrite, /*bResimulating*/ false) + ClientProbe->CountAccesses(EPredictedTransformTarget::OneShotWrite, /*bResimulating*/ true) >= 1
					&& IsTrackedOnClient(ClientOneShotWrite);
			}, OneShotWriteSeconds);
			if (!TestTrue(FString::Printf(TEXT("both sides made the one-shot write and the client tracks its target within %.0f s (server %d, client %d forward %d replayed, %s; runs so far: server %d, client %d)\nserver:\n%s\nclient:\n%s"), OneShotWriteSeconds,
				ServerProbe->CountAccesses(EPredictedTransformTarget::OneShotWrite, /*bResimulating*/ false), ClientProbe->CountAccesses(EPredictedTransformTarget::OneShotWrite, /*bResimulating*/ false), ClientProbe->CountAccesses(EPredictedTransformTarget::OneShotWrite, /*bResimulating*/ true),
				IsTrackedOnClient(ClientOneShotWrite) ? TEXT("tracked") : TEXT("untracked"),
				ServerProbe->CountAccesses(EPredictedTransformTarget::Read, /*bResimulating*/ false), ClientProbe->CountAccesses(EPredictedTransformTarget::Read, /*bResimulating*/ false),
				*ServerProbe->Dump(12), *ClientProbe->Dump(12)), bWritten))
			{
				return;
			}
			verse::transform_component* ServerTargetTransform = ServerOneShotWrite->GetComponentByType<verse::transform_component>();
			const double WrittenX = ServerTargetTransform->GetGlobalFTransform().GetLocation().X;

			// Let the write's own landing settle, then move the target on the server:
			// nothing predicted on the client knows of this move.
			TickForSeconds(RegistrationSeconds);
			FTransform Nudged = ServerTargetTransform->GetLocalFTransform();
			Nudged.AddToTranslation(FVector(ServerNudgeX, 0.0, 0.0));
			ServerTargetTransform->SetLocalFTransform(Nudged);
			ResimReportHandle = UE::Cadence::Reports::OnResim().AddLambda([this](const FCadenceResimReport& Report)
			{
				for (const FCadenceHeadCorrection& Correction : Report.HeadCorrections)
				{
					if (Correction.Object == ClientOneShotWrite)
					{
						OneShotHeadCorrectionCm = FMath::Max(OneShotHeadCorrectionCm, Correction.PosCm);
					}
				}
			});
			TickForSeconds(ObservationSeconds);
			UE::Cadence::Reports::OnResim().Remove(ResimReportHandle);
			ResimReportHandle.Reset();

			const double ServerX = ServerTargetTransform->GetGlobalFTransform().GetLocation().X;
			const double ClientX = ClientOneShotWrite->GetGlobalFTransform().GetLocation().X;
			AddInfo(FString::Printf(TEXT("the write left the target at X %.1f; %.1f s after the server's %.0f-unit move: server X %.1f, client X %.1f, the largest head correction a resim reported for the target %.1f units"),
				WrittenX, ObservationSeconds, ServerNudgeX, ServerX, ClientX, OneShotHeadCorrectionCm));
			TestTrue(FString::Printf(TEXT("the one-shot write put the target at X %.0f: got %.1f"), OneShotWriteX, WrittenX), FMath::IsNearlyEqual(WrittenX, OneShotWriteX, 1.0));
			TestTrue(FString::Printf(TEXT("a replay carried the server's %.0f-unit move: the largest head correction a resim reported for the target is %.1f units, within %.0f of it\n%s"), ServerNudgeX, OneShotHeadCorrectionCm, NudgeTolerance, *ClientProbe->Dump()),
				OneShotHeadCorrectionCm >= ServerNudgeX - NudgeTolerance);
			TestTrue(FString::Printf(TEXT("the client's target converged on the server's within %.0f units: client X %.1f, server X %.1f"), NudgeTolerance, ClientX, ServerX), FMath::Abs(ClientX - ServerX) <= NudgeTolerance);
		});

		// A server-driven target that lands once per step, read while it is played back,
		// the variable frame aligning every landed slot.
		// Between two landings the target's slots hold no server state,
		// and what the client captured there is the landing that had arrived by then,
		// one lead behind the landed history a replay plays back.
		// Nothing in a replay may move such a target backwards:
		// a read lower than the previous one is that older capture put back.
		It("replayed reads never step back", [this]()
		{
			if (!SetUpWorlds(EProbeWorlds::None))
			{
				return;
			}
			Fixture.CVars.SetInt(TEXT("cadence.VariableFrame.AlignEveryAuthoritativeSlot"), 1);
			StartMoving(ServerRead, ClientRead, MoverStepSeconds);
			ObserveForSeconds(RegistrationSeconds);
			const int32 From = ClientProbe->Accesses.Num();
			ObserveForSeconds(ObservationSeconds);

			int32 ClimbingPasses = 0;
			FString DipSummary;
			const int32 Dips = CountReplayedDips(EPredictedTransformTarget::Read, From, ClimbingPasses, DipSummary);
			AddInfo(FString::Printf(TEXT("%.1f s of a mover stepping every %.1f s: %d replayed passes crossed a step, %d dips%s"), ObservationSeconds, MoverStepSeconds, ClimbingPasses, Dips, *DipSummary));
			TestTrue(FString::Printf(TEXT("at least one resimulation replayed reads across a step within %.1f s, got %d\n%s"), ObservationSeconds, ClimbingPasses, *ClientProbe->Dump()), ClimbingPasses >= 1);
			TestEqual(FString::Printf(TEXT("no replayed read of the stepping target fell below the read before it: %d did%s\n%s"), Dips, *DipSummary, *ClientProbe->Dump(80)), Dips, 0);
		});

		// A replicated target the server leaves alone after one move,
		// which the client's own code then moves by its clock each tick:
		// local code outside the replay, as a keyframed mover placed from server time on both sides is.
		// A replay plays the target's landed history back and must hand the head back to that code.
		// Nothing else can move the copy backwards: a fall is a replay restoring the landing at the live slot.
		It("local motion survives a replay", [this]()
		{
			if (!SetUpWorlds(EProbeWorlds::None))
			{
				return;
			}
			// A ring deep enough to record the landing's frame, then one landing:
			// the server moves the target once and never again.
			ObserveForSeconds(RegistrationSeconds);
			verse::transform_component* ServerTargetTransform = ServerRead->GetComponentByType<verse::transform_component>();
			FTransform Nudged = ServerTargetTransform->GetLocalFTransform();
			Nudged.AddToTranslation(FVector(ServerNudgeX, 0.0, 0.0));
			ServerTargetTransform->SetLocalFTransform(Nudged);
			const bool bLanded = ObserveUntilWithin([this]() { return IsTrackedOnClient(ClientRead) && HasLandedSlot(ClientRead); }, RegistrationSeconds);
			if (!TestTrue(FString::Printf(TEXT("the client tracks the read target and recorded the server's %.0f-unit move as a landing within %.1f s (tracked %s, X %.1f)\n%s"), ServerNudgeX, RegistrationSeconds,
				IsTrackedOnClient(ClientRead) ? TEXT("yes") : TEXT("no"), ClientRead->GetLocalFTransform().GetLocation().X, *ClientProbe->Dump()), bLanded))
			{
				return;
			}

			// Long enough for the late corrections to rewind past the landing:
			// a replay that holds it is what can put it on the live slot.
			StartMovingLocally(ClientRead);
			const double LocalSeconds = 2.0 * ObservationSeconds;
			const int32 ReplayedBefore = ClientProbe->CountAccesses(EPredictedTransformTarget::Read, /*bResimulating*/ true);
			ObserveForSeconds(LocalSeconds);
			const int32 Replayed = ClientProbe->CountAccesses(EPredictedTransformTarget::Read, /*bResimulating*/ true) - ReplayedBefore;
			AddInfo(FString::Printf(TEXT("%.1f s of local motion from X %.1f: %d replayed reads of the target, %d falls%s, the copy now at %.1f"),
				LocalSeconds, LocalMover.StartX, Replayed, LocalMover.Falls, *LocalMover.FallSummary, ClientRead->GetLocalFTransform().GetLocation().X));
			TestTrue(FString::Printf(TEXT("resimulations replayed reads of the target during the %.1f s, got %d\n%s"), LocalSeconds, Replayed, *ClientProbe->Dump()), Replayed > 0);
			TestEqual(FString::Printf(TEXT("the client's copy never fell below where its own code placed it: %d falls%s\n%s"), LocalMover.Falls, *LocalMover.FallSummary, *ClientProbe->Dump(60)), LocalMover.Falls, 0);
		});

		// Nothing corrects the unreplicated target, so the only thing
		// that could move it between two forward runs is a replay re-applying its writes onto head state,
		// which a restored rewind slot prevents.
		// The variable frame's alignment step,
		// which re-runs the handler for the fraction of a frame before the rewind slot,
		// puts the client-predicted state back afterwards.
		// Each forward run therefore advances the target by exactly the motion of the delta time it was handed.
		It("replay adds no write step", [this]()
		{
			using namespace UE::CadenceSceneGraphTests::PredictedTransformTargets;
			if (!SetUpWorlds(EProbeWorlds::WriteTargets))
			{
				return;
			}
			TickForSeconds(RegistrationSeconds);
			const int32 From = ClientProbe->Accesses.Num();
			const int32 ReplayedBefore = ClientProbe->CountAccesses(EPredictedTransformTarget::UnreplicatedWrite, /*bResimulating*/ true);
			ObserveForSeconds(ObservationSeconds);

			int32 Steps = 0;
			int32 Wrong = 0;
			FString WrongSummary;
			TOptional<double> Previous;
			for (int32 Index = From; Index < ClientProbe->Accesses.Num(); ++Index)
			{
				const FPredictedTransformAccess& Access = ClientProbe->Accesses[Index];
				if (Access.Target != EPredictedTransformTarget::UnreplicatedWrite || Access.bResimulating)
				{
					continue;
				}
				if (Previous.IsSet())
				{
					++Steps;
					const double Advance = Access.X - Previous.GetValue();
					const double Expected = WriteSpeedX * Access.DeltaTime;
					if (!FMath::IsNearlyEqual(Advance, Expected, 0.01))
					{
						++Wrong;
						if (Wrong <= 6)
						{
							WrongSummary += FString::Printf(TEXT(" [frame %llu: advanced %.2f, expected %.2f for %.4f s]"), (unsigned long long)Access.Frame, Advance, Expected, Access.DeltaTime);
						}
					}
				}
				Previous = Access.X;
			}
			AddInfo(FString::Printf(TEXT("%d forward runs over %.1f s, %d off%s"), Steps, ObservationSeconds, Wrong, *WrongSummary));
			TestTrue(FString::Printf(TEXT("the client replayed the write during the window\n%s"), *ClientProbe->Dump()), ClientProbe->CountAccesses(EPredictedTransformTarget::UnreplicatedWrite, /*bResimulating*/ true) > ReplayedBefore);
			TestTrue(FString::Printf(TEXT("forward runs of writes were recorded over %.1f s, got %d"), ObservationSeconds, Steps), Steps >= 1);
			TestEqual(FString::Printf(TEXT("every forward run advanced the unreplicated target by the motion of its own delta time, nothing more: %d of %d did not%s\n%s"), Wrong, Steps, *WrongSummary, *ClientProbe->Dump(120)), Wrong, 0);
		});

		// Nothing corrects the scale write target, so the only thing
		// that could change its scale between two forward runs is a replay re-applying its writes onto head state,
		// which a restored rewind slot prevents.
		// Each forward run therefore grows the target by exactly the growth of the delta time it was handed.
		It("replay adds no scale step", [this]()
		{
			using namespace UE::CadenceSceneGraphTests::PredictedTransformTargets;
			if (!SetUpWorlds(EProbeWorlds::ScaleWriteTarget))
			{
				return;
			}
			TickForSeconds(RegistrationSeconds);
			const int32 From = ClientProbe->Accesses.Num();
			const int32 ReplayedBefore = ClientProbe->CountAccesses(EPredictedTransformTarget::ScaleWrite, /*bResimulating*/ true);
			ObserveForSeconds(ObservationSeconds);

			int32 Steps = 0;
			int32 Wrong = 0;
			FString WrongSummary;
			TOptional<double> Previous;
			for (int32 Index = From; Index < ClientProbe->Accesses.Num(); ++Index)
			{
				const FPredictedTransformAccess& Access = ClientProbe->Accesses[Index];
				if (Access.Target != EPredictedTransformTarget::ScaleWrite || Access.bResimulating)
				{
					continue;
				}
				if (Previous.IsSet())
				{
					++Steps;
					const double Growth = Access.X - Previous.GetValue();
					const double Expected = ScaleSpeed * Access.DeltaTime;
					if (!FMath::IsNearlyEqual(Growth, Expected, ScaleStepTolerance))
					{
						++Wrong;
						if (Wrong <= 6)
						{
							WrongSummary += FString::Printf(TEXT(" [frame %llu: grew %.4f, expected %.4f for %.4f s]"), static_cast<unsigned long long>(Access.Frame), Growth, Expected, Access.DeltaTime);
						}
					}
				}
				Previous = Access.X;
			}
			AddInfo(FString::Printf(TEXT("%d forward runs over %.1f s, %d off%s, the client's scale now %s"), Steps, ObservationSeconds, Wrong, *WrongSummary, *ClientScaleWrite->GetLocalFTransform().GetScale3D().ToString()));
			TestTrue(FString::Printf(TEXT("the client tracks the scale write target\n%s"), *ClientProbe->Dump()), IsTrackedOnClient(ClientScaleWrite));
			TestTrue(FString::Printf(TEXT("the client replayed the scale write during the window\n%s"), *ClientProbe->Dump()), ClientProbe->CountAccesses(EPredictedTransformTarget::ScaleWrite, /*bResimulating*/ true) > ReplayedBefore);
			TestTrue(FString::Printf(TEXT("forward runs of scale writes were recorded over %.1f s, got %d"), ObservationSeconds, Steps), Steps >= 1);
			TestEqual(FString::Printf(TEXT("every forward run grew the target by the growth of its own delta time, nothing more: %d of %d did not%s\n%s"), Wrong, Steps, *WrongSummary, *ClientProbe->Dump(120)), Wrong, 0);
		});

		// A replay that restarts the predicted write from a restored slot writes at or below the head value.
		// One that re-applies it onto head state writes past it.
		// The replication snap at the start of each client frame erases
		// that overshoot before the forward run, so the forward sequence alone cannot see it.
		It("replayed write starts behind the head", [this]()
		{
			if (!SetUpWorlds(EProbeWorlds::WriteTargets))
			{
				return;
			}
			// Real replays only: an aligned-and-skipped resim would leave only the partial step's writes to judge.
			Fixture.CVars.SetInt(TEXT("cadence.VariableFrame.SkipResimWithinCm"), 0);
			// Settle: the registration a write should cause,
			// and the first correction aligning the client's target with the server's.
			ObserveForSeconds(RegistrationSeconds + ObservationSeconds);
			const int32 From = ClientProbe->Accesses.Num();
			ObserveForSeconds(ObservationSeconds);

			const TArray<FResimPass> Passes = ResimPasses(EPredictedTransformTarget::Write, From);
			FString Summary;
			const int32 PastHead = CountPassesNotBehindHead(Passes, /*bStrictly*/ false, Summary);
			TestTrue(FString::Printf(TEXT("at least one resimulation replayed the write within %.1f s, got %d\n%s"), ObservationSeconds, Passes.Num(), *ClientProbe->Dump()), Passes.Num() >= 1);
			TestEqual(FString::Printf(TEXT("every resimulation starts its replayed writes at or below the value the last forward run wrote: %d of %d started past it; %s\n%s"), PastHead, Passes.Num(), *Summary, *ClientProbe->Dump()), PastHead, 0);
		});

		// Both sides move the write target with predicted writes, so the client's copy is the replay's to recompute:
		// a received transform is claimed, never applied at the head, and only a resimulation can carry what it holds.
		// The handler writes back the scale it read, so nothing predicted knows of the server's change.
		It("server scale reaches a predicted entity", [this]()
		{
			if (!SetUpWorlds(EProbeWorlds::WriteTargets))
			{
				return;
			}
			Fixture.CVars.SetInt(TEXT("cadence.Debug.Reports"), 1);
			// A ring behind the target first, so the scale change lands in a recorded slot instead of going to the stock path.
			TickForSeconds(RegistrationSeconds);
			const bool bClaimed = TickUntilWithin([this]() { return IsTrackedOnClient(ClientWrite) && HasLandedSlot(ClientWrite); }, RegistrationSeconds);
			if (!TestTrue(FString::Printf(TEXT("the client tracks the write target and holds a server state for it within %.1f s of settling\n%s"), RegistrationSeconds, *ClientProbe->Dump()), bClaimed))
			{
				return;
			}
			verse::transform_component* ServerTargetTransform = ServerWrite->GetComponentByType<verse::transform_component>();
			ENTITY_TEST_NOT_NULL(TEXT("the server write target's transform component"), ServerTargetTransform);
			FTransform Scaled = ServerTargetTransform->GetLocalFTransform();
			Scaled.SetScale3D(FVector(ServerScale));
			ServerTargetTransform->SetLocalFTransform(Scaled);
			CorrectionReportHandle = UE::Cadence::Reports::OnCorrection().AddLambda([this](const FCadenceCorrectionReport& Report)
			{
				if (Report.Object == ClientWrite && Report.bAboveThreshold)
				{
					WriteTargetScaleErr = FMath::Max(WriteTargetScaleErr, Report.ScaleErr);
				}
			});

			const bool bReached = TickUntilWithin([this]() { return ClientWrite->GetLocalFTransform().GetScale3D().Equals(FVector(ServerScale), ScaleTolerance); }, ObservationSeconds);
			UE::Cadence::Reports::OnCorrection().Remove(CorrectionReportHandle);
			CorrectionReportHandle.Reset();
			const FVector ServerScaleNow = ServerTargetTransform->GetLocalFTransform().GetScale3D();
			const FVector ClientScaleNow = ClientWrite->GetLocalFTransform().GetScale3D();
			TestTrue(FString::Printf(TEXT("the client judged the server's scale against its prediction: the largest scale error a correction reported for the target is %.3f, within %.2f of %.1f\n%s"), WriteTargetScaleErr, ScaleTolerance, ServerScale - 1.0, *ClientProbe->Dump()),
				FMath::IsNearlyEqual(WriteTargetScaleErr, ServerScale - 1.0, ScaleTolerance));
			TestTrue(FString::Printf(TEXT("the server's target kept the scale %.1f while its handler moved it: %s"), ServerScale, *ServerScaleNow.ToString()), ServerScaleNow.Equals(FVector(ServerScale), ScaleTolerance));
			TestTrue(FString::Printf(TEXT("the client's target took the server's scale %.1f within %.1f s: client %s, server %s\n%s"), ServerScale, ObservationSeconds, *ClientScaleNow.ToString(), *ServerScaleNow.ToString(), *ClientProbe->Dump()), bReached);
		});
	});
}

} // namespace CadenceSceneGraphTests

#endif // WITH_AUTOMATION_WORKER
#endif // WITH_EDITOR
