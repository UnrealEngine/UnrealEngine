// Copyright Epic Games, Inc. All Rights Reserved.

#include "Cadence/CadenceSubsystem.h"
#include "VerseNativeCVars.h"
#include "VersePredictsContext.h"

#include "CadenceLog.h"
#include "CadenceMemory.h"
#include "Algo/Sort.h"
#include "Cadence/CadenceAccumulator.h"
#include "Cadence/CadenceClientManager.h"
#include "Cadence/CadenceReports.h"
#include "Cadence/CadenceInputSubsystem.h"
#include "Cadence/CadenceSubStepInput.h"
#include "Cadence/CadenceInputWeigh.h"
#include "Cadence/CadenceNetAnalytics.h"
#include "Cadence/CadenceStateCacheSubsystem.h"
#include "Cadence/CadenceVisualDebugger.h"
#include "Cadence/CadenceVisualDebuggerPrivate.h"
/** Cadence supplies frame numbers, bounds buffer, and drives replay. */
#include "CadencePlayerInput.h"
#include "Components/PrimitiveComponent.h"
#include "EnhancedInputComponent.h"
#include "PhysicsEngine/BodyInstance.h"
/** Engine's sub-frame advance functions. */
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Engine/EngineBaseTypes.h"
#include "Engine/NetConnection.h"
#include "Engine/NetDriver.h"
#include "Engine/ChildConnection.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerState.h"
#include "GameFramework/WorldSettings.h"
#include "RewindData.h"
#include "Chaos/AsyncInitBodyHelper.h"
#include "Chaos/ChaosMarshallingManager.h"
#include "Chaos/Framework/PhysicsSolverBase.h"
#include "Chaos/ParticleHandle.h"
#include "PBDRigidsSolver.h"
#include "Chaos/PhysicsResimulationManager.h"
/** Need complete FSingleParticlePhysicsProxy type for IPhysicsProxyBase* conversion in DetachTrackedProxiesFromForwardProducer. */
#include "PhysicsProxy/SingleParticlePhysicsProxy.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformTime.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
/** CSV stats published once per outer frame. */
#include "ProfilingDebugging/CsvProfiler.h"
/** Restore UWorld::bInTick around a replayed frame (bitfield, not compatible with TGuardValue). */
#include "Misc/ScopeExit.h"
#include "Cadence/CadenceReplicatedMovementHandler.h"
#include "Misc/AppTime.h"
#include "Physics/Experimental/PhysScene_Chaos.h"
/** The stock network physics tick offset, the variable frame's cross-machine clock. */
#include "Physics/NetworkPhysicsComponent.h"
#include "PhysicsEngine/PhysicsSettings.h"
#include "UObject/SoftObjectPath.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CadenceSubsystem)

DEFINE_LOG_CATEGORY(LogCadence);

static bool ShouldStopForPredictsCircuitBreaker(const UWorld* World)
{
	return World
		&& Verse::CVarPredictsEnabled.GetValueOnAnyThread()
		&& verse::FPredictsContextDelegates::IsClientCircuitBreakerTripped.IsBound()
		&& verse::FPredictsContextDelegates::IsClientCircuitBreakerTripped.Execute(World);
}

namespace UE::Cadence
{
	TOptional<int32> GetTickOffset(const UWorld* World)
	{
		if (World == nullptr)
		{
			return TOptional<int32>();
		}

		/** Servers are frame authority; keyed on world (not process) to isolate PIE servers and clients. */
		if (World->GetNetMode() != NM_Client)
		{
			return TOptional<int32>(0);
		}

		/** Offset is readable regardless of cadence.Enable; use GetSubsystem, not GetActiveFor. */
		const UCadenceSubsystem* Cadence = World->GetSubsystem<UCadenceSubsystem>();
		if (Cadence == nullptr || !Cadence->IsClientTickOffsetAssigned())
		{
			/** Return unset, not 0: callers must distinguish "not yet known" from "equal to local frame". */
			return TOptional<int32>();
		}

		return TOptional<int32>(Cadence->GetClientTickOffset());
	}
}

namespace
{
	bool GCadenceCVarHooksInstalled = false;

	/** Bumped by the cadence.Enable / cadence.FixedDeltaTime hooks; every world re-evaluates at the top of its next frame. */
	uint32 GCadenceEngagementGeneration = 0;

	/** How long a client with cadence.Enable 1 waits for the server's config before concluding the server does not run Cadence. */
	constexpr double CadenceServerConfigTimeoutSeconds = 5.0;

	int32 GCadenceEnable = 0;
	FAutoConsoleVariableRef CVarCadenceEnable(
		TEXT("cadence.Enable"),
		GCadenceEnable,
		TEXT("Main switch for the Cadence fixed-tick networked-physics system.\n")
		TEXT("0 = disabled (engine runs the stock single World->Tick); 1 = enabled."),
		ECVF_Default);

	int32 GCadenceFrameModel = 1;
	FAutoConsoleVariableRef CVarCadenceFrameModel(
		TEXT("cadence.FrameModel"),
		GCadenceFrameModel,
		TEXT("How Cadence advances the game thread while enabled. Set the same value on the server and every client.\n")
		TEXT("0 = fixed sub-ticks, one per physics step, with the solver stepped synchronously by Cadence.\n")
		TEXT("1 = variable frame: one stock World->Tick per engine frame over async fixed-step physics; prediction, capture\n")
		TEXT("and resimulation run per frame and are stamped with the physics frame through the stock network physics tick offset."),
		ECVF_Default);

	int32 GCadenceVariableFrameResimAlways = 1;
	FAutoConsoleVariableRef CVarCadenceVariableFrameResimAlways(
		TEXT("cadence.VariableFrame.ResimAlways"),
		GCadenceVariableFrameResimAlways,
		TEXT("Variable frame: 1 = every authoritative state a client receives rewinds and replays from its frame; 0 = only one past\n")
		TEXT("the state cache thresholds, which per-frame prediction also trips on the sub-frame time offset of the compare."),
		ECVF_Default);

	float GCadenceFixedDeltaTime = 1.0f / 30.0f;
	FAutoConsoleVariableRef CVarCadenceFixedDeltaTime(
		TEXT("cadence.FixedDeltaTime"),
		GCadenceFixedDeltaTime,
		TEXT("Fixed simulation step (seconds) the Cadence accumulator submits per inner World->Tick.\n")
		TEXT("Cadence pushes this onto the solver as its fixed step when it engages, so it does not depend\n")
		TEXT("on the 'Tick Physics Async' project setting. Changing it at runtime re-pushes; if anything\n")
		TEXT("else moves the solver's step, Cadence adopts that instead."),
		ECVF_Default);

	int32 GCadenceMaxSubsteps = 8;
	FAutoConsoleVariableRef CVarCadenceMaxSubsteps(
		TEXT("cadence.MaxSubstepsPerOuterFrame"),
		GCadenceMaxSubsteps,
		TEXT("Maximum fixed sub-ticks run per outer engine frame. Excess wall-clock backlog is\n")
		TEXT("discarded when the clamp is hit (spiral-of-death guard)."),
		ECVF_Default);

	int32 GCadenceDebugLogSubticks = 0;
	FAutoConsoleVariableRef CVarCadenceDebugLogSubticks(
		TEXT("cadence.Debug.LogSubticks"),
		GCadenceDebugLogSubticks,
		TEXT("When non-zero, logs the per-outer-frame Cadence sub-tick count, outer dt, fixed dt,\n")
		TEXT("and remaining unspent time (with a (clamped) marker when the substep clamp is hit)."),
		ECVF_Default);

	FString GCadenceClientManagerClass = TEXT("/Script/Cadence.CadenceClientManager");
	FAutoConsoleVariableRef CVarCadenceClientManagerClass(
		TEXT("cadence.ClientManagerClass"),
		GCadenceClientManagerClass,
		TEXT("Class the server spawns as the per-connection Cadence client manager. Must derive from ACadenceClientManager."),
		ECVF_Default);

	int32 GCadenceDebugLogClientManager = 0;
	FAutoConsoleVariableRef CVarCadenceDebugLogClientManager(
		TEXT("cadence.Debug.LogClientManager"),
		GCadenceDebugLogClientManager,
		TEXT("When non-zero, logs ACadenceClientManager spawn/destroy/register events (per-connection lifecycle)."),
		ECVF_Default);

	int32 GCadenceDebugLogPhysicsStep = 0;
	FAutoConsoleVariableRef CVarCadenceDebugLogPhysicsStep(
		TEXT("cadence.Debug.LogPhysicsStep"),
		GCadenceDebugLogPhysicsStep,
		TEXT("When non-zero, dumps the resolved/validated Cadence physics-lockstep config when Cadence enables."),
		ECVF_Default);

	int32 GCadenceDebugLogDilation = 0;
	FAutoConsoleVariableRef CVarCadenceDebugLogDilation(
		TEXT("cadence.Debug.LogDilation"),
		GCadenceDebugLogDilation,
		TEXT("When non-zero, logs the per-outer-frame effective time dilation and resulting substep count."),
		ECVF_Default);

	float GCadenceDebugForceDilation = -1.0f;
	FAutoConsoleVariableRef CVarCadenceDebugForceDilation(
		TEXT("cadence.Debug.ForceDilation"),
		GCadenceDebugForceDilation,
		TEXT("Dev override: when >= 0, forces the accumulator's time dilation to this value (ignoring the server\n")
		TEXT("ack), clamped to the same range SetCurrentDilation holds the acked value within.\n")
		TEXT("e.g. 1.25 speeds the client up (more substeps), 0.75 slows it (fewer).\n")
		TEXT("NEGATIVE (the default) = off, use the ack. Negative rather than 0 is the off switch so that 0 stays a\n")
		TEXT("value you can actually ask for."),
		ECVF_Cheat);

	int32 GCadencePhysicsResimDriveFromGameThread = 0;
	/** Must match cadence.StateReplication.Enable: suppression pairs with correction or both fail. */
	FAutoConsoleVariableRef CVarCadencePhysicsResimDriveFromGameThread(
		TEXT("cadence.PhysicsResim.DriveFromGameThread"),
		GCadencePhysicsResimDriveFromGameThread,
		TEXT("When non-zero (and Cadence is enabled), Cadence drives the CHAOS PHYSICS resimulation from the game\n")
		TEXT("thread one fixed step at a time (Begin -> N x Step -> End) instead of the stock single-task PT resim.\n")
		TEXT("This is the physics-thread resim under game-thread control - NOT the GT-native game-logic rewind/resim\n")
		TEXT("layer (cadence.GTResim.Enable). 0 = stock PT-driven physics resim, in which case Cadence also stops\n")
		TEXT("suppressing the stock authoritative-state path for tracked physics bodies, since it would have no\n")
		TEXT("correction to put in its place. Fixed sub-tick model only: the variable frame leaves the physics resim to the physics thread."),
		ECVF_Default);

	int32 GCadenceResimMarshalGameThreadWrites = 0;
	FAutoConsoleVariableRef CVarCadenceResimMarshalGameThreadWrites(
		TEXT("cadence.Resim.MarshalGameThreadWrites"),
		GCadenceResimMarshalGameThreadWrites,
		TEXT("When non-zero, a Cadence-driven physics resim replays the game thread once per resimulated frame,\n")
		TEXT("interleaved with the physics steps, and marshals that frame's ordinary physics writes (transforms,\n")
		TEXT("kinematic targets, velocities, forces, async inputs) to the physics thread FOR THAT FRAME. Gameplay needs\n")
		TEXT("no resim-specific code. 0 = physics resim replays recorded push data only, so game-thread changes made\n")
		TEXT("during the replay do not reach the physics thread. Requires cadence.PhysicsResim.DriveFromGameThread and\n")
		TEXT("cadence.GTResim.Enable. Fixed sub-tick model only."),
		ECVF_Default);

	int32 GCadenceDebugLogPhysicsResim = 0;
	FAutoConsoleVariableRef CVarCadenceDebugLogPhysicsResim(
		TEXT("cadence.Debug.LogPhysicsResim"),
		GCadenceDebugLogPhysicsResim,
		TEXT("When non-zero, logs Cadence GT-driven PHYSICS resim activity (physics resim from/through step, frames replayed)."),
		ECVF_Default);

	static FString DescribeReplayPlayers(TConstArrayView<FCadenceReplayPlayer> ReplayPlayers)
	{
		int32 NumFullRecord = 0;
		int32 NumControllerRecord = 0;
		int32 NumRemote = 0;
		for (const FCadenceReplayPlayer& ReplayPlayer : ReplayPlayers)
		{
			NumFullRecord += (ReplayPlayer.Mode == ECadenceReplayInput::LocalFullRecord) ? 1 : 0;
			NumControllerRecord += (ReplayPlayer.Mode == ECadenceReplayInput::LocalControllerRecord) ? 1 : 0;
			NumRemote += (ReplayPlayer.Mode == ECadenceReplayInput::RemoteSinks) ? 1 : 0;
		}
		return FString::Printf(TEXT("%d player(s) (%d local full record, %d local controller record, %d remote sinks)"),
			ReplayPlayers.Num(), NumFullRecord, NumControllerRecord, NumRemote);
	}

	int32 GCadenceDebugForceResimInterval = 0;
	FAutoConsoleVariableRef CVarCadenceDebugForceResimInterval(
		TEXT("cadence.Debug.ForceResimInterval"),
		GCadenceDebugForceResimInterval,
		TEXT("Client only. When non-zero, forces a physics resim every N Cadence frames even though nothing diverged, rewinding cadence.Debug.ForceResimDepth frames.\n")
		TEXT("For testing input re-fire and replayed forces on bodies that never mispredict; leave it set and play normally."),
		ECVF_Cheat);

	int32 GCadenceDebugForceResimDepth = 8;
	FAutoConsoleVariableRef CVarCadenceDebugForceResimDepth(
		TEXT("cadence.Debug.ForceResimDepth"),
		GCadenceDebugForceResimDepth,
		TEXT("How many Cadence frames a cadence.Debug.ForceResimInterval resim rewinds. Clamped to the rewind history by the solver."),
		ECVF_Cheat);

	float GHistoryMaxResimDepthTime = 1.0f;
	FAutoConsoleVariableRef CVarHistoryMaxResimDepthTime(
		TEXT("cadence.History.MaxResimDepthTime"),
		GHistoryMaxResimDepthTime,
		TEXT("Seconds of history every Cadence ring covers, the deepest a correction can rewind to; latched when a world engages."),
		ECVF_Default);

	int32 GVariableFrameCacheFractionsPerFixedStep = 4;
	FAutoConsoleVariableRef CVarVariableFrameCacheFractionsPerFixedStep(
		TEXT("cadence.VariableFrame.CacheFractionsPerFixedStep"),
		GVariableFrameCacheFractionsPerFixedStep,
		TEXT("Variable frame: state captures per physics step. A source keeps the step depth times this many captures, spaced by the depth over that count, so its memory is fixed at any frame rate; the fixed tick captures every step."),
		ECVF_Default);

	int32 GHistoryMaxFrameRate = 240;
	FAutoConsoleVariableRef CVarHistoryMaxFrameRate(
		TEXT("cadence.History.MaxFrameRate"),
		GHistoryMaxFrameRate,
		TEXT("The frame rate the variable frame's per-frame records are sized to cover the depth at; above it the depth shortens."),
		ECVF_Default);

	int32 GHistoryMaxStateCaptures = 128;
	FAutoConsoleVariableRef CVarHistoryMaxStateCaptures(
		TEXT("cadence.History.MaxStateCaptures"),
		GHistoryMaxStateCaptures,
		TEXT("The most state captures a source keeps, whatever the depth asks for: the variable frame spreads its captures out to keep covering cadence.History.MaxResimDepthTime, the fixed tick (one capture per step) shortens its state history to this many steps. Clamped to UE::Cadence::HistoryFrames."),
		ECVF_Default);

	int32 GCadenceResimAlwaysStepPhysics = 0;
	FAutoConsoleVariableRef CVarCadenceResimAlwaysStepPhysics(
		TEXT("cadence.Resim.AlwaysStepPhysics"),
		GCadenceResimAlwaysStepPhysics,
		TEXT("When non-zero, a game-thread-only divergence also requests a physics resim from its frame, so bodies the\n")
		TEXT("game thread moves replay their corrected writes and every resim is visible in CVD. 0 = game-thread-only divergences run\n")
		TEXT("the game-thread resim alone and physics resimulates only when physics itself is desynced. Fixed sub-tick model only."),
		ECVF_Default);

	int32 GCadenceGTResimEnable = 1;
	/** Must match cadence.StateReplication.Enable: suppression pairs with correction for tracked non-physics objects. */
	FAutoConsoleVariableRef CVarCadenceGTResimEnable(
		TEXT("cadence.GTResim.Enable"),
		GCadenceGTResimEnable,
		TEXT("When non-zero (and Cadence is enabled), run the GAME-THREAD-NATIVE rewind/resim for tracked non-physics\n")
		TEXT("actors: the client snaps a mispredicted actor back to the authoritative state and replays the frames after\n")
		TEXT("it by re-firing each frame's buffered input; the server pushes owner state per fixed frame. The physics\n")
		TEXT("thread is not involved - this is the game-logic layer, not cadence.PhysicsResim.DriveFromGameThread.\n")
		TEXT("0 = no game-thread replay, in which case Cadence also stops suppressing the stock authoritative-state\n")
		TEXT("path for tracked non-physics actors, since it would have no correction to put in its place."),
		ECVF_Default);

	int32 GCadenceEntityKeyframeFrames = 15;
	FAutoConsoleVariableRef CVarCadenceEntityKeyframeFrames(
		TEXT("cadence.StateCache.EntityKeyframeFrames"),
		GCadenceEntityKeyframeFrames,
		TEXT("SERVER: every N fixed frames, push each tracked non-actor object's state (e.g. a possessed SceneGraph entity)\n")
		TEXT("to every client, so a client-only mispredict of an entity the server never moves again is still corrected.\n")
		TEXT("0 disables the keyframe."),
		ECVF_Default);

	int32 GStampFractionBits = 8;
	FAutoConsoleVariableRef CVarStampFractionBits(
		TEXT("cadence.VariableFrame.StampFractionBits"),
		GStampFractionBits,
		TEXT("Variable frame: bits of a step's fraction in every stamp, 6 to 12, latched when a world engages (set it before play; server and\n")
		TEXT("clients must agree). 8 (default) rounds an instant to 1/256 of a step, about 0.08 cm of a 600 cm/s move at 30 Hz physics;\n")
		TEXT("6 to 1/64, 10 to 1/1024. Each bit halves how long a world's stamps fit in an int32: at 30 Hz about 13 days with 6, 3 days with 8, 20 hours with 10."),
		ECVF_Default);

	/** cadence.VariableFrame.StampFractionBits as latched by the last engaging world. */
	int32 GCadenceStampFractionBits = 6;

	/** Worlds running the driver in this process: the stamp precision may change only while none does. */
	int32 GCadenceRunningWorlds = 0;

	float GSkipResimWithinCm = 5.0f;
	FAutoConsoleVariableRef CVarSkipResimWithinCm(
		TEXT("cadence.VariableFrame.SkipResimWithinCm"),
		GSkipResimWithinCm,
		TEXT("Variable frame, client. > 0: a resim whose every target holds server state at the rewind slot first rewinds and aligns it to\n")
		TEXT("the slot's instant; if every aligned state lies within this many cm (and .SkipResimWithinDeg, .SkipResimWithinScale) of the prediction it replaced, and\n")
		TEXT("every authoritative opaque state matched, the client goes back to its head prediction and replays nothing. Default 5, the\n")
		TEXT("stock cadence.StateCache.PosThresholdCm, so the aligned state is held to the same divergence as the raw compare. 0: never."),
		ECVF_Default);

	float GSkipResimWithinDeg = 3.0f;
	FAutoConsoleVariableRef CVarSkipResimWithinDeg(
		TEXT("cadence.VariableFrame.SkipResimWithinDeg"),
		GSkipResimWithinDeg,
		TEXT("Variable frame, client: the rotation tolerance, in degrees, that goes with cadence.VariableFrame.SkipResimWithinCm; default 3, the stock cadence.StateCache.RotThresholdDeg."),
		ECVF_Default);

	float GSkipResimWithinScale = 0.01f;
	FAutoConsoleVariableRef CVarSkipResimWithinScale(
		TEXT("cadence.VariableFrame.SkipResimWithinScale"),
		GSkipResimWithinScale,
		TEXT("Variable frame, client: the scale tolerance, the largest difference on one axis, that goes with cadence.VariableFrame.SkipResimWithinCm; default 0.01, the stock cadence.StateCache.ScaleThreshold. An absolute difference, not a ratio: content far from unit scale needs its own value."),
		ECVF_Default);

	int32 GAlignEveryAuthoritativeSlot = 1;
	FAutoConsoleVariableRef CVarAlignEveryAuthoritativeSlot(
		TEXT("cadence.VariableFrame.AlignEveryAuthoritativeSlot"),
		GAlignEveryAuthoritativeSlot,
		TEXT("Variable frame, client. 1 (default): a resim also aligns every later replayed slot that holds server state, as it does the rewind\n")
		TEXT("slot, so several server states landing in one frame (network jitter) stop correcting by up to a frame of movement.\n")
		TEXT("0: only the rewind slot is aligned."),
		ECVF_Default);

	int32 GStepWithPhysicsClock = 1;
	FAutoConsoleVariableRef CVarStepWithPhysicsClock(
		TEXT("cadence.VariableFrame.StepWithPhysicsClock"),
		GStepWithPhysicsClock,
		TEXT("Variable frame. 1 (default): a client's predicted handlers and every frame's replay record step by the time the physics clock advances,\n")
		TEXT("dilation included (network time dilation on a client, catch-up on a server), so the state keeps to the instant its stamp names. 0: the\n")
		TEXT("world delta, which dilation leaves alone, so a client's state drifts from its stamp while its clock is dilated."),
		ECVF_Default);

	int32 GCadenceGTResimDebugLog = 0;
	FAutoConsoleVariableRef CVarCadenceGTResimDebugLog(
		TEXT("cadence.GTResim.Debug.Log"),
		GCadenceGTResimDebugLog,
		TEXT("When non-zero, logs each Cadence game-thread resim: the actor, the frame it was rewound to, and the\n")
		TEXT("replayed frame span."),
		ECVF_Default);

	int32 GCadenceDebugOnScreen = 0;
	FAutoConsoleVariableRef CVarCadenceDebugOnScreen(
		TEXT("cadence.Debug.OnScreen"),
		GCadenceDebugOnScreen,
		TEXT("When non-zero, draws one on-screen line per driven world: sim frame, server frame, sub-tick count,\n")
		TEXT("dilation, tick offset, resims/second, last resim depth, GT-replay frames, and the cumulative clamp\n")
		TEXT("count with the simulated time it discarded. One row per world, so a dedicated server plus two clients\n")
		TEXT("in one process each get their own."),
		ECVF_Default);

	float GCadenceInputSubscriptionIdGraceSeconds = 1.0f;
	FAutoConsoleVariableRef CVarCadenceInputSubscriptionIdGraceSeconds(
		TEXT("cadence.Input.SubscriptionIdGraceSeconds"),
		GCadenceInputSubscriptionIdGraceSeconds,
		TEXT("Server: seconds a new input subscription is named by object reference in the S->C fan-out before its\n")
		TEXT("replication ID is used, so an observer that has not received the subscription yet can still resolve it."),
		ECVF_Default);

	int32 GCadenceDebugFanOutHoldbackFrames = 0;
	FAutoConsoleVariableRef CVarCadenceDebugFanOutHoldbackFrames(
		TEXT("cadence.Debug.FanOutHoldbackFrames"),
		GCadenceDebugFanOutHoldbackFrames,
		TEXT("SERVER dev override: withhold the newest N frames from every S->C input fan-out window, which is what a\n")
		TEXT("N-frame fan-out delay looks like to a client (the input heartbeat is held back by the same N). Forces sim\n")
		TEXT("proxies onto the held-forward path on demand instead of only under real jitter; ReplicationWindow - 1 is the\n")
		TEXT("lost-release repro (the heartbeat must release the hold). Set it at or above cadence.Input.ReplicationWindow\n")
		TEXT("to starve proxies entirely. 0 = off. Pairs with cadence.Debug.DropInputPercent on the client side."),
		ECVF_Cheat);

	FAutoConsoleCommand GCadenceDumpStateCommand(
		TEXT("cadence.Debug.DumpState"),
		TEXT("Log the Cadence driver state for EVERY world in this process: engagement, sim/server frame, tick offset, "
			"last frame's accumulator, resim rate + totals, the clamp toll, and the per-connection SpawnedManagers "
			"registry. Every world, not just the local one, because the failures worth dumping are the ones where the "
			"server's view and a client's view disagree - and in single-process PIE both are right here."),
		FConsoleCommandDelegate::CreateLambda([]()
		{
			if (GEngine == nullptr)
			{
				return;
			}
			int32 NumDumped = 0;
			for (const FWorldContext& Context : GEngine->GetWorldContexts())
			{
				if (const UWorld* World = Context.World())
				{
					if (const UCadenceSubsystem* Cadence = World->GetSubsystem<UCadenceSubsystem>())
					{
						Cadence->DumpState();
						++NumDumped;
					}
				}
			}
			if (NumDumped == 0)
			{
				UE_LOGF(LogCadence, Display, "cadence.Debug.DumpState: no world has a Cadence subsystem (gameplay worlds only).");
			}
		}));

	static_assert(UCadencePlayerInput::DefaultMaxRecordedFrames >= UE::Cadence::HistoryFrames, "The recorder's default depth must cover Cadence's history depth");

	/** Lowest fixed step we will honor, to guard against divide-by-zero / absurd substep counts. */
	constexpr double CadenceMinFixedDeltaTime = 1.0 / 1000.0;

	/** CadenceWorldTag in CadenceLog.h: client-manager logs need per-world context in PIE. */


	/** Validate what Cadence cannot set for itself; the fixed step is not checked here because Cadence pushes cadence.FixedDeltaTime onto the solver rather than inheriting one. */
	bool ValidateCadencePhysicsConfig(const UWorld* World, double FixedDeltaTime, bool bVariableFrame, TArray<FString>& OutFailures)
	{
		const UPhysicsSettings* PhysicsSettings = UPhysicsSettings::Get();
		if (PhysicsSettings == nullptr)
		{
			OutFailures.Add(TEXT("UPhysicsSettings is unavailable"));
			return false;
		}

		/** The tick-offset handshake, and with it input stamping and state correction, runs only with physics prediction on. */
		if (!PhysicsSettings->PhysicsPrediction.bEnablePhysicsPrediction)
		{
			OutFailures.Add(TEXT("PhysicsPrediction.bEnablePhysicsPrediction must be on; without it no tick offset is assigned, so no input is frame-stamped and no state is corrected"));
		}

		/** Vetoes the fixed step no matter what the solver's dt is, and Cadence has nothing to override it with. */
		if (Chaos::ForceDisableAsyncPhysics != 0)
		{
			OutFailures.Add(TEXT("p.ForceDisableAsyncPhysics must be 0; it disables the fixed timestep the sub-tick loop and the resim both need"));
		}

		const double MaxPhysicsDt = PhysicsSettings->MaxPhysicsDeltaTime;
		if (bVariableFrame)
		{
			/** The physics frame is the variable frame's only cross-machine clock, so the solver must step its own fixed dt. */
			if (!PhysicsSettings->bTickPhysicsAsync)
			{
				OutFailures.Add(TEXT("bTickPhysicsAsync must be on: the variable frame stamps state and input with the async fixed physics step"));
			}
		}
		/** FChaosScene::SetUpForFrame clamps the delta it hands the solver to this, which would shorten every Cadence sub-tick. */
		else if (MaxPhysicsDt > 0.0 && (MaxPhysicsDt + 1.e-4) < FixedDeltaTime)
		{
			OutFailures.Add(FString::Printf(TEXT("MaxPhysicsDeltaTime (%.5f) must be >= cadence.FixedDeltaTime (%.5f)"), MaxPhysicsDt, FixedDeltaTime));
		}

		/** The engine stands the driver down under PIE fixed-FPS, so engaging would leave World->Tick stepping a solver Cadence has taken. */
		const FWorldContext* WorldContext = (GEngine != nullptr && World != nullptr) ? GEngine->GetWorldContextFromWorld(World) : nullptr;
		if (WorldContext != nullptr && WorldContext->PIEFixedTickSeconds > 0.f)
		{
			OutFailures.Add(FString::Printf(TEXT("PIE fixed-FPS (ServerFixedFPS/ClientFixedFPS, PIEFixedTickSeconds=%.4f) must be unset; it is a fixed-tick accumulator of its own and cannot be nested with Cadence's"), WorldContext->PIEFixedTickSeconds));
		}

		return OutFailures.Num() == 0;
	}

	Chaos::FPhysicsSolver* CadenceResolveSolver(const UWorld* World)
	{
		FPhysScene* PhysScene = World ? World->GetPhysicsScene() : nullptr;
		return PhysScene ? PhysScene->GetSolver() : nullptr;
	}

	/** One cadence.Debug.Reports resim report for a client's game-thread replay, on its own or interleaved with a Cadence-driven physics resim; CpuSeconds runs from StartCycles, HeadStatesBefore, read before the rewind, gives how far the replay moved each tracked object, and RewindErrorCm is the aligned error at the rewind slot when the drive measured it. */
	void ReportResim(const UWorld* World, uint64 RewindFrame, uint64 HeadFrame, int32 ReplayedFrames, int32 NumTargets, uint64 StartCycles, UCadenceStateCacheSubsystem* StateCache, const TArray<FCadenceTrackedState>& HeadStatesBefore, bool bSkipped, double RewindErrorCm = -1.0)
	{
		if (!UE::Cadence::Reports::IsEnabled())
		{
			return;
		}
		FCadenceResimReport Report;
		Report.World = World;
		Report.RewindFrame = RewindFrame;
		Report.HeadFrame = HeadFrame;
		Report.ReplayedFrames = ReplayedFrames;
		Report.NumTargets = NumTargets;
		Report.bSkipped = bSkipped;
		Report.RewindErrorCm = RewindErrorCm;
		Report.CpuSeconds = FPlatformTime::ToSeconds64(FPlatformTime::Cycles64() - StartCycles);
		if (StateCache != nullptr)
		{
			TArray<FCadenceTrackedState> HeadStatesAfter;
			StateCache->ReadTrackedStates(HeadStatesAfter);
			for (const FCadenceTrackedState& Before : HeadStatesBefore)
			{
				const FCadenceTrackedState* After = HeadStatesAfter.FindByPredicate([&Before](const FCadenceTrackedState& Candidate) { return Candidate.Object == Before.Object; });
				if (After == nullptr)
				{
					continue;
				}
				FCadenceHeadCorrection& Correction = Report.HeadCorrections.AddDefaulted_GetRef();
				Correction.Object = Before.Object.Get();
				Correction.PosCm = FVector::Dist(Before.State.X, After->State.X);
				Correction.RotDeg = FMath::RadiansToDegrees(Before.State.R.AngularDistance(After->State.R));
				const FVector Heading = (Before.State.V.SizeSquared() > 1.0) ? Before.State.V.GetSafeNormal() : Before.State.R.GetForwardVector();
				Correction.AlongHeadingCm = FVector::DotProduct(After->State.X - Before.State.X, Heading);
				Report.MinAlongHeadingCm = FMath::Min(Report.MinAlongHeadingCm, Correction.AlongHeadingCm);
				if (Correction.PosCm > Report.MaxHeadCorrectionCm)
				{
					Report.MaxHeadCorrectionCm = Correction.PosCm;
					Report.MaxHeadCorrectionObject = Correction.Object;
				}
			}
		}
		UE::Cadence::Reports::BroadcastResim(Report);
	}

	/** Fills FrameInfo's Results fields from World's solver, read after the frame's tick with the clock's CarrySeconds past its last dispatched step of StepSeconds; FrameInfo's PhysicsStepsDispatched is set. */
	void FillFrameInfoResultsState(FCadenceVDFrameInfo& FrameInfo, const UWorld* World, double CarrySeconds, double StepSeconds)
	{
		const Chaos::FPhysicsSolver* Solver = CadenceResolveSolver(World);
		if (Solver == nullptr)
		{
			return;
		}

		const bool bInterpolated = Solver->IsUsingAsyncResults() && Chaos::UseAsyncInterpolation != 0;
		FrameInfo.SetResultsState(
			static_cast<double>(Solver->GetPhysicsResultsTime_External()),
			CarrySeconds,
			StepSeconds,
			bInterpolated,
			Solver->GetAsyncInterpolationMultiplier());
	}

	/** Every rigid body whose pending game-thread writes, still in the forward producer, include a force or torque. */
	void ForEachRigidWithPendingForce(Chaos::FPhysicsSolver& Solver, TFunctionRef<void(Chaos::FPBDRigidParticle&)> Visit)
	{
		Chaos::FChaosMarshallingManager& Marshalling = Solver.GetMarshallingManager();
		UE_CHAOS_ASYNC_INITBODY_READSCOPELOCK(Marshalling.GetMarshallingManagerLock());

		Chaos::FPushPhysicsData* Producer = Marshalling.GetProducerData_External();
		if (Producer == nullptr)
		{
			return;
		}

		Producer->DirtyProxiesDataBuffer.ForEachProxy([&Visit](int32 /*DataIdx*/, Chaos::FDirtyProxy& Dirty)
		{
			if (Dirty.Proxy == nullptr || Dirty.Proxy->GetType() != EPhysicsProxyType::SingleParticleProxy)
			{
				return;
			}

			Chaos::FGeometryParticle* Particle = static_cast<Chaos::FSingleParticlePhysicsProxy*>(Dirty.Proxy)->GetParticle_LowLevel();
			Chaos::FPBDRigidParticle* Rigid = (Particle != nullptr && Particle->IsDirty(Chaos::EChaosPropertyFlags::Dynamics)) ? Particle->CastToRigidParticle() : nullptr;
			if (Rigid != nullptr)
			{
				Visit(*Rigid);
			}
		});
	}

	void ForEachBodyWithPendingForce(Chaos::FPhysicsSolver& Solver, TFunctionRef<void(const Chaos::FGeometryParticle&)> Visit)
	{
		ForEachRigidWithPendingForce(Solver, [&Visit](Chaos::FPBDRigidParticle& Rigid) { Visit(Rigid); });
	}
}

UE::Cadence::FCadenceHistoryBudget UE::Cadence::FCadenceHistoryBudget::Compute(double InStepSeconds, bool bVariableFrame)
{
	return Compute(InStepSeconds, bVariableFrame, static_cast<double>(GHistoryMaxResimDepthTime));
}

UE::Cadence::FCadenceHistoryBudget UE::Cadence::FCadenceHistoryBudget::Compute(double InStepSeconds, bool bVariableFrame, double InDepthSeconds)
{
	FCadenceHistoryBudget Budget;
	Budget.DepthSeconds = FMath::Max(0.1, InDepthSeconds);
	Budget.StepSeconds = (InStepSeconds > 0.0) ? InStepSeconds : (1.0 / 30.0);
	Budget.MaxFrameRate = bVariableFrame ? FMath::Clamp(GHistoryMaxFrameRate, 30, 1000) : FMath::Max(1, FMath::RoundToInt32(1.0 / Budget.StepSeconds));
	/** One record more than the depth needs: a ring reaches back its capacity less the live slot. */
	auto Records = [](double Seconds, double RecordSeconds)
	{
		return FMath::Clamp(FMath::CeilToInt32(Seconds / RecordSeconds) + 1, 8, HistoryFrames);
	};
	Budget.StepRecords = Records(Budget.DepthSeconds, Budget.StepSeconds);
	/** The fixed tick captures every step; the variable frame at most CaptureFractionsPerStep times per step, spaced by the depth over the slots, so the slots cover the depth at any frame rate. */
	Budget.CaptureFractionsPerStep = bVariableFrame ? FMath::Clamp(GVariableFrameCacheFractionsPerFixedStep, 1, 16) : 1;
	/** The captures a source keeps are capped on their own, below the ring ceiling: the variable frame spreads them to keep the depth, the fixed tick shortens its state history to the cap. */
	Budget.MaxStateCaptures = FMath::Clamp(GHistoryMaxStateCaptures, 8, HistoryFrames);
	Budget.StateSlots = FMath::Min(Budget.StepRecords * Budget.CaptureFractionsPerStep, Budget.MaxStateCaptures);
	Budget.CaptureSpacingSeconds = bVariableFrame ? Budget.DepthSeconds / static_cast<double>(Budget.StateSlots) : 0.0;
	Budget.FrameRecords = bVariableFrame ? Records(Budget.DepthSeconds, 1.0 / static_cast<double>(Budget.MaxFrameRate)) : Budget.StepRecords;
	Budget.RemoteInputRecords = FMath::Min(2 * Budget.StepRecords, HistoryFrames);
	Budget.MaxInputFrameLead = Budget.RemoteInputRecords / 2;
	return Budget;
}

void UCadenceSubsystem::ApplySolverStepMode(UWorld* World)
{
	if (SavedThreadingMode.IsSet())
	{
		return;
	}

	Chaos::FPhysicsSolver* Solver = CadenceResolveSolver(World);
	if (Solver == nullptr)
	{
		/** Not a warning: a world engages before its physics scene exists, and the first sub-tick declares again once there is a solver to declare to. */
		UE_CADENCE_LOG(Verbose, "Step mode: no solver for this world yet, deferring the synchronous fixed-step declaration");
		return;
	}

	SavedThreadingMode = Solver->GetThreadingMode();
	SavedStepMode = Solver->GetStepMode();
	SavedFixedDeltaTime = (double)Solver->GetFixedDeltaTime();
	const bool bWasUsingAsyncResults = Solver->IsUsingAsyncResults();

	Solver->SetThreadingMode_External(Chaos::EThreadingModeTemp::SingleThread);

	/** Cadence owns the rate (the server's on a client, cadence.FixedDeltaTime elsewhere) whatever the project settings asked for; FixedSync, so each whole step is stepped and synced in its sub-tick. */
	RequestedFixedDeltaTime = GetDesiredFixedDeltaTime();
	AppliedFixedDeltaTime = RequestedFixedDeltaTime;
	Solver->SetStepMode(Chaos::EPhysicsSolverStepMode::FixedSync, AppliedFixedDeltaTime);

	UE_CADENCE_LOG(Log, "Step mode: solver stepping is Cadence's - fixed dt %.8f (was %.8f, async results %d), single-threaded, synchronous.",
		AppliedFixedDeltaTime, SavedFixedDeltaTime, bWasUsingAsyncResults ? 1 : 0);

	WarnIfRewindHistoryExceedsRings(Solver);
}

void UCadenceSubsystem::WarnIfRewindHistoryExceedsRings(Chaos::FPhysicsSolver* Solver) const
{
	const Chaos::FRewindData* RewindData = Solver ? Solver->GetRewindData() : nullptr;
	if (RewindData == nullptr)
	{
		return;
	}

	/** The state captures count as frames only where every step is one; spaced captures cover the depth the frame records do. */
	const int32 StateFrames = (HistoryBudget.CaptureSpacingSeconds > 0.0) ? HistoryBudget.FrameRecords : HistoryBudget.StateSlots;
	const int32 RingFrames = FMath::Min3(HistoryBudget.FrameRecords, HistoryBudget.RemoteInputRecords, StateFrames);
	if (RewindData->Capacity() > RingFrames)
	{
		UE_CADENCE_LOG(Warning, "The solver keeps %d frames of rewind history but Cadence's state and input rings hold %d: a physics resim older than %d frames cannot rewind the game thread or re-fire input with it. Lower PhysicsPrediction.MaxSupportedLatencyPrediction or accept physics-only resims that deep.",
			RewindData->Capacity(), RingFrames, RingFrames);
	}

	const int32 ResimReachFrames = FMath::Min(RewindData->Capacity(), RingFrames);
	const int32 RecordedFrames = UCadencePlayerInput::GetMaxRecordedFrames();
	if (RecordedFrames < ResimReachFrames)
	{
		UE_CADENCE_LOG(Warning, "CadenceInput.MaxRecordedFrames is %d, shallower than the %d frames a resim can reach back: a deeper resim cannot replay local input. Raise it to at least %d.",
			RecordedFrames, ResimReachFrames, ResimReachFrames);
	}
}

void UCadenceSubsystem::RestoreSolverStepMode(UWorld* World)
{
	if (!SavedThreadingMode.IsSet())
	{
		return;
	}

	if (Chaos::FPhysicsSolver* Solver = CadenceResolveSolver(World))
	{
		Solver->SetThreadingMode_External(SavedThreadingMode.GetValue());

		Solver->SetStepMode(SavedStepMode, SavedFixedDeltaTime);
	}

	SavedThreadingMode.Reset();
	SavedStepMode = Chaos::EPhysicsSolverStepMode::VariableSync;
	SavedFixedDeltaTime = -1.0;
	AppliedFixedDeltaTime = 0.0;
	RequestedFixedDeltaTime = 0.0;
}

double UCadenceSubsystem::ReconcileSolverFixedDeltaTime(Chaos::FPhysicsSolver* Solver)
{
	const double DesiredFixedDeltaTime = GetDesiredFixedDeltaTime();
	const double SolverFixedDeltaTime = (double)Solver->GetFixedDeltaTime();

	/** Any other mode banks time or steps the raw delta, which a sub-tick that must step and sync once cannot survive. */
	if (Solver->GetStepMode() != Chaos::EPhysicsSolverStepMode::FixedSync)
	{
		const double KeptFixedDeltaTime = SolverFixedDeltaTime > 0.0 ? SolverFixedDeltaTime : AppliedFixedDeltaTime;
		UE_CADENCE_LOG(Warning, "Solver's step mode was switched by something other than Cadence; switching it back to synchronous fixed dt %.8f.",
			KeptFixedDeltaTime);

		Solver->SetStepMode(Chaos::EPhysicsSolverStepMode::FixedSync, KeptFixedDeltaTime);
	}

	/** The desired step moved (cadence.FixedDeltaTime, or the server's on a client), so Cadence is the one changing the rate. */
	if (DesiredFixedDeltaTime != RequestedFixedDeltaTime)
	{
		UE_CADENCE_LOG(Log, "Fixed step changed by %ls: %.8f -> %.8f (pushed to the solver).",
			(GetWorld() != nullptr && GetWorld()->GetNetMode() == NM_Client) ? TEXT("the server's config") : TEXT("cadence.FixedDeltaTime"),
			AppliedFixedDeltaTime, DesiredFixedDeltaTime);

		RequestedFixedDeltaTime = DesiredFixedDeltaTime;
		AppliedFixedDeltaTime = DesiredFixedDeltaTime;
		Solver->SetFixedDeltaTime(AppliedFixedDeltaTime);
		RelatchHistoryBudget(AppliedFixedDeltaTime);
	}
	else if (SolverFixedDeltaTime != AppliedFixedDeltaTime)
	{
		const bool bClientWorld = GetWorld() != nullptr && GetWorld()->GetNetMode() == NM_Client;
		if (SolverFixedDeltaTime >= CadenceMinFixedDeltaTime && !bClientWorld)
		{
			/** Something outside Cadence moved the solver's step; follow it rather than fight over it, so the 1 sub-tick : 1 step pairing holds at the new rate (a client never adopts: the server's step wins). */
			UE_CADENCE_LOG(Log, "Fixed step changed on the solver by something other than Cadence: %.8f -> %.8f (adopted).",
				AppliedFixedDeltaTime, SolverFixedDeltaTime);

			AppliedFixedDeltaTime = SolverFixedDeltaTime;
			RelatchHistoryBudget(AppliedFixedDeltaTime);
		}
		else
		{
			/** Not a step Cadence can drive (a negative dt is the solver's "no fixed step", or a client's step differing from the server's), so put ours back. */
			UE_CADENCE_LOG(Warning, "Solver's fixed step became %.8f, which Cadence cannot drive here; restoring %.8f.",
				SolverFixedDeltaTime, AppliedFixedDeltaTime);

			Solver->SetFixedDeltaTime(AppliedFixedDeltaTime);
		}
	}

	return AppliedFixedDeltaTime;
}

void UCadenceSubsystem::RelatchHistoryBudget(double StepSeconds)
{
	HistoryBudget = UE::Cadence::FCadenceHistoryBudget::Compute(StepSeconds, EngagedFrameModel == ECadenceFrameModel::VariableFrame, BudgetDepthSeconds());
	ObservedInputFrames.Reset();
	UE_CADENCE_LOG(Log, "Cadence history latched again for the %.1f Hz step: %d step records, %d remote input records, input lead %lld steps, %d state slots; the rings start over at the new size.",
		1.0 / HistoryBudget.StepSeconds, HistoryBudget.StepRecords, HistoryBudget.RemoteInputRecords, static_cast<long long>(HistoryBudget.MaxInputFrameLead), HistoryBudget.StateSlots);
	/** A rewind history Cadence sized holds the old step's frames at an explicit size the solver never re-derives: the next frame starts it over. */
	bRewindCaptureFresh = false;
	WarnIfStateCapturesCapped();
	HistoryBudgetChanged.Broadcast();
}

void UCadenceSubsystem::WarnIfStateCapturesCapped() const
{
	/** Spaced captures keep the depth however few they are; captures of every step cannot, so a fixed tick short of the depth says so. */
	if (HistoryBudget.CaptureSpacingSeconds > 0.0 || HistoryBudget.StateSlots >= HistoryBudget.StepRecords)
	{
		return;
	}
	UE_CADENCE_LOG(Warning, "cadence.History.MaxStateCaptures (%d) is below the %d steps cadence.History.MaxResimDepthTime asks for: the fixed tick captures every step, so its state history covers %.2f s of the %.2f s depth.",
		HistoryBudget.MaxStateCaptures, HistoryBudget.StepRecords, UE::Cadence::FCadenceHistoryBudget::SecondsCovered(HistoryBudget.StateSlots, HistoryBudget.StepSeconds), HistoryBudget.DepthSeconds);
}

double UCadenceSubsystem::BudgetDepthSeconds() const
{
	/** A client sizes from the depth the server announced, so the stamps the server accepts always fit its rings; the server and a standalone world from the cvar. */
	return (ServerHistoryDepthSeconds > 0.0) ? ServerHistoryDepthSeconds : static_cast<double>(GHistoryMaxResimDepthTime);
}

UCadenceSubsystem* UCadenceSubsystem::GetActiveFor(const UWorld* World)
{
	/** Hot path: one subsystem lookup, query only - validation and installation happen in TryEngage/Disengage. */
	UCadenceSubsystem* Subsystem = World ? World->GetSubsystem<UCadenceSubsystem>() : nullptr;
	return (Subsystem != nullptr && Subsystem->bRunning) ? Subsystem : nullptr;
}

bool UCadenceSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	/** Gameplay worlds only (Game and PIE), not editor/preview/inactive. */
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

uint64 UCadenceSubsystem::GetCadenceFrameNumber(const UWorld* World)
{
	if (World == nullptr)
	{
		return 0;
	}
	const UCadenceSubsystem* Cadence = World->GetSubsystem<UCadenceSubsystem>();
	return Cadence ? Cadence->GetCadenceFrameNumber() : 0;
}

uint64 UCadenceSubsystem::GetCadenceServerFrameNumber(const UWorld* World)
{
	/** Under the variable frame the cross-machine frame is the physics one, which a client can only name once stock netphys assigned its offset. */
	if (const UCadenceSubsystem* VariableCadence = GetActiveFor(World); VariableCadence != nullptr && VariableCadence->EngagedFrameModel == ECadenceFrameModel::VariableFrame)
	{
		if (!GetNetworkPhysicsOffset(World).IsSet())
		{
			return 0;
		}

		int64 Step = 0;
		double Fraction = 0.0;
		DecodeStamp(static_cast<int64>(VariableCadence->GetPhysicsStateFrame()), Step, Fraction);
		return (Step > 0) ? static_cast<uint64>(Step) : 0;
	}

	const uint64 LocalFrame = GetCadenceFrameNumber(World);

	/** No net-mode test: GetTickOffset handles it; unset offset means handshake incomplete, report 0 not LocalFrame+0. */
	const TOptional<int32> Offset = UE::Cadence::GetTickOffset(World);
	if (!Offset.IsSet())
	{
		return 0;
	}

	/** Offset is int32 and can be negative. */
	const int64 ServerFrame = static_cast<int64>(LocalFrame) + static_cast<int64>(Offset.GetValue());
	return (ServerFrame > 0) ? static_cast<uint64>(ServerFrame) : 0;
}

void UCadenceSubsystem::SetCurrentDilation(float InDilation)
{
	CurrentDilation = FMath::Clamp(InDilation, MinDilation, MaxDilation);
}

bool UCadenceSubsystem::IsVariableFrame(const UWorld* World)
{
	const UCadenceSubsystem* Cadence = GetActiveFor(World);
	return Cadence != nullptr && Cadence->EngagedFrameModel == ECadenceFrameModel::VariableFrame;
}

bool UCadenceSubsystem::IsVariableFrameResimAlways()
{
	return GCadenceVariableFrameResimAlways != 0;
}

bool UCadenceSubsystem::ReadPhysicsClock(const UWorld* World, int32& OutDispatchedSteps, double& OutCarrySeconds, double& OutStepSeconds) const
{
	Chaos::FPhysicsSolver* Solver = CadenceResolveSolver(World);
	if (Solver == nullptr)
	{
		return false;
	}

	/** The internal step is the one the next dispatch produces, so it counts the steps dispatched so far; the carry is the game-thread time past the last of them. */
	OutDispatchedSteps = Solver->GetMarshallingManager().GetInternalStep_External();
	OutCarrySeconds = static_cast<double>(Solver->GetAccumulatedTime());
	OutStepSeconds = static_cast<double>(Solver->GetAsyncDeltaTime());
	return OutStepSeconds > 0.0;
}

TOptional<int32> UCadenceSubsystem::GetNetworkPhysicsOffset(const UWorld* World)
{
	if (World == nullptr)
	{
		return TOptional<int32>();
	}

	if (World->GetNetMode() != NM_Client)
	{
		return TOptional<int32>(0);
	}

	/** Assigned is the controller's word; the value is the scene's, which is what stamps this client's input. */
	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		const APlayerController* PC = It->Get();
		if (PC != nullptr && PC->IsLocalController())
		{
			return PC->GetNetworkPhysicsTickOffsetAssigned()
				? TOptional<int32>(UE::NetworkPhysicsUtils::GetNetworkPhysicsTickOffset_External(World))
				: TOptional<int32>();
		}
	}

	return TOptional<int32>();
}

uint64 UCadenceSubsystem::GetPhysicsStateFrame() const
{
	const UWorld* World = GetWorld();
	int32 DispatchedSteps = 0;
	double CarrySeconds = 0.0;
	double StepSeconds = 0.0;
	if (!ReadPhysicsClock(World, DispatchedSteps, CarrySeconds, StepSeconds))
	{
		return 0;
	}

	/** The state sits at the game-thread instant: the last dispatched step plus the carry into the next, which the stamp keeps as a fraction. */
	const int64 Step = static_cast<int64>(DispatchedSteps) + static_cast<int64>(GetNetworkPhysicsOffset(World).Get(0));
	if (Step <= 0)
	{
		return 0;
	}
	return static_cast<uint64>(EncodeStamp(Step, CarrySeconds / StepSeconds));
}

/** The delta the scene advances by inside the tick: the frame delta as UWorld::Tick dilates and clamps it, under the scene's network time scale; the physics settings' own clamp sits far above a frame under physics prediction. */
static double CadenceFrameDeltaForPhysics(const UWorld* World, float OuterDt)
{
	AWorldSettings* Settings = World->GetWorldSettings();
	double Delta = (Settings != nullptr) ? Settings->FixupDeltaSeconds(OuterDt * Settings->GetEffectiveTimeDilation(), OuterDt) : static_cast<double>(OuterDt);
	if (const FPhysScene* PhysScene = World->GetPhysicsScene())
	{
		Delta *= PhysScene->GetNetworkDeltaTimeScale();
	}
	return Delta;
}

int64 UCadenceSubsystem::PredictForwardFrameEndStamp(int32 DispatchedSteps, double CarrySeconds, double StepSeconds, double FrameDelta) const
{
	if (DispatchedSteps <= 0 || StepSeconds <= 0.0)
	{
		return INDEX_NONE;
	}

	const double EndPosition = (CarrySeconds + FrameDelta) / StepSeconds;
	const double EndWhole = FMath::FloorToDouble(EndPosition);
	return EncodeStamp(static_cast<int64>(DispatchedSteps) + static_cast<int64>(EndWhole), EndPosition - EndWhole);
}

float UCadenceSubsystem::GetForwardFrameDeltaSeconds() const
{
	/** Read when asked, inside the tick: a dilation acknowledged in this frame's net dispatch has reached the scene by then, where a value taken before the tick missed it. */
	if (ForwardFrameOuterDt <= 0.0f || GStepWithPhysicsClock == 0)
	{
		return 0.0f;
	}
	return static_cast<float>(CadenceFrameDeltaForPhysics(GetWorld(), ForwardFrameOuterDt));
}

int32 UCadenceSubsystem::GetStampFractionBits()
{
	return GCadenceStampFractionBits;
}

int64 UCadenceSubsystem::EncodeStamp(int64 Step, double Fraction)
{
	const int32 Bits = GetStampFractionBits();
	const int64 Scale = int64(1) << Bits;
	const int64 Frac = FMath::Clamp(static_cast<int64>(FMath::FloorToInt64(Fraction * static_cast<double>(Scale))), int64(0), Scale - 1);
	return (Step << Bits) | Frac;
}

void UCadenceSubsystem::DecodeStamp(int64 Encoded, int64& OutStep, double& OutFraction)
{
	const int32 Bits = GetStampFractionBits();
	const int64 Scale = int64(1) << Bits;
	OutStep = Encoded >> Bits;
	OutFraction = static_cast<double>(Encoded & (Scale - 1)) / static_cast<double>(Scale);
}

double UCadenceSubsystem::GetPhysicsStepSeconds(const UWorld* World)
{
	const Chaos::FPhysicsSolver* Solver = CadenceResolveSolver(World);
	return (Solver != nullptr && Solver->IsUsingFixedDt()) ? static_cast<double>(Solver->GetAsyncDeltaTime()) : 0.0;
}

bool UCadenceSubsystem::MapLocalFrameToServerInputFrame(uint64 LocalFrame, uint64& OutServerFrame) const
{
	const UWorld* World = GetWorld();
	if (EngagedFrameModel != ECadenceFrameModel::VariableFrame || World == nullptr || World->GetNetMode() != NM_Client)
	{
		return false;
	}

	/** A slot's recorded stamp first, since a replay renumbers the frame counter; the live frame has no slot yet and uses this frame's clock. */
	int64 Stamp = INDEX_NONE;
	const UCadenceStateCacheSubsystem* Cache = UCadenceStateCacheSubsystem::GetActiveFor(World);
	const FCadenceFrameMeta* Meta = Cache ? Cache->FindFrameMeta(LocalFrame) : nullptr;
	if (Meta != nullptr && Meta->ServerStamp != INDEX_NONE)
	{
		Stamp = Meta->ServerStamp;
	}
	else if (LocalFrame == CadenceFrameNumber)
	{
		Stamp = CurrentFrameServerStamp;
	}
	if (Stamp <= 0)
	{
		return false;
	}
	OutServerFrame = static_cast<uint64>(Stamp);
	return true;
}

bool UCadenceSubsystem::MapLocalFrameToStepFraction(uint64 LocalFrame, float& OutFraction) const
{
	const UWorld* World = GetWorld();
	if (EngagedFrameModel != ECadenceFrameModel::VariableFrame || World == nullptr || World->GetNetMode() != NM_Client)
	{
		return false;
	}

	/** As MapLocalFrameToServerInputFrame: the slot's recorded carry first, the live frame's own clock otherwise. */
	const UCadenceStateCacheSubsystem* Cache = UCadenceStateCacheSubsystem::GetActiveFor(World);
	const FCadenceFrameMeta* Meta = Cache ? Cache->FindFrameMeta(LocalFrame) : nullptr;
	double Carry = 0.0;
	if (Meta != nullptr && Meta->ServerStamp != INDEX_NONE)
	{
		Carry = Meta->CarrySeconds;
	}
	else if (LocalFrame == CadenceFrameNumber)
	{
		Carry = CurrentFrameCarrySeconds;
	}
	else
	{
		return false;
	}
	const double StepSeconds = CurrentFrameStepSeconds > 0.0 ? CurrentFrameStepSeconds : GetPhysicsStepSeconds(World);
	if (StepSeconds <= 0.0)
	{
		return false;
	}
	OutFraction = static_cast<float>(FMath::Clamp(Carry / StepSeconds, 0.0, 1.0));
	return true;
}

bool UCadenceSubsystem::MapServerInputFrameToLocal(uint64 ServerFrame, uint64& OutLocalFrame) const
{
	const UWorld* World = GetWorld();
	if (EngagedFrameModel != ECadenceFrameModel::VariableFrame || World == nullptr || World->GetNetMode() != NM_Client)
	{
		return false;
	}

	/** The earliest slot stamped at or past the step: the frame whose input the step carried. */
	const UCadenceStateCacheSubsystem* Cache = UCadenceStateCacheSubsystem::GetActiveFor(World);
	return Cache != nullptr && Cache->MapServerFrameToLocal(EncodeStamp(static_cast<int64>(ServerFrame), 0.0), OutLocalFrame);
}

int32 UCadenceSubsystem::GetReplicatedStateFrame(const UObject* Replicated) const
{
	if (EngagedFrameModel == ECadenceFrameModel::VariableFrame)
	{
		/** Inside the forward tick a write lands on the state the frame ends on: the clock read at the frame start plus what the scene advances by, read now so a time scale set earlier in this tick counts. */
		if (ForwardFrameStartSteps > 0)
		{
			const int64 EndStamp = PredictForwardFrameEndStamp(ForwardFrameStartSteps, ForwardFrameStartCarry, ForwardFrameStepSeconds, CadenceFrameDeltaForPhysics(GetWorld(), ForwardFrameOuterDt));
			if (EndStamp != INDEX_NONE)
			{
				return static_cast<int32>(EndStamp);
			}
		}
		return static_cast<int32>(GetPhysicsStateFrame());
	}

	/** A write in frame N, or a gather after it, is the state frame N+1 starts from: the frame the client's cache and FRewindData number it with. */
	return static_cast<int32>(CadenceFrameNumber + 1);
}

uint64 UCadenceSubsystem::ResolveRecorderFrameKey(const UWorld* World)
{
	if (const UCadenceSubsystem* Cadence = GetActiveFor(World))
	{
		return Cadence->CadenceFrameNumber;
	}
	return UE::WorldTickDriver::GetSimulationFrame(World);
}

uint64 UCadenceSubsystem::GetLocalInputFrameKey(const UWorld* World)
{
	return ResolveRecorderFrameKey(World);
}

void UCadenceSubsystem::ExecutePredictedStep(UWorld* World, float DeltaTime, const FCadenceActiveReplay* Replay)
{
	{
		/** ON_SCOPE_EXIT for bInTick (bitfield, no ref binding); an early return must not leave the world marked mid-tick. */
		const uint8 PreviousInTick = World->bInTick;
		World->bInTick = 1;
		ON_SCOPE_EXIT{ World->bInTick = PreviousInTick; };

		/** TickGroup affects kinematic deferral; TG_PrePhysics keeps the step's updates immediate. */
		TGuardValue<TEnumAsByte<ETickingGroup>> TickGroupGuard(World->TickGroup, TG_PrePhysics);

		/** A replayed frame's input re-fires first, where the forward frame's input preceded everything. */
		if (Replay != nullptr)
		{
			RefireReplayInput(*Replay);
		}

		PredictedStep.Broadcast(DeltaTime);
	}

	/** Grouped component moves land in this step, not a later one. */
	World->ProcessPendingGroupMoves();
}

void UCadenceSubsystem::RefireRecordedInput(UWorld* World, uint64 ReplayFrame, TConstArrayView<UObject*> ReplayObjects) const
{
	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		APlayerController* PC = It->Get();
		if (PC == nullptr || !PC->IsLocalController())
		{
			continue;
		}
		UCadencePlayerInput* Recorder = Cast<UCadencePlayerInput>(PC->PlayerInput);
		if (Recorder == nullptr)
		{
			/** Without UCadencePlayerInput a recorder outside Cadence may hold the frame, such as the Verse input CadenceSceneGraph records. */
			if (UCadenceInputSubsystem* InputBuffer = World->GetSubsystem<UCadenceInputSubsystem>(); InputBuffer != nullptr && InputBuffer->OnReplayLocalInput.IsBound())
			{
				const APawn* Pawn = PC->GetPawn();
				const bool bPawnReplayed = Pawn != nullptr && ReplayObjects.ContainsByPredicate([Pawn](const UObject* Object) { return Object == Pawn; });
				InputBuffer->OnReplayLocalInput.Broadcast(*PC, ReplayFrame, bPawnReplayed ? ECadenceReplayInput::LocalFullRecord : ECadenceReplayInput::LocalControllerRecord);
			}
			continue;
		}

		const APlayerState* PS = PC->PlayerState;
		Recorder->ResimulateFrame(ReplayFrame, [PC, PS, ReplayObjects](const FCadenceInputEventRecord& Record)
		{
			/** The controller's and player state's own bindings and those of a replayed object; UI and other stack components never re-fire. */
			const UInputComponent* Component = Record.InputComponent.Get();
			const AActor* Owner = Component ? Component->GetOwner() : nullptr;
			return Owner != nullptr && (Owner == PC || Owner == PS
				|| ReplayObjects.ContainsByPredicate([Owner](const UObject* Object) { return Object == Owner; }));
		});
	}
}

void UCadenceSubsystem::RunPartialPredictedStep(UWorld* World, UCadenceStateCacheSubsystem& StateCache, uint64 RewindFrame, TConstArrayView<UObject*> MovedObjects)
{
	UE::Cadence::FCadencePerfScope PartialStepScope(&PerfCounters, UE::Cadence::EPerfPhase::PartialStep);
	const FCadenceFrameMeta* Meta = StateCache.FindFrameMeta(RewindFrame);
	if (Meta == nullptr || Meta->AuthoritativeStamp == INDEX_NONE)
	{
		return;
	}

	int32 DispatchedSteps = 0;
	double CarrySeconds = 0.0;
	double StepSeconds = 0.0;
	if (!ReadPhysicsClock(World, DispatchedSteps, CarrySeconds, StepSeconds))
	{
		return;
	}

	/** The live slot (head + 1) has no record yet: its clock is the current one. */
	int64 SlotStamp = Meta->ServerStamp;
	double SlotCarrySeconds = Meta->CarrySeconds;
	if (SlotStamp == INDEX_NONE)
	{
		const TOptional<int32> Offset = GetNetworkPhysicsOffset(World);
		if (!Offset.IsSet())
		{
			return;
		}
		SlotStamp = static_cast<int64>(DispatchedSteps) + Offset.GetValue();
		SlotCarrySeconds = CarrySeconds;
	}

	/** Each source aligns from the instant of the server state it holds: two server frames can land in one slot, the transform a frame ahead of the predicts payload. */
	TArray<UObject*> SlotObjects;
	TArray<int64> SourceStamps;
	StateCache.GetAuthoritativeObjectsAtFrame(RewindFrame, SlotObjects, &SourceStamps);
	/** Only what the rewind moved can be aligned: a source left where it was holds its live state, not the slot. */
	for (int32 Index = SlotObjects.Num() - 1; Index >= 0; --Index)
	{
		if (!MovedObjects.Contains(SlotObjects[Index]))
		{
			SlotObjects.RemoveAt(Index);
			SourceStamps.RemoveAt(Index);
		}
	}
	if (SlotObjects.IsEmpty())
	{
		return;
	}
	ON_SCOPE_EXIT{ PartialStepObjects.Reset(); };

	/** Only the server's part of a slot needs the gap: the client-predicted part already sits at the slot's instant. */
	StateCache.SavePredictedOpaqueForAlignment(RewindFrame, MovedObjects);
	ON_SCOPE_EXIT{ StateCache.RestorePredictedOpaqueAfterAlignment(); };

	/** The tail of the frame before the slot: that is where the server's instant lies. */
	TGuardValue<uint64> FrameGuard(CadenceFrameNumber, (RewindFrame > 0) ? RewindFrame - 1 : 0);
	TGuardValue<bool> ResimulatingGuard(bResimulatingFrame, true);
	TGuardValue<bool> PartialGuard(bPartialStepActive, true);
	/** The slot's stamp is where the step ends; the driver reports it as the simulation frame while the step runs. */
	TGuardValue<int64> ReplayedStampGuard(ReplayedFrameStamp, (StepSeconds > 0.0) ? EncodeStamp(SlotStamp, SlotCarrySeconds / StepSeconds) : static_cast<int64>(INDEX_NONE));

	const double HeadTimeSeconds = World->TimeSeconds;
	const double HeadUnpausedTimeSeconds = World->UnpausedTimeSeconds;
	const double HeadRealTimeSeconds = World->RealTimeSeconds;
	const float HeadDeltaTimeSeconds = World->DeltaTimeSeconds;
	ON_SCOPE_EXIT
	{
		World->TimeSeconds = HeadTimeSeconds;
		World->UnpausedTimeSeconds = HeadUnpausedTimeSeconds;
		World->RealTimeSeconds = HeadRealTimeSeconds;
		World->DeltaTimeSeconds = HeadDeltaTimeSeconds;
	};
	if (Meta->FrameDt > 0.0)
	{
		World->TimeSeconds = Meta->TimeSeconds - Meta->FrameDt;
		World->UnpausedTimeSeconds = Meta->UnpausedTimeSeconds - Meta->FrameDt;
		World->RealTimeSeconds = Meta->RealTimeSeconds - Meta->FrameDt;
	}

	/** Bounded by what one slot can span: more means the stamps disagree, and no step is better than a wrong one. */
	const double MaxPartialDt = 2.0 * StepSeconds + FMath::Max(Meta->FrameDt, LastVariableFrameDt);

	/**
	 * The partial step's clock on its CVD frame info, when the frame open on the track is this partial step's (not a replay's, which can run
	 * the alignment step inside its own frame): it starts at the slot's server instant and steps to the slot's. Each distinct source stamp
	 * below steps on its own; the info carries the slot's stamp and, as its handler delta, the last step's dt.
	 */
	FCadenceVDFrameInfo* TrackFrameInfo = UE::Cadence::VD::GetOpenFrameInfo(*World);
	if (TrackFrameInfo != nullptr && TrackFrameInfo->ResimKind != FCadenceVDFrameInfo::ResimKindPartialStep)
	{
		TrackFrameInfo = nullptr;
	}
	if (TrackFrameInfo != nullptr)
	{
		int64 SlotServerStep = 0;
		double SlotServerFraction = 0.0;
		DecodeStamp(Meta->AuthoritativeStamp, SlotServerStep, SlotServerFraction);
		TrackFrameInfo->CarrySeconds = SlotServerFraction * StepSeconds;
		TrackFrameInfo->StepSeconds = StepSeconds;
		TrackFrameInfo->FrameDt = HeadDeltaTimeSeconds;
		TrackFrameInfo->TimeSeconds = World->TimeSeconds;
		if (SlotStamp > 0)
		{
			TrackFrameInfo->RewindSlotStamp = EncodeStamp(SlotStamp, SlotCarrySeconds / StepSeconds);
		}
	}
	TArray<int64, TInlineAllocator<4>> SteppedStamps;
	for (int32 Index = 0; Index < SlotObjects.Num(); ++Index)
	{
		/** A slot entry noted without its own stamp takes the frame's. */
		const int64 Stamp = (SourceStamps[Index] != INDEX_NONE) ? SourceStamps[Index] : Meta->AuthoritativeStamp;
		if (SteppedStamps.Contains(Stamp))
		{
			continue;
		}
		SteppedStamps.Add(Stamp);

		/** The server's instant: its step and the fraction of the next step its game thread had run. */
		int64 ServerStep = 0;
		double ServerFraction = 0.0;
		DecodeStamp(Stamp, ServerStep, ServerFraction);
		const int64 PartialSteps = SlotStamp - ServerStep;
		const double PartialDt = static_cast<double>(PartialSteps) * StepSeconds + SlotCarrySeconds - ServerFraction * StepSeconds;
		if (PartialDt <= UE_DOUBLE_SMALL_NUMBER || PartialDt > MaxPartialDt)
		{
			UE_CLOGF(PartialDt > MaxPartialDt, LogCadence, Verbose, "Partial step skipped at lf=%llu: %.4f s exceeds %.4f s (slot stamp %lld, server %lld)",
				(unsigned long long)RewindFrame, PartialDt, MaxPartialDt, (long long)SlotStamp, (long long)ServerStep);
			continue;
		}

		PartialStepObjects.Reset();
		{
			LLM_SCOPE_BYTAG(Cadence_Simulation);
			for (int32 Other = 0; Other < SlotObjects.Num(); ++Other)
			{
				const int64 OtherStamp = (SourceStamps[Other] != INDEX_NONE) ? SourceStamps[Other] : Meta->AuthoritativeStamp;
				if (OtherStamp == Stamp)
				{
					PartialStepObjects.Add(SlotObjects[Other]);
				}
			}
		}
		World->DeltaTimeSeconds = static_cast<float>(PartialDt);
		if (TrackFrameInfo != nullptr)
		{
			TrackFrameInfo->HandlerDeltaSeconds = static_cast<float>(PartialDt);
		}
		ExecutePredictedStep(World, static_cast<float>(PartialDt), nullptr);

		if (GCadenceGTResimDebugLog != 0)
		{
			UE_CADENCE_LOG(Log, "Partial step at lf=%llu: %.4f s (%lld step(s)) for %d object(s) (slot stamp %lld, server %lld + %.3f, carry %.4f)",
				(unsigned long long)RewindFrame, PartialDt, (long long)PartialSteps, PartialStepObjects.Num(), (long long)SlotStamp, (long long)ServerStep, ServerFraction, SlotCarrySeconds);
		}
	}
}

void UCadenceSubsystem::RunVariableFrame(UWorld* World, float OuterDt)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(Cadence_RunVariableFrame);

	check(IsInGameThread());
	check(World != nullptr);

	PerfCounters.BeginFrame();
	UE::Cadence::FCadencePerfScope FrameScope(&PerfCounters, UE::Cadence::EPerfPhase::Frame);

	/** Once per frame, before anything ticks: local players can join, leave or be replaced. */
	RefreshInputTickOrdering();

	if (World->IsPaused())
	{
		RunPausedFrame(World, OuterDt);
		return;
	}

	if (UCadenceStateCacheSubsystem* TrackingStateCache = UCadenceStateCacheSubsystem::GetActiveFor(World))
	{
		TrackingStateCache->SyncTrackedObjects();
	}

	const bool bIsClient = (World->GetNetMode() == NM_Client);

	/** The clock of the slot this frame starts from: nothing dispatched since the previous frame ended. */
	int32 DispatchedSteps = 0;
	double CarrySeconds = 0.0;
	double StepSeconds = 0.0;
	const bool bHasPhysicsClock = ReadPhysicsClock(World, DispatchedSteps, CarrySeconds, StepSeconds);
	/** The clock's step is the solver's: a budget latched for another step (the project's setting before the solver existed, or an override since) latches again. */
	if (bHasPhysicsClock && StepSeconds > 0.0 && !FMath::IsNearlyEqual(StepSeconds, HistoryBudget.StepSeconds, 1e-6))
	{
		RelatchHistoryBudget(StepSeconds);
	}
	const TOptional<int32> NetOffset = GetNetworkPhysicsOffset(World);
	/** A moved tick offset re-labels the held frames' clocks with it, as the fixed tick's offset mapping does, so the clocks stay one sequence under the current offset. */
	if (NetOffset.IsSet() && LastFrameNetOffset.IsSet() && NetOffset.GetValue() != LastFrameNetOffset.GetValue())
	{
		if (UCadenceStateCacheSubsystem* StampCache = UCadenceStateCacheSubsystem::GetActiveFor(World))
		{
			StampCache->ShiftFrameStamps(static_cast<int64>(NetOffset.GetValue()) - static_cast<int64>(LastFrameNetOffset.GetValue()));
			UE_CADENCE_LOG(Log, "Network physics tick offset moved %d -> %d at lf=%llu: the held frame clocks follow it.", LastFrameNetOffset.GetValue(), NetOffset.GetValue(), (unsigned long long)CadenceFrameNumber);
		}
	}
	/** Kept across frames without an offset, so the clocks shift by the whole move once one returns. */
	if (NetOffset.IsSet())
	{
		LastFrameNetOffset = NetOffset;
	}

	/** What the scene advances by inside this tick, dilation included: the input the frame reaches, the step a client's handlers integrate, and the frame-end stamp a server write gets. */
	const double FrameDeltaForPhysics = bHasPhysicsClock ? CadenceFrameDeltaForPhysics(World, OuterDt) : 0.0;

	/** One slot per frame; the physics frame rides along as the slot's stamp rather than numbering it. */
	++CadenceFrameNumber;

	/** This frame on the world's CVD game-thread track, numbered with the stamp it starts from; closed before DriveGameThreadResim, whose replays open their own. */
	TOptional<UE::Cadence::VD::FScopedGameThreadFrame> GameThreadTrackFrame;
	if (UE::Cadence::VD::IsGameThreadTrackEnabled())
	{
		/** GetPhysicsStateFrame of the clock read above, except that a client with no network physics offset yet has no server-aligned stamp (as Meta.ServerStamp). */
		const int64 TrackStep = (bHasPhysicsClock && NetOffset.IsSet()) ? static_cast<int64>(DispatchedSteps) + static_cast<int64>(NetOffset.GetValue()) : static_cast<int64>(INDEX_NONE);
		const int64 TrackStamp = (TrackStep > 0) ? EncodeStamp(TrackStep, CarrySeconds / StepSeconds) : static_cast<int64>(INDEX_NONE);
		GameThreadTrackFrame.Emplace(*World, TrackStamp, UE::Cadence::VD::EGameThreadFrameKind::Forward);
		if (FCadenceVDFrameInfo* TrackFrameInfo = UE::Cadence::VD::GetOpenFrameInfo(*World))
		{
			TrackFrameInfo->CadenceFrameNumber = CadenceFrameNumber;
		}
	}

	UCadenceInputSubsystem* InputBuffer = World->GetSubsystem<UCadenceInputSubsystem>();
	EnsureInputRecordersConfigured(World);
	UpdateLocalInputReplicationClaims(World, InputBuffer);

	/** Cadence input under the variable frame keys its rings by the physics step a frame's input is stamped with, which the frame meta maps rather than a constant offset. */
	CurrentFrameServerStamp = (bHasPhysicsClock && NetOffset.IsSet()) ? static_cast<int64>(DispatchedSteps) + static_cast<int64>(NetOffset.GetValue()) : static_cast<int64>(INDEX_NONE);
	CurrentFrameCarrySeconds = bHasPhysicsClock ? CarrySeconds : 0.0;
	CurrentFrameStepSeconds = bHasPhysicsClock ? StepSeconds : 0.0;
	if (InputBuffer != nullptr && UCadenceInputSubsystem::IsInputEnabled())
	{
		if (!InputBuffer->MapLocalToServerFrameHook.IsBound())
		{
			InputBuffer->MapLocalToServerFrameHook.BindUObject(this, &UCadenceSubsystem::MapLocalFrameToServerInputFrame);
			InputBuffer->MapServerToLocalFrameHook.BindUObject(this, &UCadenceSubsystem::MapServerInputFrameToLocal);
		}
		/** Sub-step input (cadence.VariableFrame.SubStepInput): unused while it is off. */
		if (!InputBuffer->MapLocalFrameToStepFractionHook.IsBound())
		{
			InputBuffer->MapLocalFrameToStepFractionHook.BindUObject(this, &UCadenceSubsystem::MapLocalFrameToStepFraction);
		}

		if (!bIsClient)
		{
			const UE::Cadence::VD::FScopedGameThreadStage ServerInputStage(TEXT("ServerInput"));

			/** The server applies each step's input once, as its upcoming step reaches it, before the tick that dispatches the step. */
			int64 UpcomingStep = 0;
			double UpcomingFraction = 0.0;
			DecodeStamp(static_cast<int64>(GetPhysicsStateFrame()), UpcomingStep, UpcomingFraction);
			if (UpcomingStep > 0)
			{
				/** A frame that dispatched nothing leaves the step where it was and fires nothing; only a clock that went backwards re-syncs. */
				if (LastServerInputStep == INDEX_NONE || LastServerInputStep > UpcomingStep)
				{
					LastServerInputStep = UpcomingStep - 1;
				}
				/** Sub-step input: the frame may end in a later step, whose input is applied now so its early parts fire in this frame. */
				const bool bSubStep = CadenceIsSubStepInputEnabled() && StepSeconds > 0.0;
				int64 EndStep = UpcomingStep;
				double EndFraction = UpcomingFraction;
				if (bSubStep)
				{
					const double EndPosition = UpcomingFraction + FrameDeltaForPhysics / StepSeconds;
					const double EndWhole = FMath::FloorToDouble(EndPosition);
					EndStep = UpcomingStep + static_cast<int64>(EndWhole);
					EndFraction = EndPosition - EndWhole;
				}
				const int64 LastStepToApply = bSubStep ? EndStep : UpcomingStep;
				for (int64 Step = LastServerInputStep + 1; Step <= LastStepToApply; ++Step)
				{
					InputBuffer->FireServerInputForFrame(static_cast<uint64>(Step));
				}
				LastServerInputStep = FMath::Max(LastServerInputStep, LastStepToApply);

				/** Sub-step input: the parts due before this frame's end fire now, ahead of the frame's one predicted step. */
				if (bSubStep)
				{
					InputBuffer->FireDueSubStepInput(static_cast<double>(UpcomingStep) + UpcomingFraction, EndStep, EndFraction);
				}
			}
		}
		else if (CurrentFrameServerStamp != INDEX_NONE)
		{
			const bool bSubStep = CadenceIsSubStepInputEnabled() && StepSeconds > 0.0;
			if (bSubStep)
			{
				/** Sub-step input: other players' input fires onto their sim proxies every frame, over the span of step instants the frame covers, as the server applied it. */
				FCadenceStepSpan Span;
				Span.Start = static_cast<double>(CurrentFrameServerStamp) + CarrySeconds / StepSeconds;
				Span.End = Span.Start + FrameDeltaForPhysics / StepSeconds;
				const UE::Cadence::VD::FScopedGameThreadStage SimProxyInputStage(TEXT("SimProxyInput"));
				BeginInputDispatchCapture();
				InputBuffer->FireSimProxyInputForFrame(CadenceFrameNumber, &Span);
				EndInputDispatchCapture(CadenceFrameNumber);
			}
			else if (CurrentFrameServerStamp != LastSimProxyInputStamp)
			{
				/** Other players' input fires onto their sim proxies once per physics step, on its first frame; the handlers hold the level through the step's later frames. */
				const UE::Cadence::VD::FScopedGameThreadStage SimProxyInputStage(TEXT("SimProxyInput"));
				BeginInputDispatchCapture();
				InputBuffer->FireSimProxyInputForFrame(CadenceFrameNumber);
				EndInputDispatchCapture(CadenceFrameNumber);
			}
			LastSimProxyInputStamp = CurrentFrameServerStamp;
		}
	}

	DriverStats.SubTicks = 1;
	DriverStats.DiscardedSeconds = 0.0;
	DriverStats.PhysicsResims = 0;
	DriverStats.GameThreadResims = 0;
	DriverStats.GTReplayFrames = 0;
	DriverStats.bClamped = false;
	DriverStats.Dilation = 1.0f;

	/** Before the tick: under the variable frame this only releases a stale claim or FullResim declaration, since the stock physics-thread resim owns the bodies. */
	if (Chaos::FPhysicsSolver* Solver = CadenceResolveSolver(World))
	{
		SyncPhysicsResimOwnership(World, Solver);
	}

	ForwardFrameOuterDt = bHasPhysicsClock ? OuterDt : 0.0f;
	ForwardFrameStartSteps = (!bIsClient && bHasPhysicsClock) ? DispatchedSteps : 0;
	ForwardFrameStartCarry = CarrySeconds;
	ForwardFrameStepSeconds = StepSeconds;

	{
		const UE::Cadence::VD::FScopedGameThreadStage WorldTickStage(TEXT("WorldTick"));
		UE::Cadence::FCadencePerfScope WorldTickScope(&PerfCounters, UE::Cadence::EPerfPhase::WorldTick);
		World->Tick(LEVELTICK_All, OuterDt);
	}
	if (ShouldStopForPredictsCircuitBreaker(World))
	{
		Disengage();
		return;
	}

	/** The frame's clock on its CVD frame info: the stamp's carry, and the steps World->Tick dispatched, read off the clock again. */
	if (FCadenceVDFrameInfo* TrackFrameInfo = UE::Cadence::VD::GetOpenFrameInfo(*World))
	{
		TrackFrameInfo->CarrySeconds = CarrySeconds;
		TrackFrameInfo->StepSeconds = StepSeconds;
		TrackFrameInfo->FrameDt = World->DeltaTimeSeconds;
		TrackFrameInfo->TimeSeconds = World->TimeSeconds;
		int32 DispatchedStepsAfterTick = 0;
		double CarrySecondsAfterTick = 0.0;
		double StepSecondsAfterTick = 0.0;
		if (bHasPhysicsClock && ReadPhysicsClock(World, DispatchedStepsAfterTick, CarrySecondsAfterTick, StepSecondsAfterTick))
		{
			TrackFrameInfo->PhysicsStepsDispatched = DispatchedStepsAfterTick - DispatchedSteps;
			FillFrameInfoResultsState(*TrackFrameInfo, World, CarrySecondsAfterTick, StepSecondsAfterTick);
		}
	}

	/** The end the writes were stamped with against the clock the tick reached: a scale the scene did not apply, or a clamp, shows here. */
	const int64 PredictedEnd = (ForwardFrameStartSteps > 0) ? PredictForwardFrameEndStamp(ForwardFrameStartSteps, ForwardFrameStartCarry, ForwardFrameStepSeconds, CadenceFrameDeltaForPhysics(World, OuterDt)) : static_cast<int64>(INDEX_NONE);
	UE_CLOGF(PredictedEnd != INDEX_NONE && PredictedEnd != static_cast<int64>(GetPhysicsStateFrame()) && GCadenceGTResimDebugLog != 0, LogCadence, Log,
		"[server] frame-end stamp predicted %lld, clock %llu", (long long)PredictedEnd, (unsigned long long)GetPhysicsStateFrame());
	/**
	 * The end stamps on the frame's CVD frame info, and the delta the predicted handlers stepped by, with their own expression
	 * (CadencePredictsTickSubsystem); GetForwardFrameDeltaSeconds is only readable until the outer delta is cleared below.
	 */
	if (FCadenceVDFrameInfo* TrackFrameInfo = UE::Cadence::VD::GetOpenFrameInfo(*World))
	{
		if (PredictedEnd != INDEX_NONE)
		{
			TrackFrameInfo->SetFrameEnd(PredictedEnd, static_cast<int64>(GetPhysicsStateFrame()));
		}
		const float ForwardDelta = GetForwardFrameDeltaSeconds();
		TrackFrameInfo->HandlerDeltaSeconds = (ForwardDelta > 0.0f) ? ForwardDelta : World->DeltaTimeSeconds;
	}
	/** After the tick the clock itself names the frame's end, so a read from OnForwardFrameComplete needs no prediction. */
	ForwardFrameStartSteps = 0;
	ForwardFrameOuterDt = 0.0f;

	/** Local input capture after the tick, where the recorder filled this frame's record; the ring keeps it for the send, the owner echo and the replay. */
	if (InputBuffer != nullptr && UCadenceInputSubsystem::IsInputEnabled())
	{
		const UE::Cadence::VD::FScopedGameThreadStage CaptureInputStage(TEXT("CaptureInput"));
		InputBuffer->CaptureAndSendLocalInput(CadenceFrameNumber);
	}

	float FrameDt = World->DeltaTimeSeconds;
	/** StepWithPhysicsClock: the frame's record covers what the physics clock advanced, dilation included, so a replay integrates the time the stamps count. */
	if (bHasPhysicsClock && GStepWithPhysicsClock != 0)
	{
		int32 DispatchedAfter = 0;
		double CarryAfter = 0.0;
		double StepAfter = 0.0;
		if (ReadPhysicsClock(World, DispatchedAfter, CarryAfter, StepAfter))
		{
			FrameDt = FMath::Max(0.0f, static_cast<float>(static_cast<double>(DispatchedAfter - DispatchedSteps) * StepAfter + (CarryAfter - CarrySeconds)));
		}
	}
	LastVariableFrameDt = FrameDt;

	/** The step saw each weighted level's mean; the sinks hold the frame's end before any state is captured. */
	if (!bIsClient && InputBuffer != nullptr && CadenceIsSubStepWeightLevelsEnabled())
	{
		InputBuffer->FireSubStepFrameEndLevels();
	}
	ForwardFrameComplete.Broadcast();

	/** Sub-step input: the instant this step left the state at, for the <predicts> payload gathered next frame. */
	if (!bIsClient)
	{
		LastServerPredictedStateStamp = static_cast<int64>(GetPhysicsStateFrame());
	}

	/** Client-only cache: the server never compares. */
	UCadenceStateCacheSubsystem* StateCache = bIsClient ? UCadenceStateCacheSubsystem::GetActiveFor(World) : nullptr;
	if (StateCache != nullptr)
	{
		const UE::Cadence::VD::FScopedGameThreadStage CaptureFrameStage(TEXT("CaptureFrame"));

		/** The state leaving this frame is the next frame's slot, captured at the instant the clock reached; this frame's clock record is what maps a server frame onto it and replays it. */
		double SlotInstantSeconds = World->TimeSeconds;
		int32 StepsAfterTick = 0;
		double CarryAfterTick = 0.0;
		double StepAfterTick = 0.0;
		if (bHasPhysicsClock && ReadPhysicsClock(World, StepsAfterTick, CarryAfterTick, StepAfterTick))
		{
			SlotInstantSeconds = static_cast<double>(StepsAfterTick) * StepAfterTick + CarryAfterTick;
		}
		StateCache->CaptureFrame(CadenceFrameNumber + 1, SlotInstantSeconds);

		FCadenceFrameMeta Meta;
		Meta.Frame = CadenceFrameNumber;
		Meta.ServerStamp = (bHasPhysicsClock && NetOffset.IsSet()) ? static_cast<int64>(DispatchedSteps) + NetOffset.GetValue() : static_cast<int64>(INDEX_NONE);
		Meta.CarrySeconds = CarrySeconds;
		Meta.FrameDt = FrameDt;
		Meta.TimeSeconds = World->TimeSeconds;
		Meta.UnpausedTimeSeconds = World->UnpausedTimeSeconds;
		Meta.RealTimeSeconds = World->RealTimeSeconds;
		StateCache->SetFrameMeta(CadenceFrameNumber, Meta);
	}

	/** On the world's CVD game-thread track, the tracked sources as this frame leaves them: after the client's capture, at the same point on the server. */
	if (UE::Cadence::VD::IsGameThreadTrackEnabled())
	{
		if (const UCadenceStateCacheSubsystem* TrackStateCache = UCadenceStateCacheSubsystem::GetActiveFor(World))
		{
			UE::Cadence::VD::TraceTrackedSourceParticles(*World, *TrackStateCache);
		}
	}

	/** The server announces the model once; a client on the other model refuses to engage. */
	if (!bIsClient && AnnouncedFixedDeltaTime != VariableFrameAnnouncedStep)
	{
		FrameFixedDeltaTime = VariableFrameAnnouncedStep;
		BroadcastServerConfig();
	}

	if (StateCache != nullptr)
	{
		/** A change the server never confirmed, once overdue, is corrected at the head like a received state: queued here, driven below. */
		StateCache->AssumeUnchangedStates(CadenceFrameNumber);

		/** No queued divergence may outlive the slots that could honour it. */
		StateCache->AgeOutPendingGTResims(StateCache->GetOldestRestorableFrame(CadenceFrameNumber + 1), CadenceFrameNumber + 1);

		/** The render offsets of earlier corrections age by this frame before a new correction measures what is shown. */
		StateCache->DecayVisualOffsets(OuterDt);

		GameThreadTrackFrame.Reset();
		DriveGameThreadResim(World);
	}

	PublishDriverStats(World, 1);
}

#if WITH_DEV_AUTOMATION_TESTS
const UE::Cadence::VD::FCadenceVDStats& UCadenceSubsystem::GetVisualDebuggerStatsForTest() const
{
	static const UE::Cadence::VD::FCadenceVDStats NoWorldStats;
	const UWorld* World = GetWorld();
	return World != nullptr ? UE::Cadence::VD::GetStatsForTest(*World) : NoWorldStats;
}
#endif

void UCadenceSubsystem::DumpState() const
{
	UWorld* World = GetWorld();
	const FCadenceDriverStats& S = DriverStats;

	UE_LOGF(LogCadence, Display, "=== Cadence state | %ls ===", *CadenceWorldTag(World));
	UE_LOGF(LogCadence, Display, "  running=%d  frame=%llu  serverFrame=%llu  offset=%d%ls",
		IsRunning(World) ? 1 : 0, (unsigned long long)CadenceFrameNumber,
		(unsigned long long)GetCadenceServerFrameNumber(World), CurrentTickOffset,
		bTickOffsetAssigned ? TEXT("") : TEXT(" (UNASSIGNED - handshake incomplete)"));
	UE_LOGF(LogCadence, Display, "  lastFrame: subTicks=%d unspent=%.2f ms dilation=%.3f%ls",
		S.SubTicks, S.UnspentTime * 1000.0, S.Dilation, S.bClamped ? TEXT(" CLAMPED") : TEXT(""));
	UE_LOGF(LogCadence, Display, "  resim: %.1f/s  lastDepth=%d  totalPhysics=%llu totalGameThread=%llu totalReplayedFrames=%llu headRestores=%llu",
		S.ResimsPerSecond, S.LastResimSpanFrames, (unsigned long long)S.TotalPhysicsResims,
		(unsigned long long)S.TotalGameThreadResims, (unsigned long long)S.TotalGTReplayFrames, (unsigned long long)S.TotalHeadGameThreadResims);
	UE_LOGF(LogCadence, Display, "  clamp: %llu frame(s), %.1f ms of simulated time discarded",
		(unsigned long long)S.TotalClampedFrames, S.TotalDiscardedSeconds * 1000.0);
	UE_LOGF(LogCadence, Display, "  declaredFullResimBodies=%d", DeclaredFullResimObjects.Num());

	/** Log SpawnedManagers to surface spawn/reconcile failures behind tick-offset issues. */
	UE_LOGF(LogCadence, Display, "  SpawnedManagers (server, per parent connection): %d", SpawnedManagers.Num());
	for (const TPair<TObjectPtr<UNetConnection>, TObjectPtr<ACadenceClientManager>>& Pair : SpawnedManagers)
	{
		int32 ManagerOffset = 0;
		const bool bManagerOffsetAssigned = Pair.Value && Pair.Value->GetServerFrameOffset(ManagerOffset);
		UE_LOGF(LogCadence, Display, "    conn=%ls -> manager=%ls owner=%ls offset=%ls",
			*GetNameSafe(Pair.Key.Get()), *GetNameSafe(Pair.Value.Get()),
			Pair.Value ? *GetNameSafe(Pair.Value->GetOwner()) : TEXT("<none>"),
			bManagerOffsetAssigned ? *FString::FromInt(ManagerOffset) : TEXT("unassigned"));
	}
	UE_LOGF(LogCadence, Display, "  localPlayerManager=%ls  localManager=%ls",
		*GetNameSafe(LocalPlayerManager.Get()), *GetNameSafe(LocalManager.Get()));
}

namespace
{
	/** Puts FApp's delta time back on every exit: the sub-ticks and replays set it to the step, the rest of the engine frame needs the real one. */
	struct FCadenceScopedAppDeltaTime
	{
		FCadenceScopedAppDeltaTime()
			: SavedDeltaTime(FAppTime::GetDeltaTime())
		{
		}

		~FCadenceScopedAppDeltaTime()
		{
			FAppTime::SetDeltaTime(SavedDeltaTime);
		}

		double SavedDeltaTime;
	};
}

void UCadenceSubsystem::GetMemoryFootprint(UE::Cadence::FCadenceMemoryFootprint& OutFootprint) const
{
	uint64 ObservedBytes = ObservedInputFrames.GetAllocatedSize();
	for (const FCadenceObservedInputFrame& Frame : ObservedInputFrames)
	{
		ObservedBytes += Frame.Bodies.GetAllocatedSize();
	}
	OutFootprint.Add(TEXT("Driver.ObservedInputFrames"), ObservedBytes, ObservedInputFrames.Num());
	OutFootprint.Add(TEXT("Driver.Scratch"), SubTickTraceScratch.GetAllocatedSize() + PartialStepObjects.GetAllocatedSize() + DeclaredFullResimObjects.GetAllocatedSize() + InputOrderedTicks.GetAllocatedSize());

	const UWorld* World = GetWorld();
	if (const UCadenceStateCacheSubsystem* StateCache = World ? World->GetSubsystem<UCadenceStateCacheSubsystem>() : nullptr)
	{
		StateCache->GetMemoryFootprint(OutFootprint);
	}
	if (const UCadenceInputSubsystem* Input = World ? World->GetSubsystem<UCadenceInputSubsystem>() : nullptr)
	{
		Input->GetMemoryFootprint(OutFootprint);
	}
	if (World != nullptr)
	{
		for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
		{
			const APlayerController* PC = It->Get();
			if (const UCadencePlayerInput* Recorder = (PC != nullptr && PC->IsLocalController()) ? Cast<UCadencePlayerInput>(PC->PlayerInput) : nullptr)
			{
				Recorder->GetMemoryFootprint(OutFootprint);
			}
		}
	}
	OnMemoryFootprint.Broadcast(OutFootprint);
}

namespace
{
	/** Every world's Cadence subsystem, the worlds cadence.Debug.DumpState visits. */
	void ForEachCadenceWorld(TFunctionRef<void(UWorld&, UCadenceSubsystem&)> Visit)
	{
		if (GEngine == nullptr)
		{
			return;
		}
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
		{
			UWorld* World = Context.World();
			if (UCadenceSubsystem* Cadence = World ? World->GetSubsystem<UCadenceSubsystem>() : nullptr)
			{
				Visit(*World, *Cadence);
			}
		}
	}

#if !UE_BUILD_SHIPPING
	FAutoConsoleCommand GCadenceDumpMemoryCommand(
		TEXT("cadence.Debug.DumpMemory"),
		TEXT("Log the bytes Cadence owns in every world, by structure: state slots and their opaque bytes, frame metas, input rings, recorded input frames, Verse input records."),
		FConsoleCommandDelegate::CreateLambda([]()
		{
			ForEachCadenceWorld([](UWorld& World, UCadenceSubsystem& Cadence)
			{
				UE::Cadence::FCadenceMemoryFootprint Footprint;
				Cadence.GetMemoryFootprint(Footprint);
				UE_LOGF(LogCadence, Display, "=== Cadence memory | %ls === %llu bytes", *CadenceWorldTag(&World), (unsigned long long)Footprint.TotalBytes());
				for (const UE::Cadence::FCadenceMemoryFootprint::FEntry& Entry : Footprint.Entries)
				{
					UE_LOGF(LogCadence, Display, "  %-32ls %12llu bytes  count=%llu", *Entry.Name.ToString(), (unsigned long long)Entry.Bytes, (unsigned long long)Entry.Count);
				}
			});
		}));
#endif

#if CADENCE_PERF_COUNTERS
	FAutoConsoleCommand GCadenceDumpPerfCommand(
		TEXT("cadence.Debug.DumpPerf"),
		TEXT("Log the milliseconds and calls per frame of every Cadence phase in every world since the counters were last reset, then reset them."),
		FConsoleCommandDelegate::CreateLambda([]()
		{
			ForEachCadenceWorld([](UWorld& World, UCadenceSubsystem& Cadence)
			{
				UE::Cadence::FCadencePerfCounters& Counters = Cadence.GetPerfCountersMutable();
				const double Frames = static_cast<double>(FMath::Max<uint64>(1, Counters.NumFrames));
				UE_LOGF(LogCadence, Display, "=== Cadence perf | %ls === %llu frames", *CadenceWorldTag(&World), (unsigned long long)Counters.NumFrames);
				for (int32 Phase = 0; Phase < static_cast<int32>(UE::Cadence::EPerfPhase::Count); ++Phase)
				{
					const UE::Cadence::FCadencePerfCounters::FPhase& Total = Counters.Total[Phase];
					if (Total.Calls == 0)
					{
						continue;
					}
					const double Ms = UE::Cadence::FCadencePerfCounters::CyclesToMilliseconds(Total.Cycles);
					UE_LOGF(LogCadence, Display, "  %-14ls %9.4f ms/frame  %8.3f calls/frame  %9.5f ms/call",
						UE::Cadence::PerfPhaseName(static_cast<UE::Cadence::EPerfPhase>(Phase)), Ms / Frames, static_cast<double>(Total.Calls) / Frames, Ms / static_cast<double>(Total.Calls));
				}
				Counters.Reset();
			});
		}));
#endif
}

void UCadenceSubsystem::RunPausedFrame(UWorld* World, float OuterDt)
{
	DriverStats.SubTicks = 0;
	DriverStats.DiscardedSeconds = 0.0;
	DriverStats.PhysicsResims = 0;
	DriverStats.GameThreadResims = 0;
	DriverStats.GTReplayFrames = 0;
	DriverStats.bClamped = false;

	/** The stock paused tick keeps UI, paused-ticking actors and the net driver alive; nothing is simulated, so no frame advances and no time is banked for after the pause. */
	World->Tick(LEVELTICK_All, OuterDt);

	PublishDriverStats(World, 0);
}

void UCadenceSubsystem::RunFixedTicks(UWorld* World, float OuterDt)
{
	/** Attributes the game-thread half in Insights; physics has its own scopes. */
	TRACE_CPUPROFILER_EVENT_SCOPE(Cadence_RunFixedTicks);

	check(IsInGameThread());
	check(World != nullptr);

	PerfCounters.BeginFrame();
	UE::Cadence::FCadencePerfScope FrameScope(&PerfCounters, UE::Cadence::EPerfPhase::Frame);

	/** Once per outer frame, before anything ticks: local players can join, leave or be replaced. */
	RefreshInputTickOrdering();

	if (World->IsPaused())
	{
		RunPausedFrame(World, OuterDt);
		return;
	}

	/** The real DeltaTime survives the sub-ticks and replays that set it to the step; stat unit and clocks read it. */
	const FCadenceScopedAppDeltaTime AppDeltaTimeScope;

	/** Before the FullResim declaration below, so a newly tracked object's bodies are declared before its first recorded step. */
	if (UCadenceStateCacheSubsystem* TrackingStateCache = UCadenceStateCacheSubsystem::GetActiveFor(World))
	{
		TrackingStateCache->SyncTrackedObjects();
	}

	/** Refined below to the solver's step when there is one. */
	double FixedDeltaTime = GetDesiredFixedDeltaTime();
	const int32 MaxSubsteps = FMath::Max(GCadenceMaxSubsteps, 1);

	/** UWorld::Tick multiplies its delta by the world's time dilation, so a sub-tick hands it FixedDeltaTime / Dilation and the step still gets exactly FixedDeltaTime; the dilation scales the accumulator budget instead. */
	const AWorldSettings* WorldSettings = World->GetWorldSettings();
	const float WorldDilation = WorldSettings ? FMath::Max(WorldSettings->GetEffectiveTimeDilation(), UE_KINDA_SMALL_NUMBER) : 1.0f;

	/** Capture solver and frame for post-loop self-check; index=INDEX_NONE if none, pointer check for mid-frame swaps. */
	Chaos::FPhysicsSolver* PreLoopSolver = nullptr;
	int32 PreLoopSolverFrame = INDEX_NONE;
	int32 PreLoopExternalTimestamp = 0;
	uint64 PreLoopCadenceFrame = 0;

	/** Dilation lives in substep count only, not per-step dt; force override clamps through MinDilation/MaxDilation. */
	const float ForcedDilation = GCadenceDebugForceDilation;
	const bool bDilationForced = (ForcedDilation >= 0.0f);
	const float EffectiveDilation = bDilationForced
		? FMath::Clamp(ForcedDilation, MinDilation, MaxDilation)
		: CurrentDilation;

	/** Keep the physics scene's network time scale at 1: Cadence's dilation lives in the sub-tick count only, never in the step. */
	if (FPhysScene* PhysScene = World->GetPhysicsScene())
	{
		PhysScene->SetNetworkDeltaTimeScale(1.0f);

		/** Sync resim ownership here before loop: stock PT resim runs inside World->Tick, not at frame end. */
		if (Chaos::FPhysicsSolver* Solver = PhysScene->GetSolver())
		{
			/** Declare here, not only at engage: a world can reach its first sub-tick before begin-play (a client still joining), and at engage its physics scene may not exist yet. Idempotent, and the mode switch settles outstanding steps before the baseline is sampled. */
			ApplySolverStepMode(World);

			/** Align Cadence frame with solver frame (1:1 pairing enforced by skipping first iteration increment). */
			CadenceFrameNumber = (uint64)Solver->GetCurrentFrame();

			PreLoopSolver = Solver;
			PreLoopSolverFrame = Solver->GetCurrentFrame();
			PreLoopExternalTimestamp = Solver->GetMarshallingManager().GetExternalTimestamp_External();
			PreLoopCadenceFrame = CadenceFrameNumber;

			/** After the mirror: a scheduled server rate change is keyed on the frame about to be simulated. */
			ApplyScheduledServerRate();

			/** One value drives both sides, so the 1 sub-tick : 1 step pairing is exact by construction rather than by two settings agreeing. */
			FixedDeltaTime = ReconcileSolverFixedDeltaTime(Solver);

			SyncPhysicsResimOwnership(World, Solver);
		}
	}

	FrameFixedDeltaTime = FixedDeltaTime;
	FrameWorldDilation = WorldDilation;
	const double WorldTickDeltaSeconds = FixedDeltaTime / (double)WorldDilation;

	/** Clients run the server's step: a changed one is announced before the first frame simulated at it. */
	if (World->GetNetMode() != NM_Client && FixedDeltaTime != AnnouncedFixedDeltaTime)
	{
		BroadcastServerConfig();
	}

	DriverStats.SubTicks = 0;
	DriverStats.DiscardedSeconds = 0.0;
	DriverStats.PhysicsResims = 0;
	DriverStats.GameThreadResims = 0;
	DriverStats.GTReplayFrames = 0;
	DriverStats.bClamped = false;
	DriverStats.Dilation = EffectiveDilation;

	/** CadenceComputeSubsteps is the foundational frame-number relationship: a pure function and unit-tested. */
	const FCadenceSubstepResult Substeps = CadenceComputeSubsteps(UnspentTime, (double)OuterDt, (double)EffectiveDilation * (double)WorldDilation, FixedDeltaTime, MaxSubsteps);

	const int32 NumSubticks = Substeps.NumSubticks;
	const bool bClamped = Substeps.bClamped;
	UnspentTime = Substeps.UnspentTime;

	if (bClamped)
	{
		DriverStats.bClamped = true;
		DriverStats.DiscardedSeconds = Substeps.DiscardedSeconds;
		DriverStats.TotalDiscardedSeconds += Substeps.DiscardedSeconds;
		++DriverStats.TotalClampedFrames;

		/** Warn when time is actually discarded (sustained overload, not transient clamp recovery); throttle to once/sec. */
		if (Substeps.DiscardedSeconds > 0.0)
		{
			const double NowSeconds = FPlatformTime::Seconds();
			if (NowSeconds - LastClampLogTime >= 1.0)
			{
				LastClampLogTime = NowSeconds;
				UE_CADENCE_LOG(Warning, "Sub-tick overload: the backlog exceeds a full cadence.MaxSubsteps=%d frame, so %.1f ms of simulated time was DISCARDED this frame (%.1f ms over %llu clamped frame(s) so far). The simulation is behind and those frames will never run.",
					MaxSubsteps, DriverStats.DiscardedSeconds * 1000.0, DriverStats.TotalDiscardedSeconds * 1000.0,
					(unsigned long long)DriverStats.TotalClampedFrames);
			}
		}
	}

	/** Only the world that claims the engine frame's GameTime add backs it out and re-advances it per sub-tick; every other driven world leaves FApp game time alone. */
	const double ClaimedGameTimeAdvance = UE::WorldTickDriver::ConsumeEngineFrameGameTimeAdvance();
	const bool bAdvanceGameTime = ClaimedGameTimeAdvance > 0.0;
	if (bAdvanceGameTime)
	{
		FAppTime::SetGameTime(FAppTime::GetGameTime() - ClaimedGameTimeAdvance);
	}

	/** Client-only state cache: server never compares (authoritative), capturing there is waste. */
	UCadenceStateCacheSubsystem* StateCache = (World->GetNetMode() == NM_Client)
		? UCadenceStateCacheSubsystem::GetActiveFor(World) : nullptr;

	/** Server-side cache: registry of tracked non-physics objects pushed to clients each sub-tick via ServerPushOwnerStates. */
	UCadenceStateCacheSubsystem* ServerStateCache = (World->GetNetMode() != NM_Client)
		? UCadenceStateCacheSubsystem::GetActiveFor(World) : nullptr;

	/** Resolve input buffer once per outer frame, not per sub-tick; null if subsystem absent. */
	UCadenceInputSubsystem* InputBuffer = World->GetSubsystem<UCadenceInputSubsystem>();
	const bool bIsClient = (World->GetNetMode() == NM_Client);

	/** Configure input recorders before sub-ticks record into them. */
	EnsureInputRecordersConfigured(World);
	UpdateLocalInputReplicationClaims(World, InputBuffer);

	{
		LLM_SCOPE_BYTAG(Cadence_Simulation);
		SubTickTraceScratch.Reset(NumSubticks);
	}

	for (int32 SubTickIndex = 0; SubTickIndex < NumSubticks; ++SubTickIndex)
	{
		if (SubTickIndex > 0)
		{
			/** GFrameCounter MUST advance per sub-tick: QueueAllTicks skips every tick function already visited on the current counter, so a second UWorld::Tick on the same value silently drops them all. */
			UEngine::AdvanceEngineSubFrame(WorldTickDeltaSeconds, bAdvanceGameTime);
		}
		else
		{
			/** The first sub-tick needs the clock advance too: the claimed GameTime was backed out above. */
			UEngine::AdvanceEngineSubFrameTime(WorldTickDeltaSeconds, bAdvanceGameTime);
		}

		/** Skipped on the first sub-tick when a solver's frame was mirrored before the loop (frame N == physics step N); without a solver the head is the last simulated frame, so every sub-tick advances. */
		if (SubTickIndex > 0 || PreLoopSolver == nullptr)
		{
			++CadenceFrameNumber;
		}

		/**
		 * One CVD game-thread frame per sub-tick, which is one Cadence frame and one physics step, numbered with the server frame (this frame plus
		 * the Cadence tick offset) in the variable frame's encoding; none while a client's offset is unset. The predicted ticks run inside
		 * World->Tick here (FCadencePredictedTickBucket, TG_PrePhysics), and CVD stages do not nest, so the WorldTick stage holds the predicted step.
		 */
		TOptional<UE::Cadence::VD::FScopedGameThreadFrame> GameThreadTrackFrame;
		if (UE::Cadence::VD::IsGameThreadTrackEnabled())
		{
			const uint64 TrackServerFrame = GetCadenceServerFrameNumber(World);
			const int64 TrackStamp = (TrackServerFrame > 0) ? EncodeStamp(static_cast<int64>(TrackServerFrame), 0.0) : static_cast<int64>(INDEX_NONE);
			GameThreadTrackFrame.Emplace(*World, TrackStamp, UE::Cadence::VD::EGameThreadFrameKind::Forward);
			if (FCadenceVDFrameInfo* TrackFrameInfo = UE::Cadence::VD::GetOpenFrameInfo(*World))
			{
				TrackFrameInfo->CadenceFrameNumber = CadenceFrameNumber;
			}
		}

		if (InputBuffer)
		{
			if (!bIsClient)
			{
				/** Authority fires buffered replicated input before physics so server gameplay observes same input as client. */
				const UE::Cadence::VD::FScopedGameThreadStage ServerInputStage(TEXT("ServerInput"));
				InputBuffer->FireServerInputForFrame(CadenceFrameNumber);
			}
			else
			{
				/** Client fires other players' buffered input onto simulated proxies (proxy prediction). */
				const UE::Cadence::VD::FScopedGameThreadStage SimProxyInputStage(TEXT("SimProxyInput"));
				BeginInputDispatchCapture();
				InputBuffer->FireSimProxyInputForFrame(CadenceFrameNumber);
				EndInputDispatchCapture(CadenceFrameNumber);
			}
		}

		/** The physics clock before this sub-tick's World->Tick, for the steps its CVD frame info says the tick dispatched. */
		int32 TrackStepsBeforeTick = INDEX_NONE;
		double TrackCarrySeconds = 0.0;
		double TrackStepSeconds = 0.0;
		if (UE::Cadence::VD::GetOpenFrameInfo(*World) != nullptr && !ReadPhysicsClock(World, TrackStepsBeforeTick, TrackCarrySeconds, TrackStepSeconds))
		{
			TrackStepsBeforeTick = INDEX_NONE;
		}

		{
			const UE::Cadence::VD::FScopedGameThreadStage WorldTickStage(TEXT("WorldTick"));
			UE::Cadence::FCadencePerfScope WorldTickScope(&PerfCounters, UE::Cadence::EPerfPhase::WorldTick);
			World->Tick(LEVELTICK_All, (float)WorldTickDeltaSeconds);
		}
		if (ShouldStopForPredictsCircuitBreaker(World))
		{
			Disengage();
			return;
		}
		/** The step ran inline inside the physics tick group, so the result is already pulled; nothing to block on. */

		/** The sub-tick's clock on its CVD frame info. */
		if (FCadenceVDFrameInfo* TrackFrameInfo = UE::Cadence::VD::GetOpenFrameInfo(*World))
		{
			TrackFrameInfo->StepSeconds = FixedDeltaTime;
			TrackFrameInfo->FrameDt = World->DeltaTimeSeconds;
			TrackFrameInfo->HandlerDeltaSeconds = static_cast<float>(FixedDeltaTime);
			TrackFrameInfo->TimeSeconds = World->TimeSeconds;
			int32 TrackStepsAfterTick = 0;
			double CarrySecondsAfterTick = 0.0;
			double StepSecondsAfterTick = 0.0;
			if (TrackStepsBeforeTick != INDEX_NONE && ReadPhysicsClock(World, TrackStepsAfterTick, CarrySecondsAfterTick, StepSecondsAfterTick))
			{
				TrackFrameInfo->PhysicsStepsDispatched = TrackStepsAfterTick - TrackStepsBeforeTick;
				FillFrameInfoResultsState(*TrackFrameInfo, World, CarrySecondsAfterTick, StepSecondsAfterTick);
			}
		}

		/** Record what this sub-tick did to both counters, so a broken frame model can name the sub-tick rather than only the total. */
		if (PreLoopSolver != nullptr)
		{
			SubTickTraceScratch.Add(FCadenceSubTickTrace{ GFrameCounter, PreLoopSolver->GetCurrentFrame(),
				PreLoopSolver->GetMarshallingManager().GetExternalTimestamp_External() });
		}

		/** LOCAL input capture must happen AFTER World->Tick (recorder fires inside); not client-gated (listen-server needs its input in ring). */
		if (InputBuffer)
		{
			const UE::Cadence::VD::FScopedGameThreadStage CaptureInputStage(TEXT("CaptureInput"));
			InputBuffer->CaptureAndSendLocalInput(CadenceFrameNumber);
		}

		/** After World->Tick (physics result pulled, predicted ticks ran): the state the next frame starts from, so it is slot N+1, as FRewindData numbers frames. */
		if (StateCache)
		{
			const UE::Cadence::VD::FScopedGameThreadStage CaptureFrameStage(TEXT("CaptureFrame"));
			StateCache->CaptureFrame(CadenceFrameNumber + 1, static_cast<double>(CadenceFrameNumber + 1) * FixedDeltaTime);
		}

		/** Publish authoritative non-physics object state at same frame phase as client capture for apples-to-apples compare. */
		if (ServerStateCache)
		{
			ServerPushOwnerStates(World, ServerStateCache);
		}

		/** On the world's CVD game-thread track, the tracked sources as this sub-tick leaves them, after the capture or the server's push. */
		if (UE::Cadence::VD::IsGameThreadTrackEnabled())
		{
			if (const UCadenceStateCacheSubsystem* TrackStateCache = StateCache ? StateCache : ServerStateCache)
			{
				UE::Cadence::VD::TraceTrackedSourceParticles(*World, *TrackStateCache);
			}
		}
	}

	/** Render-only frame: the mirror named the next, unsimulated frame, but the head stays the last simulated one. */
	if (NumSubticks == 0 && PreLoopSolver != nullptr && PreLoopSolverFrame > 0)
	{
		CadenceFrameNumber = (uint64)(PreLoopSolverFrame - 1);
	}

	/** Log after loop: 1 CadenceFrame : 1 sub-tick : 1 physics step visible; [GFrame] is engine frame (advances on N==0). */
	if (GCadenceDebugLogSubticks != 0)
	{
		UE_CADENCE_LOG(Log, "CadenceFrame=%llu (Server=%llu) Subticks N=%d OuterDt=%.4f FixedDt=%.4f Unspent=%.4f%ls",
			CadenceFrameNumber, (CadenceFrameNumber + CurrentTickOffset), NumSubticks, OuterDt, FixedDeltaTime, UnspentTime, bClamped ? TEXT(" (clamped)") : TEXT(""));
	}

	if (GCadenceDebugLogDilation != 0)
	{
		UE_CADENCE_LOG(Log, "CadenceFrame=%llu Dilation=%.4f N=%d (per-step dt fixed at %.4f)%ls",
			CadenceFrameNumber, EffectiveDilation, NumSubticks, FixedDeltaTime, bDilationForced ? TEXT(" (forced)") : TEXT(""));
	}

	/** Invariant: 1 sub-tick == 1 physics step == 1 Cadence frame; mismatch refuses resim and adjusts nothing. */
	bool bFrameModelIntact = true;
	if (PreLoopSolver != nullptr && NumSubticks > 0)
	{
		FPhysScene* PostLoopScene = World->GetPhysicsScene();
		Chaos::FPhysicsSolver* PostLoopSolver = PostLoopScene ? PostLoopScene->GetSolver() : nullptr;

		/** Same solver both sides or delta compares unrelated counters. */
		if (PostLoopSolver != nullptr && PostLoopSolver == PreLoopSolver)
		{
			const int32 SolverDelta = PostLoopSolver->GetCurrentFrame() - PreLoopSolverFrame;
			const int64 CadenceDelta = (int64)CadenceFrameNumber - (int64)PreLoopCadenceFrame;

			if (!bFrameModelCheckArmed)
			{
				/** Solver doesn't step during world startup (map load, connect, join); arm on first advance. */
				++FrameModelPreArmFrames;

				if (SolverDelta > 0)
				{
					bFrameModelCheckArmed = true;
					UE_CADENCE_LOG(Log, "Frame-model check armed: the solver began stepping this frame (%d step(s) for %d sub-tick(s)). %d earlier frame(s) ran before physics started and were not checked.",
						SolverDelta, NumSubticks, FrameModelPreArmFrames - 1);
				}
			}
			else
			{
				bFrameModelIntact = (SolverDelta == NumSubticks) && (CadenceDelta == (int64)NumSubticks - 1);

				if (!bFrameModelIntact)
				{
					UE_CADENCE_LOG(Error, "FRAME MODEL BROKEN: %d sub-tick(s) ran, but the solver advanced %d step(s) (expected %d) and the Cadence counter advanced %lld (expected %d). Refusing to resimulate this frame - frame numbers cannot be trusted to address physics history. Most likely the per-step dt disagrees with the solver's, or something outside Cadence advanced the solver.",
						NumSubticks, SolverDelta, NumSubticks, (long long)CadenceDelta, NumSubticks - 1);

					/** Per-sub-tick trace: the total cannot say WHICH sub-tick lost the step, and step (the marshalling timestamp) separates a step never dispatched from one dispatched but executed elsewhere. */
					FString Trace;
					int32 PreviousSolverFrame = PreLoopSolverFrame;
					int32 PreviousTimestamp = PreLoopExternalTimestamp;
					for (int32 TraceIndex = 0; TraceIndex < SubTickTraceScratch.Num(); ++TraceIndex)
					{
						const FCadenceSubTickTrace& Entry = SubTickTraceScratch[TraceIndex];
						Trace += FString::Printf(TEXT(" [%d] gframe=%llu solver=%d(%+d) pushed=%d(%+d)"),
							TraceIndex, (unsigned long long)Entry.GFrame,
							Entry.SolverFrameAfterTick, Entry.SolverFrameAfterTick - PreviousSolverFrame,
							Entry.ExternalTimestampAfterTick, Entry.ExternalTimestampAfterTick - PreviousTimestamp);
						PreviousSolverFrame = Entry.SolverFrameAfterTick;
						PreviousTimestamp = Entry.ExternalTimestampAfterTick;
					}
					UE_CADENCE_LOG(Error, "  sub-tick trace (preLoopSolver=%d, threadingMode=%d [2 == SingleThread], asyncResults=%d, paused=%d, asyncDt=%.8f, fixedDt=%.8f):%ls",
						PreLoopSolverFrame, (int32)PreLoopSolver->GetThreadingMode(),
						PreLoopSolver->IsUsingAsyncResults() ? 1 : 0, PreLoopSolver->IsPaused_External() ? 1 : 0,
						(double)PreLoopSolver->GetFixedDeltaTime(), FixedDeltaTime, *Trace);

					/** Ensure fires once per world (Error already logs every occurrence). */
					if (!bFrameModelEnsureFired)
					{
						bFrameModelEnsureFired = true;
						ensureMsgf(false, TEXT("Cadence frame model broken: subticks=%d solverDelta=%d cadenceDelta=%lld"),
							NumSubticks, SolverDelta, (long long)CadenceDelta);
					}
				}
			}
		}
	}

	/** The render offsets of earlier corrections age by every frame, render-only ones included, before a new correction measures what is shown. */
	if (UCadenceStateCacheSubsystem* DecayStateCache = UCadenceStateCacheSubsystem::GetActiveFor(World))
	{
		DecayStateCache->DecayVisualOffsets(OuterDt);
	}

	/** A render-only frame received nothing (net receive happens only inside a sub-tick), so it has nothing to resimulate. */
	if (bFrameModelIntact && NumSubticks > 0)
	{
		/** No queued divergence may outlive the rings that could honour it; a change the server never confirmed, once overdue, joins the queue first. */
		if (UCadenceStateCacheSubsystem* ActiveStateCache = UCadenceStateCacheSubsystem::GetActiveFor(World))
		{
			ActiveStateCache->AssumeUnchangedStates(CadenceFrameNumber);
			ActiveStateCache->AgeOutPendingGTResims(ActiveStateCache->GetOldestRestorableFrame(CadenceFrameNumber + 1), CadenceFrameNumber + 1);
		}

		/** Cadence-owned CHAOS physics resim runs after forward sub-ticks (physics thread idle); correction lands next pull with ~1 sub-tick latency. */
		DrivePhysicsResim(World);
		if (ShouldStopForPredictsCircuitBreaker(World))
		{
			Disengage();
			return;
		}

		/** GT-native resim for tracked non-physics objects (separate layer, no solver/FRewindData). */
		DriveGameThreadResim(World);
	}

	PublishDriverStats(World, NumSubticks);
}

void UCadenceSubsystem::EnsureInputRecordersConfigured(UWorld* World)
{
	check(IsInGameThread());
	if (World == nullptr)
	{
		return;
	}

	/** Trim recorder to oldest resimulable frame: bounds the trim contract UCadencePlayerInput documents. */
	const UCadenceStateCacheSubsystem* ReplayableCache = UCadenceStateCacheSubsystem::GetActiveFor(World);
	const uint64 OldestReplayable = ReplayableCache ? ReplayableCache->GetOldestRestorableFrame(CadenceFrameNumber + 1) : 0;

	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		APlayerController* PC = It->Get();
		if (PC == nullptr || !PC->IsLocalController())
		{
			continue;
		}

		UCadencePlayerInput* Recorder = Cast<UCadencePlayerInput>(PC->PlayerInput);
		if (Recorder == nullptr)
		{
			/** Player input not created yet (lazy init) or project uses different class; re-check every frame, not an error. */
			continue;
		}

		Recorder->SetRecordingActive(true);
		Recorder->SetPerfCounters(this, &PerfCounters);
		Recorder->TrimRecordedFramesBefore(OldestReplayable);
	}
}

void UCadenceSubsystem::SetInputRecordersResimulating(UWorld* World, bool bResimulating)
{
	check(IsInGameThread());
	if (World == nullptr)
	{
		return;
	}

	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		APlayerController* PC = It->Get();
		if (PC == nullptr || !PC->IsLocalController())
		{
			continue;
		}

		if (UCadencePlayerInput* Recorder = Cast<UCadencePlayerInput>(PC->PlayerInput))
		{
			if (bResimulating)
			{
				Recorder->BeginResimulation();
			}
			else
			{
				Recorder->EndResimulation();
			}
		}
	}
}

void UCadenceSubsystem::PublishDriverStats(UWorld* World, int32 NumSubticks)
{
	DriverStats.SubTicks = NumSubticks;
	DriverStats.UnspentTime = UnspentTime;

	/** Rolling one-second rate window counts both resim kinds: client redo-work is one event. */
	const double NowSeconds = FPlatformTime::Seconds();
	DriverStats.RateWindowResims += (uint64)DriverStats.PhysicsResims + (uint64)DriverStats.GameThreadResims;
	if (DriverStats.RateWindowStartTime == 0.0)
	{
		DriverStats.RateWindowStartTime = NowSeconds;
	}
	else if (const double Elapsed = NowSeconds - DriverStats.RateWindowStartTime; Elapsed >= 1.0)
	{
		DriverStats.ResimsPerSecond = (float)((double)DriverStats.RateWindowResims / Elapsed);
		DriverStats.RateWindowStartTime = NowSeconds;
		DriverStats.RateWindowResims = 0;
	}

	/** CSV: Set (not Accumulate) per-frame values so captures can answer "what was the dilation on frame 4210". */
	CSV_CUSTOM_STAT(Cadence, SubTicks, DriverStats.SubTicks, ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(Cadence, UnspentMs, (float)(DriverStats.UnspentTime * 1000.0), ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(Cadence, Dilation, DriverStats.Dilation, ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(Cadence, TickOffset, (float)CurrentTickOffset, ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(Cadence, ResimsPerSecond, DriverStats.ResimsPerSecond, ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(Cadence, ResimDepth, DriverStats.LastResimSpanFrames, ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(Cadence, GTReplayFrames, DriverStats.GTReplayFrames, ECsvCustomStatOp::Set);
	CSV_CUSTOM_STAT(Cadence, DiscardedMs, (float)(DriverStats.DiscardedSeconds * 1000.0), ECsvCustomStatOp::Set);
	if (const UCadenceStateCacheSubsystem* HistoryStateCache = (World != nullptr && World->GetNetMode() == NM_Client) ? UCadenceStateCacheSubsystem::GetActiveFor(World) : nullptr)
	{
		CSV_CUSTOM_STAT(Cadence, HistoryHeldMs, (float)(HistoryStateCache->GetHistoryHeldSeconds() * 1000.0), ECsvCustomStatOp::Set);
	}

	if (GCadenceDebugOnScreen == 0 || GEngine == nullptr)
	{
		return;
	}

	/** One line per world keyed on stable PIE id so dedicated+2-clients each get own row (not overwritten). */
	const int32 MessageKey = 0x0CADE000 + UE::GetPlayInEditorID();
	const FCadenceDriverStats& S = DriverStats;
	GEngine->AddOnScreenDebugMessage(MessageKey, 1.1f, FColor::Cyan,
		FString::Printf(TEXT("[Cadence %s] f=%llu sf=%llu N=%d dil=%.2f%s off=%d%s | resim %.1f/s depth=%d gtReplay=%d | tot pt=%llu gt=%llu clamp=%llu (%.0f ms lost)"),
			*CadenceWorldTag(World),
			(unsigned long long)CadenceFrameNumber,
			(unsigned long long)GetCadenceServerFrameNumber(World),
			S.SubTicks, S.Dilation, S.bClamped ? TEXT(" CLAMPED") : TEXT(""),
			CurrentTickOffset, bTickOffsetAssigned ? TEXT("") : TEXT("(unset)"),
			S.ResimsPerSecond, S.LastResimSpanFrames, S.GTReplayFrames,
			(unsigned long long)S.TotalPhysicsResims, (unsigned long long)S.TotalGameThreadResims,
			(unsigned long long)S.TotalClampedFrames, S.TotalDiscardedSeconds * 1000.0));
}

namespace
{
	/** Brackets one replay: the state cache defers registry changes, local controllers report their input as externally replicated, and the engine input accumulators a replay feeds but never drains are put back. */
	class FCadenceReplayScope
	{
	public:
		FCadenceReplayScope(UWorld& World, UCadenceStateCacheSubsystem* InStateCache)
			: StateCache(InStateCache)
		{
			if (UCadenceStateCacheSubsystem* Cache = StateCache.Get())
			{
				Cache->SetResimInProgress(true);
				/** Before the rewind: what every tracked object shows now is what the correction must fade from. */
				Cache->BeginVisualCorrection();
			}

			for (FConstPlayerControllerIterator It = World.GetPlayerControllerIterator(); It; ++It)
			{
				APlayerController* PC = It->Get();
				if (PC == nullptr || !PC->IsLocalController())
				{
					continue;
				}

				Controllers.Add(FControllerSnapshot{ PC, PC->IsInputReplicatedExternally(), PC->RotationInput });

				/** Replayed input is input the server already has; no feature may send it again. */
				PC->SetInputReplicatedExternally(true);
				AddPawn(PC->GetPawn());
			}

			/** Other players' pawns too: re-fired remote input reaches them through the same accumulators. */
			if (const AGameStateBase* GameState = World.GetGameState())
			{
				for (const APlayerState* PS : GameState->PlayerArray)
				{
					AddPawn(PS ? PS->GetPawn() : nullptr);
				}
			}
		}

		~FCadenceReplayScope()
		{
			bool bReplayFedAccumulators = false;
			for (const FControllerSnapshot& Snapshot : Controllers)
			{
				if (APlayerController* PC = Snapshot.PC.Get())
				{
					bReplayFedAccumulators |= (PC->RotationInput != Snapshot.RotationInput);
					PC->RotationInput = Snapshot.RotationInput;
					PC->SetInputReplicatedExternally(Snapshot.bInputReplicatedExternally);
				}
			}

			for (const FPawnSnapshot& Snapshot : Pawns)
			{
				if (APawn* Pawn = Snapshot.Pawn.Get())
				{
					bReplayFedAccumulators |= (Pawn->Internal_GetPendingMovementInputVector() != Snapshot.PendingMovementInput)
						|| (Pawn->Internal_GetLastMovementInputVector() != Snapshot.LastMovementInput);
					RestoreMovementInput(*Pawn, Snapshot);
				}
			}

			/** ensure compiles out with DO_ENSURE, so shipping builds pay nothing but the compare. */
			ensureMsgf(!bReplayFedAccumulators, TEXT("A Cadence replay fed APlayerController::RotationInput or APawn movement input, which only a forward tick drains; the replay's contributions were discarded. Input that is not consumed during a resim must not be processed during it."));

			if (UCadenceStateCacheSubsystem* Cache = StateCache.Get())
			{
				/** After the replay reached the present: the jump from what was shown becomes a fading render offset. */
				Cache->EndVisualCorrection();
				Cache->SetResimInProgress(false);
			}
		}

	private:
		struct FControllerSnapshot
		{
			TWeakObjectPtr<APlayerController> PC;
			bool bInputReplicatedExternally = false;
			FRotator RotationInput = FRotator::ZeroRotator;
		};

		struct FPawnSnapshot
		{
			TWeakObjectPtr<APawn> Pawn;
			FVector PendingMovementInput = FVector::ZeroVector;
			FVector LastMovementInput = FVector::ZeroVector;
		};

		void AddPawn(APawn* Pawn)
		{
			if (Pawn != nullptr && !Pawns.ContainsByPredicate([Pawn](const FPawnSnapshot& Snapshot) { return Snapshot.Pawn.Get() == Pawn; }))
			{
				Pawns.Add(FPawnSnapshot{ Pawn, Pawn->Internal_GetPendingMovementInputVector(), Pawn->Internal_GetLastMovementInputVector() });
			}
		}

		static void RestoreMovementInput(APawn& Pawn, const FPawnSnapshot& Snapshot)
		{
			/** Consume copies pending into last and zeroes pending, so last is rebuilt through it before pending is re-added. */
			Pawn.Internal_ConsumeMovementInputVector();
			Pawn.Internal_AddMovementInput(Snapshot.LastMovementInput, /*bForce*/ true);
			Pawn.Internal_ConsumeMovementInputVector();
			Pawn.Internal_AddMovementInput(Snapshot.PendingMovementInput, /*bForce*/ true);
		}

		TWeakObjectPtr<UCadenceStateCacheSubsystem> StateCache;
		TArray<FControllerSnapshot> Controllers;
		TArray<FPawnSnapshot> Pawns;
	};
}

void UCadenceSubsystem::SyncPhysicsResimOwnership(UWorld* World, Chaos::FPhysicsSolver* Solver)
{
	check(IsInGameThread());

	/** Claim keyed on this subsystem, so Release only gives back our own; the fixed sub-tick model alone drives the physics resim from the game thread, the variable frame leaves it to the physics thread. */
	const bool bPhysicsResimEnabled = GCadencePhysicsResimDriveFromGameThread != 0 && EngagedFrameModel != ECadenceFrameModel::VariableFrame;
	if (Solver->GetResimulationManager().IsDrivenBy(this) != bPhysicsResimEnabled)
	{
		bool bTransitioned = true;
		if (bPhysicsResimEnabled)
		{
			bTransitioned = Solver->GetResimulationManager().AcquireDriver(this);
		}
		else
		{
			Solver->GetResimulationManager().ReleaseDriver(this);
		}

		/** Log ownership transitions: definitive proof of which path owns physics resim. */
		if (bTransitioned)
		{
			UE_CADENCE_LOG(Log, "Physics resim ownership %ls by Cadence (stock PT resim %ls)",
				bPhysicsResimEnabled ? TEXT("ACQUIRED") : TEXT("RELEASED"),
				bPhysicsResimEnabled ? TEXT("now SUPPRESSED - only the Cadence GT driver can drive the physics resim") : TEXT("now ACTIVE - stock PT resim restored"));
		}
	}

	/** A game-thread divergence can only step physics if the solver records history, which otherwise only physics replication or a NetworkPhysicsComponent turns on. The async solver may still be stepping the last dispatch, which the capture must not race. */
	if (bPhysicsResimEnabled && GCadenceResimAlwaysStepPhysics != 0 && Solver->GetRewindData() == nullptr)
	{
		Solver->WaitOnPendingTasks_External();
		Solver->EnableRewindCapture(HistoryBudget.StepRecords);
		bRewindCaptureEnabledByCadence = true;
		bRewindCaptureFresh = true;
		UE_CADENCE_LOG(Log, "Enabled physics rewind capture (%d frames) so game-thread resims also step physics (cadence.Resim.AlwaysStepPhysics)", HistoryBudget.StepRecords);
	}
	else if (bPhysicsResimEnabled && bRewindCaptureEnabledByCadence && !bRewindCaptureFresh && Solver->GetRewindData() != nullptr)
	{
		/** Cadence's rewind history from an earlier engagement or budget holds another step's frames at another size: it starts over for this one. */
		Solver->WaitOnPendingTasks_External();
		Solver->EnableRewindCapture(HistoryBudget.StepRecords);
		bRewindCaptureFresh = true;
		UE_CADENCE_LOG(Log, "Physics rewind capture started over (%d frames) for the engaged history budget", HistoryBudget.StepRecords);
	}

	/** Declare before recording this frame's history; retract (never just skip) whenever nothing will replay these bodies, or a stale FullResim classification HardDesyncs them. */
	if (bPhysicsResimEnabled && GCadenceResimMarshalGameThreadWrites != 0)
	{
		DeclareGameThreadDrivenBodies(World, Solver);
	}
	else if (!DeclaredFullResimObjects.IsEmpty() || DeclaredFullResimSolver != nullptr)
	{
		ReleaseFullResimDeclaration(Solver);
	}
}

void UCadenceSubsystem::DrivePhysicsResim(UWorld* World)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(Cadence_DrivePhysicsResim);
	UE::Cadence::FCadencePerfScope PhysicsResimScope(&PerfCounters, UE::Cadence::EPerfPhase::PhysicsResim);

	check(IsInGameThread());

	/** Re-entrance guard: GT task during PT wait would run against rewound state. */
	if (!ensureMsgf(!bInResimDrive, TEXT("Cadence physics resim driver re-entered while a resim was already in progress")))
	{
		return;
	}
	TGuardValue<bool> ResimDriveGuard(bInResimDrive, true);

	/** Ownership synced at RunFixedTicks top (before sub-ticks); no-op if Cadence does not own it. */
	FPhysScene* PhysScene = World ? World->GetPhysicsScene() : nullptr;
	Chaos::FPhysicsSolver* Solver = PhysScene ? PhysScene->GetSolver() : nullptr;
	if (Solver == nullptr || !Solver->GetResimulationManager().IsDrivenBy(this))
	{
		return;
	}

	const bool bLog = GCadenceDebugLogPhysicsResim != 0;
	const bool bMarshalGameThreadWrites = GCadenceResimMarshalGameThreadWrites != 0;
	const uint64 ResimStartCycles = UE::Cadence::Reports::IsEnabled() ? FPlatformTime::Cycles64() : 0;

	/** Every tracked object's head pose before the rewind, so the report can say how far the resim moved each one. */
	TArray<FCadenceTrackedState> HeadStatesBefore;
	if (UCadenceStateCacheSubsystem* HeadCache = UE::Cadence::Reports::IsEnabled() ? UCadenceStateCacheSubsystem::GetActiveFor(World) : nullptr)
	{
		HeadCache->ReadTrackedStates(HeadStatesBefore);
	}

	if (UCadenceStateCacheSubsystem* StateCache = UCadenceStateCacheSubsystem::GetActiveFor(World))
	{
		/** Frame-only request, like a GT-only divergence: attributed to the last simulated frame, so it min-merges with any request made while that frame was stepped. Counted from the last forced resim since a frame advances several sub-ticks at once. */
		const int32 ForceResimInterval = GCadenceDebugForceResimInterval;
		const uint64 ForceResimDepth = static_cast<uint64>(FMath::Max(1, GCadenceDebugForceResimDepth));
		if (ForceResimInterval > 0 && World->GetNetMode() == NM_Client && CadenceFrameNumber > ForceResimDepth
			&& CadenceFrameNumber >= DebugLastForcedResimFrame + static_cast<uint64>(ForceResimInterval))
		{
			DebugLastForcedResimFrame = CadenceFrameNumber;
			Solver->GetResimulationManager().RequestResimFrame_External(static_cast<int32>(CadenceFrameNumber - ForceResimDepth));

			if (bLog)
			{
				UE_CADENCE_LOG(Log, "CadenceFrame=%llu FORCED physics resim from step %llu (cadence.Debug.ForceResimInterval=%d)",
					(unsigned long long)CadenceFrameNumber, (unsigned long long)(CadenceFrameNumber - ForceResimDepth), ForceResimInterval);
			}
		}

		/** Visibility over efficiency: a game-thread-only divergence also resimulates physics, so game-thread-driven bodies take their replayed writes and every resim shows up in CVD. */
		if (bMarshalGameThreadWrites && GCadenceResimAlwaysStepPhysics != 0)
		{
			const int32 GameThreadResimFrame = StateCache->PeekEarliestPendingGTResimFrame();
			if (GameThreadResimFrame != INDEX_NONE && CanReplayGameThread(World, (uint64)GameThreadResimFrame))
			{
				/** Frame L itself: cache[L] and FRewindData frame L are both the state step L starts from. */
				Solver->GetResimulationManager().RequestResimFrame_External(GameThreadResimFrame);
				if (bLog)
				{
					UE_CADENCE_LOG(Log, "CadenceFrame=%llu game-thread divergence at lf=%d requested a physics resim from step %d (cadence.Resim.AlwaysStepPhysics)",
						(unsigned long long)CadenceFrameNumber, GameThreadResimFrame, GameThreadResimFrame);
				}
			}
		}

	}

	/** Query the replayable range; ResimStep is clamped by Begin if push-data history is insufficient; must reach head frame. */
	int32 ResimStep = INDEX_NONE;
	int32 LastStep = INDEX_NONE;
	if (!Solver->GetResimulationManager().QueryResimRange_External(ResimStep, LastStep))
	{
		/** No physics desync: a game-thread-only divergence stays with DriveGameThreadResim, which does not rewind physics. Absence of "Physics resim DRIVEN" below is the signal that no resim ran. */
		return;
	}

	/** Physics is desynced too: an earlier game-thread divergence joins this resim from its own frame, so both halves share one rewind point. */
	const int32 PhysicsResimStep = ResimStep;
	if (bMarshalGameThreadWrites)
	{
		const UCadenceStateCacheSubsystem* StateCache = UCadenceStateCacheSubsystem::GetActiveFor(World);
		const int32 GameThreadResimFrame = StateCache ? StateCache->PeekEarliestPendingGTResimFrame() : INDEX_NONE;

		/** Frame L itself: cache[L] and FRewindData frame L are both the state step L starts from. Begin clamps it to the recorded history. */
		if (GameThreadResimFrame != INDEX_NONE && GameThreadResimFrame < ResimStep && CanReplayGameThread(World, (uint64)GameThreadResimFrame))
		{
			if (bLog)
			{
				UE_CADENCE_LOG(Log, "CadenceFrame=%llu game-thread divergence at lf=%d pulls the pending physics resim back from step %d",
					(unsigned long long)CadenceFrameNumber, GameThreadResimFrame, ResimStep);
			}
			ResimStep = GameThreadResimFrame;
		}
	}

	/** Begin can refuse if frame outside rewind history; a pulled-back start falls back to the physics resim's own, which the query validated, and the game-thread targets wait for their own resim. */
	bool bBegun = Solver->GetResimulationManager().BeginResimulation_External(ResimStep, LastStep);
	if (!bBegun && ResimStep != PhysicsResimStep)
	{
		ResimStep = PhysicsResimStep;
		bBegun = Solver->GetResimulationManager().BeginResimulation_External(ResimStep, LastStep);
	}
	if (!bBegun)
	{
		if (bLog)
		{
			UE_CADENCE_LOG(Warning, "CadenceFrame=%llu Physics resim REFUSED at Begin (CanRewind/AllowRewind false) for step %d..%d",
				(unsigned long long)CadenceFrameNumber, ResimStep, LastStep);
		}
		return;
	}

	/** The head is the last simulated frame, and the physics resim must end on it: frame N is step N. */
	ensureMsgf((uint64)LastStep == CadenceFrameNumber, TEXT("Cadence physics resim ends at step %d but the head frame is %llu"), LastStep, (unsigned long long)CadenceFrameNumber);

	UCadenceStateCacheSubsystem* StateCache = UCadenceStateCacheSubsystem::GetActiveFor(World);

	/** Opened before the game-thread rewind, whose restores already call out into gameplay. */
	TOptional<FCadenceReplayScope> ReplayScope;
	if (bMarshalGameThreadWrites && CanReplayGameThread(World, (uint64)ResimStep))
	{
		ReplayScope.Emplace(*World, StateCache);
	}

	/** Replay GT interleaved with physics steps; marshal ordinary writes to overlays via Begin/EndExternalResimFrame. */
	FCadenceGameThreadReplayContext ReplayContext;
	bool bReplayGameThread = false;
	if (ReplayScope.IsSet())
	{
		TArray<FCadenceGTResimTarget> Targets;
		TakeTargetsForPhysicsResim(*StateCache, (uint64)ResimStep, Targets);

		bReplayGameThread = BeginGameThreadReplay(World, (uint64)ResimStep, /*bPhysicsRewound*/ true, Targets, ReplayContext);
		if (bReplayGameThread)
		{
			if (GCadenceGTResimDebugLog != 0)
			{
				UE_CADENCE_LOG(Log, "CadenceFrame=%llu GT replay INTERLEAVED with physics resim: rewound %d actor(s) to lf=%llu, replaying %llu..%llu, %d corrected, %d skipped, input re-fired for %ls",
					(unsigned long long)ReplayContext.LiveHeadFrame, ReplayContext.ReplayObjects.Num(), (unsigned long long)ResimStep,
					(unsigned long long)ResimStep, (unsigned long long)ReplayContext.LiveHeadFrame, ReplayContext.NumCorrections, ReplayContext.NumSkipped,
					*DescribeReplayPlayers(ReplayContext.ReplayPlayers));
			}
		}
		else
		{
			/** Nothing rewound: empty set would be full World->Tick; decline (GT has no frame to disagree about); re-queue drained targets. */
			if (!Targets.IsEmpty())
			{
				StateCache->RequeuePendingGTResims(Targets);
			}

			/** Nothing tracked and nothing queued is the ordinary physics-only case - a pawn corrected entirely by the Chaos resim registers nothing with the state cache - so only a skipped actor or a re-queued correction means something that was expected to replay did not. */
			if (ReplayContext.NumSkipped == 0 && Targets.IsEmpty())
			{
				UE_CADENCE_LOG(Verbose, "CadenceFrame=%llu GT replay stood down at lf=%llu: no tracked non-physics actors and no player input to re-fire, so the physics resim is the whole correction.",
					(unsigned long long)CadenceFrameNumber, (unsigned long long)ResimStep);
			}
			else
			{
				UE_CADENCE_LOG(Warning, "CadenceFrame=%llu GT replay DECLINED at lf=%llu: the rewind restored 0 of %d tracked actor(s) (no cached state at that frame). %d correction(s) re-queued; the physics resim proceeds alone.",
					(unsigned long long)CadenceFrameNumber, (unsigned long long)ResimStep, ReplayContext.NumSkipped, Targets.Num());
			}

			ReplayScope.Reset();
		}
	}

	/** Without this the resim below looks the same either way: it steps recorded push data alone, and no input re-fires. */
	if (bLog && bMarshalGameThreadWrites && !bReplayGameThread)
	{
		UE_CADENCE_LOG(Log, "CadenceFrame=%llu GT replay did NOT join the physics resim from step %d: %ls",
			(unsigned long long)CadenceFrameNumber, ResimStep,
			CanReplayGameThread(World, (uint64)ResimStep)
				? TEXT("nothing to replay (no tracked actor restored and no player input to re-fire)")
				: TEXT("cannot replay (cadence.GTResim.Enable 0, not a client, state cache inactive, or the resim starts at frame 0 / ahead of the head frame)"));
	}

	/** Suppress input recording for replay; pair release on all exits (see SetInputRecordersResimulating). */
	if (bReplayGameThread)
	{
		SetInputRecordersResimulating(World, true);
	}
	ON_SCOPE_EXIT
	{
		if (bReplayGameThread)
		{
			SetInputRecordersResimulating(World, false);
		}
	};

	if (bReplayGameThread)
	{
		/** MUST detach proxies from parked forward producer after rewind but before BeginExternalResimFrame: rewind dirtied them in the forward buffer, but parked buffer silently skips pinned proxies; detaching re-opens them for resim buffer with pending writes intact. */
		DetachTrackedProxiesFromForwardProducer(Solver, ReplayContext.StateCache, ReplayContext.ReplayObjects);

		/** Same for bodies the replayed input drives: a pinned proxy would silently drop the fresh forces. */
		DetachObservedInputBodiesFromForwardProducer(Solver, static_cast<uint64>(ResimStep), static_cast<uint64>(LastStep));
	}

	for (int32 Step = ResimStep; Step <= LastStep; ++Step)
	{
		if (bReplayGameThread)
		{
			Solver->GetResimulationManager().BeginStepMarshalling_External(Step);

			/** Cadence frame == solver frame (1:1 pairing), so the step IS the frame to replay; its recapture restores any object whose slot holds server state. */
			ReplayGameThreadFrame(ReplayContext, (uint64)Step, ReplayContext.ReplayPlayers);

			/** EVERY replayed frame: the step applies the recorded push data first, so the overlay must be re-dirtied here to win over it. */
			MarkResimBodiesDirtyForMarshalling(ReplayContext);
			MarkObservedInputBodiesDirtyForMarshalling(Solver, static_cast<uint64>(Step));

			Solver->GetResimulationManager().EndStepMarshalling_External(Step);
		}

		/** After the marshalling bracket, not inside it: the advance consumes what the bracket captured. */
		Solver->GetResimulationManager().ResimulateStep_External(Step, /*bFirst*/ Step == ResimStep);
	}

	if (bReplayGameThread)
	{
		/** Guard, empty while the head equals LastStep (ensured above): trailing GT frames with no physics step re-fire as a GT-only resim would. */
		ReplayGameThreadToHead(ReplayContext, (uint64)LastStep + 1);

		/** Signal DriveGameThreadResim (runs next) not to replay again. */
		bGameThreadResimDrivenByPhysicsThisFrame = true;
	}

	Solver->GetResimulationManager().EndResimulation_External();

	if (bReplayGameThread)
	{
		EndGameThreadReplay(ReplayContext);
		ReplayScope.Reset();
		ReportResim(World, static_cast<uint64>(ResimStep), ReplayContext.LiveHeadFrame, (LastStep - ResimStep) + 1, ReplayContext.NumCorrections, ResimStartCycles, ReplayContext.StateCache, HeadStatesBefore, /*bSkipped*/ false);

		if (bLog && ReplayContext.NumReassertedBodies > 0)
		{
			UE_CADENCE_LOG(Log, "CadenceFrame=%llu Resim re-assert: pushed %d body/bodies of %d object(s) on %d step(s)",
				(unsigned long long)CadenceFrameNumber, ReplayContext.NumReassertedBodies, ReplayContext.NumReassertedObjects, ReplayContext.NumReassertSteps);
		}
	}
	else if (StateCache != nullptr)
	{
		/** Without a game-thread replay the resim stepped recorded writes that may predate a correction, so put tracked bodies back on their head pose. */
		TArray<UObject*> TrackedObjects;
		StateCache->GetTrackedObjects(TrackedObjects);
		const int32 NumPushed = StateCache->PushPhysicsBodies(TrackedObjects);
		if (bLog && NumPushed > 0)
		{
			UE_CADENCE_LOG(Log, "CadenceFrame=%llu physics resim ran without a game-thread replay: re-pushed %d tracked body/bodies at head",
				(unsigned long long)CadenceFrameNumber, NumPushed);
		}
	}

	/** Count here not at request: declined requests would overstate resim rate. */
	++DriverStats.PhysicsResims;
	++DriverStats.TotalPhysicsResims;
	DriverStats.LastResimSpanFrames = (LastStep - ResimStep) + 1;
	DriverStats.MaxResimSpanFrames = FMath::Max(DriverStats.MaxResimSpanFrames, DriverStats.LastResimSpanFrames);
	DriverStats.SumResimSpanFrames += DriverStats.LastResimSpanFrames;

	if (bLog)
	{
		/** This line proves Cadence GT driver (not stock PT resim) resimulated the misprediction. */
		UE_CADENCE_LOG(Log, "CadenceFrame=%llu Physics resim DRIVEN by Cadence GT: replayed steps %d..%d (%d frames, ending at solver frame %d)",
			(unsigned long long)CadenceFrameNumber, ResimStep, LastStep, (LastStep - ResimStep) + 1, Solver->GetCurrentFrame());
	}
}

void UCadenceSubsystem::ServerPushOwnerStates(UWorld* World, UCadenceStateCacheSubsystem* StateCache)
{
	check(IsInGameThread());

	if (GCadenceGTResimEnable == 0 || World == nullptr || StateCache == nullptr)
	{
		return;
	}

	TArray<FCadenceTrackedState> TrackedStates;
	StateCache->ReadTrackedStates(TrackedStates);

	/** Read after the frame ticked, so it is the state the next frame starts from, numbered like the client's cache slot. */
	const int32 StateFrame = (int32)(CadenceFrameNumber + 1);

	/** A tracked entity the server never moves again is never re-stamped, so its state also goes to every client at a low keyframe rate. */
	const int32 EntityKeyframeFrames = GCadenceEntityKeyframeFrames;
	const bool bEntityKeyframe = EntityKeyframeFrames > 0 && (CadenceFrameNumber % (uint64)EntityKeyframeFrames) == 0;

	for (const FCadenceTrackedState& Tracked : TrackedStates)
	{
		UObject* Object = Tracked.Object.Get();
		if (Object == nullptr)
		{
			continue;
		}

		/** Owner-scoped: the connection the source names gets no replicated state for the object; everyone else does. */
		if (UNetConnection* Connection = Tracked.OwnerConnection.Get())
		{
			if (ACadenceClientManager* Manager = FindManagerForConnection(Connection))
			{
				Manager->ClientReceiveCadenceState(Object, Tracked.State.X, Tracked.State.R, Tracked.State.S, StateFrame);
			}
			continue;
		}

		/** An actor re-stamps its replicated movement whenever it moves, so only non-actor objects need the keyframe. */
		if (bEntityKeyframe && !Object->IsA<AActor>())
		{
			/** Owner and observers alike; a connection the object is not replicated to receives null and counts a drop. */
			for (const TPair<TObjectPtr<UNetConnection>, TObjectPtr<ACadenceClientManager>>& Pair : SpawnedManagers)
			{
				if (ACadenceClientManager* Manager = Pair.Value)
				{
					Manager->ClientReceiveCadenceState(Object, Tracked.State.X, Tracked.State.R, Tracked.State.S, StateFrame);
				}
			}
		}
	}
}

void UCadenceSubsystem::InstallMovementHandler(UWorld* World)
{
	check(IsInGameThread());

	if (World == nullptr || ReplicatedMovementHandler.IsValid())
	{
		return;
	}

	LLM_SCOPE_BYTAG(Cadence_Simulation);
	ReplicatedMovementHandler = MakeUnique<FCadenceReplicatedMovementHandler>(World);
	World->SetReplicatedMovementHandler(ReplicatedMovementHandler.Get());
}

void UCadenceSubsystem::ReleaseMovementHandler(UWorld* World)
{
	check(IsInGameThread());

	/** Clear world BEFORE reset: reverse order leaves world pointing at freed memory. */
	if (World != nullptr && ReplicatedMovementHandler.IsValid())
	{
		World->ClearReplicatedMovementHandler(ReplicatedMovementHandler.Get());
	}
	ReplicatedMovementHandler.Reset();
}

bool UCadenceSubsystem::IsResimulatingFrame(const UWorld* World)
{
	if (World == nullptr)
	{
		return false;
	}
	const UCadenceSubsystem* Cadence = World->GetSubsystem<UCadenceSubsystem>();
	return Cadence != nullptr && Cadence->bResimulatingFrame;
}

void UCadenceSubsystem::OrderAfterLocalInput(FTickFunction& TickFunction)
{
	check(IsInGameThread());

	if (!InputOrderedTicks.ContainsByPredicate([&TickFunction](const FCadenceInputOrderedTick& Ordered) { return Ordered.TickFunction == &TickFunction; }))
	{
		FCadenceInputOrderedTick& Ordered = InputOrderedTicks.AddDefaulted_GetRef();
		Ordered.TickFunction = &TickFunction;
	}

	/** Ordered at once rather than at the next outer frame, so a tick added mid-frame already waits for input on its first run. */
	RefreshInputTickOrdering();
}

void UCadenceSubsystem::RemoveInputOrdering(FTickFunction& TickFunction)
{
	check(IsInGameThread());

	const int32 Index = InputOrderedTicks.IndexOfByPredicate([&TickFunction](const FCadenceInputOrderedTick& Ordered) { return Ordered.TickFunction == &TickFunction; });
	if (Index != INDEX_NONE)
	{
		SyncInputOrdering(InputOrderedTicks[Index], TConstArrayView<APlayerController*>());
		InputOrderedTicks.RemoveAt(Index);
	}
}

void UCadenceSubsystem::RefreshInputTickOrdering()
{
	UWorld* World = GetWorld();
	TArray<APlayerController*, TInlineAllocator<4>> LocalControllers;
	if (bRunning && World != nullptr)
	{
		for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
		{
			APlayerController* PC = It->Get();
			if (PC != nullptr && PC->IsLocalController())
			{
				LocalControllers.Add(PC);
			}
		}
	}

	for (FCadenceInputOrderedTick& Ordered : InputOrderedTicks)
	{
		SyncInputOrdering(Ordered, LocalControllers);
	}
}

void UCadenceSubsystem::SyncInputOrdering(FCadenceInputOrderedTick& Ordered, TConstArrayView<APlayerController*> LocalControllers)
{
	LLM_SCOPE_BYTAG(Cadence_Simulation);
	for (int32 Index = Ordered.Controllers.Num() - 1; Index >= 0; --Index)
	{
		APlayerController* PC = Ordered.Controllers[Index].Get();
		if (PC == nullptr || !LocalControllers.Contains(PC))
		{
			if (PC != nullptr)
			{
				Ordered.TickFunction->RemovePrerequisite(PC, PC->PrimaryActorTick);
			}
			Ordered.Controllers.RemoveAtSwap(Index);
		}
	}

	for (APlayerController* PC : LocalControllers)
	{
		if (!Ordered.Controllers.Contains(PC))
		{
			Ordered.TickFunction->AddPrerequisite(PC, PC->PrimaryActorTick);
			Ordered.Controllers.Add(PC);
		}
	}
}

bool UCadenceSubsystem::CanReplayGameThread(UWorld* World, uint64 FirstReplayFrame) const
{
	check(IsInGameThread());

	/** Every precondition knowable before attempting rewind; must agree with Begin to avoid single-half-rewind defect. */
	if (GCadenceGTResimEnable == 0 || World == nullptr || World->GetNetMode() != NM_Client)
	{
		return false;
	}

	if (UCadenceStateCacheSubsystem::GetActiveFor(World) == nullptr)
	{
		return false;
	}

	/** Nothing is ever captured into slot 0: capture fills slot N+1 after frame N. */
	if (FirstReplayFrame == 0)
	{
		return false;
	}

	/** Nothing to replay forward of physics correction. */
	if (CadenceFrameNumber < FirstReplayFrame)
	{
		return false;
	}

	return true;
}

void UCadenceSubsystem::TakeTargetsForPhysicsResim(UCadenceStateCacheSubsystem& StateCache, uint64 FirstReplayFrame, TArray<FCadenceGTResimTarget>& OutTargets)
{
	check(IsInGameThread());

	/** Same rewind point for both halves for coherent interleave; every drained divergence at or after it is served by the slots this replay reads. */
	StateCache.TakePendingGTResims(OutTargets);

	/** A divergence at L is served by a replay starting at L or earlier. Older ones go back on the queue and are owed a game-thread resim this same frame, so none can starve behind a physics resim that never reaches back to them. */
	TArray<FCadenceGTResimTarget> TooOldToApply;
	for (int32 Index = OutTargets.Num() - 1; Index >= 0; --Index)
	{
		if (OutTargets[Index].LocalFrame < FirstReplayFrame)
		{
			TooOldToApply.Add(OutTargets[Index]);
			OutTargets.RemoveAtSwap(Index, EAllowShrinking::No);
		}
	}

	if (!TooOldToApply.IsEmpty())
	{
		StateCache.RequeuePendingGTResims(TooOldToApply);
		bGameThreadResimOwedAfterPhysics = true;

		UE_CADENCE_LOG(Warning, "GT replay starts at lf=%llu but %d queued correction(s) target an earlier frame (the resim start was clamped forward). Re-queued for a game-thread resim after this one.",
			(unsigned long long)FirstReplayFrame, TooOldToApply.Num());
	}
}

bool UCadenceSubsystem::BeginGameThreadReplay(UWorld* World, uint64 FirstReplayFrame, bool bPhysicsRewound, TConstArrayView<FCadenceGTResimTarget> Targets, FCadenceGameThreadReplayContext& OutContext)
{
	check(IsInGameThread());

	if (!CanReplayGameThread(World, FirstReplayFrame))
	{
		return false;
	}

	UCadenceStateCacheSubsystem* StateCache = UCadenceStateCacheSubsystem::GetActiveFor(World);

	/** Slot N is the state frame N starts from, so the first replayed frame is the one rewound to. */
	const uint64 RewindFrame = FirstReplayFrame;
	OutContext.FirstReplayFrame = FirstReplayFrame;

	/** Replay set IS restored set (not full tracked set): an unrestored object replays from head state, records as corrected history. */
	TArray<UObject*> SkippedObjects;
	StateCache->RewindAllToFrame(RewindFrame, OutContext.ReplayObjects, SkippedObjects, CadenceFrameNumber + 1);

	GatherReplayPlayers(World, StateCache, OutContext.ReplayObjects, bPhysicsRewound, OutContext.ReplayPlayers);

	OutContext.World = World;
	OutContext.StateCache = StateCache;
	OutContext.InputBuffer = World->GetSubsystem<UCadenceInputSubsystem>();
	OutContext.bVariableFrame = (EngagedFrameModel == ECadenceFrameModel::VariableFrame);
	OutContext.FixedDeltaTime = OutContext.bVariableFrame ? LastVariableFrameDt : FrameFixedDeltaTime;
	OutContext.LiveHeadFrame = CadenceFrameNumber;
	OutContext.FirstReplayFrame = FirstReplayFrame;
	OutContext.bPhysicsRewound = bPhysicsRewound;
	OutContext.NumCorrections = Targets.Num();
	OutContext.NumSkipped = SkippedObjects.Num();

	/** With nothing tracked and nothing queued, a replay of input alone is safe: the resim restores the bodies it drives, and their recorded forces must not outlive a corrected input. */
	const bool bReplayInputOnly = OutContext.ReplayObjects.IsEmpty() && SkippedObjects.IsEmpty() && Targets.IsEmpty() && !OutContext.ReplayPlayers.IsEmpty();
	return !OutContext.ReplayObjects.IsEmpty() || bReplayInputOnly;
}

void UCadenceSubsystem::ReplayGameThreadToHead(const FCadenceGameThreadReplayContext& ReplayContext, uint64 FirstFrame)
{
	if (FirstFrame <= ReplayContext.LiveHeadFrame)
	{
		/** Frames with no physics step replay as a game-thread-only resim does: only input driving a rewound object re-fires. */
		TArray<FCadenceReplayPlayer> UnsteppedReplayPlayers;
		TConstArrayView<FCadenceReplayPlayer> ReplayPlayers = ReplayContext.ReplayPlayers;
		if (ReplayContext.bPhysicsRewound)
		{
			GatherReplayPlayers(ReplayContext.World, ReplayContext.StateCache, ReplayContext.ReplayObjects, /*bPhysicsRewound*/ false, UnsteppedReplayPlayers);
			ReplayPlayers = UnsteppedReplayPlayers;
		}

		/** Each recapture restores objects whose slot holds server state. */
		for (uint64 Frame = FirstFrame; Frame <= ReplayContext.LiveHeadFrame; ++Frame)
		{
			ReplayGameThreadFrame(ReplayContext, Frame, ReplayPlayers);
		}
	}

	CadenceFrameNumber = ReplayContext.LiveHeadFrame;
}

void UCadenceSubsystem::EndGameThreadReplay(const FCadenceGameThreadReplayContext& ReplayContext)
{
	/** Restores and recaptures generated no overlaps; one refresh at head brings overlap state to the net result. */
	if (ReplayContext.StateCache != nullptr)
	{
		ReplayContext.StateCache->RefreshOverlaps(ReplayContext.ReplayObjects);
	}
}

void UCadenceSubsystem::DeclareGameThreadDrivenBodies(UWorld* World, Chaos::FPhysicsSolver* Solver)
{
	LLM_SCOPE_BYTAG(Cadence_Simulation);
	check(IsInGameThread());

	TArray<Chaos::FConstPhysicsObjectHandle> PhysicsObjects;
	TArray<UObject*> TrackedObjects;

	/** Null if Cadence/state-cache gone: empty set retracts declaration rather than leaving it stale. */
	if (UCadenceStateCacheSubsystem* StateCache = UCadenceStateCacheSubsystem::GetActiveFor(World))
	{
		/** The same bodies MarkResimBodiesDirtyForMarshalling pushes: a pushed body left undeclared resimulates as a follower and its replayed write is snapped away. */
		StateCache->GetTrackedObjects(TrackedObjects);
		TArray<FBodyInstance*> Bodies;
		StateCache->GetPhysicsBodies(TrackedObjects, Bodies);
		PhysicsObjects.Reserve(Bodies.Num());

		for (FBodyInstance* Body : Bodies)
		{
			FPhysicsActorHandle ActorHandle = Body->GetPhysicsActor();
			if (Chaos::FPhysicsObjectHandle PhysicsObject = ActorHandle ? ActorHandle->GetPhysicsObject() : nullptr)
			{
				/** Unique: the declared set is compared against the previous one to decide whether to re-push. */
				PhysicsObjects.AddUnique(PhysicsObject);
			}
		}
	}

	/** Sort by handle address for order-independent change comparison; use Algo::Sort not TArray::Sort. */
	Algo::Sort(PhysicsObjects, [](Chaos::FConstPhysicsObjectHandle A, Chaos::FConstPhysicsObjectHandle B)
		{
			return reinterpret_cast<UPTRINT>(A) < reinterpret_cast<UPTRINT>(B);
		});

	/** Push only on change: SetFullResimObjects_External is too heavy to run unconditionally every frame. */
	if (Solver == DeclaredFullResimSolver && PhysicsObjects == DeclaredFullResimObjects)
	{
		return;
	}

	/** Send even when empty: empties the set when the last object unregisters. */
	Solver->GetResimulationManager().SetFullResimObjects_External(PhysicsObjects);

	/** Logged on change only: zero declared while tracked is silent failure (all fall back to object-state heuristic). */
	if (PhysicsObjects.IsEmpty() && !TrackedObjects.IsEmpty())
	{
		UE_CADENCE_LOG(Warning, "Declared NO game-thread-driven bodies to the solver though %d source(s) are tracked - none of them moves a valid FBodyInstance. Every body will be classified from object state instead (a kinematic body becomes ResimAsFollower and is driven from recorded history during a resim).",
			TrackedObjects.Num());
	}
	else
	{
		UE_CADENCE_LOG(Log, "Declared %d game-thread-driven body/bodies to the solver as FullResim, from %d tracked source(s)",
			PhysicsObjects.Num(), TrackedObjects.Num());
	}

	DeclaredFullResimSolver = Solver;
	DeclaredFullResimObjects = MoveTemp(PhysicsObjects);
	PeakDeclaredFullResimObjects = FMath::Max(PeakDeclaredFullResimObjects, DeclaredFullResimObjects.Num());
}

void UCadenceSubsystem::DetachTrackedProxiesFromForwardProducer(Chaos::FPhysicsSolver* Solver, const UCadenceStateCacheSubsystem* StateCache, const TArray<UObject*>& ReplayObjects)
{
	check(IsInGameThread());

	if (Solver == nullptr)
	{
		return;
	}

	const bool bLog = GCadenceDebugLogPhysicsResim != 0;

	/** Tracked sources name their own bodies, which reaches entities as well as actors. */
	TArray<FBodyInstance*> Bodies;
	if (StateCache != nullptr)
	{
		StateCache->GetPhysicsBodies(ReplayObjects, Bodies);
	}

	int32 NumDetached = 0;
	for (FBodyInstance* Body : Bodies)
	{
		/** Chaos physics actor handle IS the proxy (FDirtySet key). */
		if (IPhysicsProxyBase* Proxy = Body->GetPhysicsActor())
		{
			if (Proxy->GetDirtyIdx() != INDEX_NONE)
			{
				Solver->RemoveDirtyProxy(Proxy);
				++NumDetached;
			}
		}
	}

	if (bLog && NumDetached > 0)
	{
		UE_CADENCE_LOG(Log, "Resim: detached %d tracked prox(y/ies) pinned by the forward producer, so the replay can marshal them",
			NumDetached);
	}
}

void UCadenceSubsystem::MarkResimBodiesDirtyForMarshalling(FCadenceGameThreadReplayContext& ReplayContext)
{
	check(IsInGameThread());

	UCadenceStateCacheSubsystem* StateCache = ReplayContext.StateCache;
	if (StateCache == nullptr)
	{
		return;
	}

	/** Every replayed frame, even an unchanged pose: the recorded write is dropped only for a body the overlay re-pushes. */
	int32 NumObjectsPushed = 0;
	for (UObject* Object : ReplayContext.ReplayObjects)
	{
		const int32 NumPushed = StateCache->PushPhysicsBodies(MakeArrayView(&Object, 1));
		ReplayContext.NumReassertedBodies += NumPushed;
		NumObjectsPushed += (NumPushed > 0) ? 1 : 0;
	}

	ReplayContext.NumReassertedObjects = FMath::Max(ReplayContext.NumReassertedObjects, NumObjectsPushed);
	++ReplayContext.NumReassertSteps;
}

void UCadenceSubsystem::GatherReplayPlayers(UWorld* World, UCadenceStateCacheSubsystem* StateCache, const TArray<UObject*>& ReplayObjects, bool bPhysicsRewound, TArray<FCadenceReplayPlayer>& OutPlayers) const
{
	check(IsInGameThread());

	OutPlayers.Reset();
	UCadenceInputSubsystem* InputBuffer = World ? World->GetSubsystem<UCadenceInputSubsystem>() : nullptr;
	const AGameStateBase* GameState = World ? World->GetGameState() : nullptr;
	if (InputBuffer == nullptr || GameState == nullptr || StateCache == nullptr || !UCadenceInputSubsystem::IsInputEnabled())
	{
		return;
	}

	/** A tracked pawn the rewind skipped would move twice if its input fired from head state. */
	TArray<UObject*> TrackedObjects;
	StateCache->GetTrackedObjects(TrackedObjects);

	/** Without a physics rewind only input whose effects land on something this resim rewound re-fires: a replayed force would ride into the next forward step. */
	TArray<const APlayerState*> RewoundDrivers;
	StateCache->GetDrivingPlayers(ReplayObjects, RewoundDrivers);

	/** PlayerArray rather than controllers: a client has no controller for another player; one entry per player keeps the re-fire disjoint. */
	FCadenceInputSinks Sinks;
	for (const APlayerState* PS : GameState->PlayerArray)
	{
		/** Bots and unregistered players have nothing keyed under their id. */
		if (!UCadenceInputSubsystem::IsInputSourcePlayer(PS))
		{
			continue;
		}

		/** Rewound: the GT rewind restored the pawn, or the physics rewind restores its untracked simulating body; an untracked kinematic pawn is not rewound and its input would move it again. */
		APawn* Pawn = PS->GetPawn();
		const bool bPawnReplayed = Pawn != nullptr && ReplayObjects.Contains(Pawn);
		const UPrimitiveComponent* Root = Pawn ? Cast<UPrimitiveComponent>(Pawn->GetRootComponent()) : nullptr;
		const bool bPawnPhysicsRewound = bPhysicsRewound && !bPawnReplayed && Root != nullptr && Root->IsSimulatingPhysics() && !TrackedObjects.Contains(Pawn);
		APawn* RewoundPawn = (bPawnReplayed || bPawnPhysicsRewound) ? Pawn : nullptr;

		if (!bPhysicsRewound && RewoundPawn == nullptr && !RewoundDrivers.Contains(PS))
		{
			continue;
		}

		FCadenceReplayPlayer ReplayPlayer;
		ReplayPlayer.Player = PS;
		ReplayPlayer.RewoundPawn = RewoundPawn;

		const APlayerController* PC = PS->GetPlayerController();
		if (PC != nullptr && PC->IsLocalController())
		{
			/** Replayed from Cadence's recorder, or from one outside Cadence that bound OnReplayLocalInput. */
			if (!UCadenceInputSubsystem::HasLocalRecorder(PC) && !InputBuffer->OnReplayLocalInput.IsBound())
			{
				continue;
			}
			ReplayPlayer.Mode = (RewoundPawn != nullptr) ? ECadenceReplayInput::LocalFullRecord : ECadenceReplayInput::LocalControllerRecord;
		}
		else
		{
			/** Remote input fires from the ring, which only a client replays; a player with nothing to fire into, no sink and no listener, is left out. */
			Sinks.Reset();
			if (World->GetNetMode() == NM_Client)
			{
				InputBuffer->GatherInputSinks(*PS, ECadenceInputPass::Observer, /*bIncludePawn*/ RewoundPawn != nullptr, Sinks);
			}
			if (Sinks.IsEmpty() && (World->GetNetMode() != NM_Client || !InputBuffer->OnClientRemoteInputFired.IsBound()))
			{
				continue;
			}
			ReplayPlayer.Mode = ECadenceReplayInput::RemoteSinks;
		}

		OutPlayers.Add(ReplayPlayer);
	}
}

UCadenceSubsystem::FInputDispatchCaptureScope::FInputDispatchCaptureScope(const UWorld* World)
	: Cadence(UCadenceSubsystem::GetActiveFor(World))
{
	if (Cadence != nullptr)
	{
		Cadence->BeginInputDispatchCapture();
	}
}

UCadenceSubsystem::FInputDispatchCaptureScope::~FInputDispatchCaptureScope()
{
	if (Cadence != nullptr)
	{
		Cadence->EndInputDispatchCapture(Cadence->CadenceFrameNumber);
	}
}

bool UCadenceSubsystem::WantsObservedInputBodies() const
{
	return EngagedFrameModel != ECadenceFrameModel::VariableFrame
		&& GCadencePhysicsResimDriveFromGameThread != 0
		&& GCadenceResimMarshalGameThreadWrites != 0;
}

void UCadenceSubsystem::BeginInputDispatchCapture()
{
	check(IsInGameThread());

	if (InputDispatchCaptureDepth++ > 0)
	{
		return;
	}

	/** Nothing reads the observed frames but the fixed tick's physics resim. */
	if (!WantsObservedInputBodies())
	{
		return;
	}

	/** Clients only: a server never resimulates, and a replayed frame re-derives rather than records. */
	UWorld* World = GetWorld();
	Chaos::FPhysicsSolver* Solver = CadenceResolveSolver(World);
	if (bResimulatingFrame || Solver == nullptr || World->GetNetMode() != NM_Client || GetActiveFor(World) == nullptr)
	{
		return;
	}

	LLM_SCOPE_BYTAG(Cadence_Simulation);
	bInputDispatchCaptureOpen = true;
	InputDispatchPreDirtyBodies.Reset();
	ForEachBodyWithPendingForce(*Solver, [this](const Chaos::FGeometryParticle& Particle)
		{
			InputDispatchPreDirtyBodies.Add(&Particle);
		});
}

void UCadenceSubsystem::EndInputDispatchCapture(uint64 Frame)
{
	check(IsInGameThread());

	/** Engagement can change between a Begin and its End; an End with no Begin has nothing to close. */
	if (InputDispatchCaptureDepth == 0 || --InputDispatchCaptureDepth > 0 || !bInputDispatchCaptureOpen)
	{
		return;
	}
	bInputDispatchCaptureOpen = false;

	Chaos::FPhysicsSolver* Solver = CadenceResolveSolver(GetWorld());
	if (Solver == nullptr)
	{
		return;
	}

	LLM_SCOPE_BYTAG(Cadence_Simulation);
	if (ObservedInputFrames.IsEmpty())
	{
		ObservedInputFrames.SetNum(HistoryBudget.FrameRecords);
	}

	FCadenceObservedInputFrame& Slot = ObservedInputFrames[Frame % static_cast<uint64>(ObservedInputFrames.Num())];
	if (Slot.Frame != Frame)
	{
		Slot.Frame = Frame;
		Slot.Bodies.Reset();
	}

	ForEachBodyWithPendingForce(*Solver, [this, &Slot](const Chaos::FGeometryParticle& Particle)
		{
			if (InputDispatchPreDirtyBodies.Contains(&Particle))
			{
				return;
			}

			if (!Slot.Bodies.ContainsByPredicate([&Particle](const FCadenceObservedBody& Body) { return Body.Particle == &Particle; }))
			{
				Slot.Bodies.Add(FCadenceObservedBody{ Particle.UniqueIdx(), &Particle });
			}
		});
}

void UCadenceSubsystem::HandleRecorderBeginDispatch(const UCadencePlayerInput& PlayerInput, uint64 Frame)
{
	const APlayerController* PC = PlayerInput.GetOuterAPlayerController();
	if (PC != nullptr && PC->GetWorld() == GetWorld())
	{
		BeginInputDispatchCapture();
	}
}

void UCadenceSubsystem::HandleRecorderEndDispatch(const UCadencePlayerInput& PlayerInput, uint64 Frame)
{
	const APlayerController* PC = PlayerInput.GetOuterAPlayerController();
	if (PC != nullptr && PC->GetWorld() == GetWorld())
	{
		EndInputDispatchCapture(Frame);
	}
}

void UCadenceSubsystem::ForEachLiveObservedInputBody(Chaos::FPhysicsSolver* Solver, uint64 FirstFrame, uint64 LastFrame, TFunctionRef<void(IPhysicsProxyBase&)> Visit) const
{
	if (Solver == nullptr || ObservedInputFrames.IsEmpty())
	{
		return;
	}

	const uint64 NumSlots = static_cast<uint64>(ObservedInputFrames.Num());
	for (uint64 Frame = FirstFrame; Frame <= LastFrame; ++Frame)
	{
		const FCadenceObservedInputFrame& Slot = ObservedInputFrames[Frame % NumSlots];
		if (Slot.Frame != Frame)
		{
			continue;
		}

		for (const FCadenceObservedBody& Body : Slot.Bodies)
		{
			/** The solver still mapping the index to this same particle is what proves it alive; a destroyed body is never dereferenced. */
			if (!Body.UniqueIdx.IsValid() || Solver->UniqueIdxToGTParticle_External(Body.UniqueIdx) != Body.Particle)
			{
				continue;
			}

			IPhysicsProxyBase* Proxy = Body.Particle->GetProxy();
			if (Proxy != nullptr && !Proxy->GetMarkedDeleted())
			{
				Visit(*Proxy);
			}
		}
	}
}

void UCadenceSubsystem::DetachObservedInputBodiesFromForwardProducer(Chaos::FPhysicsSolver* Solver, uint64 FirstFrame, uint64 LastFrame)
{
	check(IsInGameThread());

	ForEachLiveObservedInputBody(Solver, FirstFrame, LastFrame, [Solver](IPhysicsProxyBase& Proxy)
		{
			if (Proxy.GetDirtyIdx() != INDEX_NONE)
			{
				Solver->RemoveDirtyProxy(&Proxy);
			}
		});
}

void UCadenceSubsystem::MarkObservedInputBodiesDirtyForMarshalling(Chaos::FPhysicsSolver* Solver, uint64 Frame)
{
	check(IsInGameThread());

	int32 NumMarked = 0;
	ForEachLiveObservedInputBody(Solver, Frame, Frame, [Solver, &NumMarked](IPhysicsProxyBase& Proxy)
		{
			Solver->AddDirtyProxy(&Proxy);
			++NumMarked;
		});

	if (NumMarked > 0 && GCadenceDebugLogPhysicsResim != 0)
	{
		UE_CADENCE_LOG(Log, "Resim step %llu: re-pushed %d body/bodies the forward pass's input gave a force", (unsigned long long)Frame, NumMarked);
	}
}

void UCadenceSubsystem::RefireReplayInput(const FCadenceActiveReplay& Replay)
{
	UE::Cadence::FCadencePerfScope RefireScope(&PerfCounters, UE::Cadence::EPerfPhase::InputRefire);
	const FCadenceGameThreadReplayContext& ReplayContext = *Replay.Context;
	UWorld* World = ReplayContext.World;
	const uint64 ReplayFrame = Replay.ReplayFrame;

	/** Re-fire the frame's input so the replay consumes what the forward pass did. */
	if (ReplayContext.bVariableFrame)
	{
		RefireRecordedInput(World, ReplayFrame, ReplayContext.ReplayObjects);

		/** Other players' input re-fires from the ring as forward did: with sub-step input over the replayed frame's span of step instants, else on the first replayed frame of each physics step; a held level decays with its age. */
		const FCadenceFrameMeta* Meta = ReplayContext.StateCache != nullptr ? ReplayContext.StateCache->FindFrameMeta(ReplayFrame) : nullptr;
		if (UCadenceInputSubsystem* RemoteInput = ReplayContext.InputBuffer; RemoteInput != nullptr && Meta != nullptr && Meta->ServerStamp != INDEX_NONE && ReplayFrame > 0)
		{
			const double StepSeconds = GetPhysicsStepSeconds(World);
			FCadenceStepSpan Span;
			bool bHasSpan = false;
			if (CadenceIsSubStepInputEnabled() && StepSeconds > 0.0)
			{
				Span.Start = static_cast<double>(Meta->ServerStamp) + Meta->CarrySeconds / StepSeconds;
				const FCadenceFrameMeta* NextMeta = ReplayContext.StateCache->FindFrameMeta(ReplayFrame + 1);
				Span.End = (NextMeta != nullptr && NextMeta->Frame == ReplayFrame + 1 && NextMeta->ServerStamp != INDEX_NONE)
					? static_cast<double>(NextMeta->ServerStamp) + NextMeta->CarrySeconds / StepSeconds
					: Span.Start + Meta->FrameDt / StepSeconds;
				bHasSpan = Span.End > Span.Start;

				/** The first replayed frame starts from server states older than the slot by the alignment gap; an edge in that gap is in the ring but not in the restored state, so it fires here. */
				if (bHasSpan && ReplayFrame == ReplayContext.FirstReplayFrame)
				{
					TArray<UObject*> AuthoritativeObjects;
					TArray<int64> Stamps;
					ReplayContext.StateCache->GetAuthoritativeObjectsAtFrame(ReplayFrame, AuthoritativeObjects, &Stamps);
					for (int32 Index = 0; Index < AuthoritativeObjects.Num() && Index < Stamps.Num(); ++Index)
					{
						if (Stamps[Index] == INDEX_NONE || !ReplayContext.ReplayObjects.Contains(AuthoritativeObjects[Index]))
						{
							continue;
						}
						int64 StampStep = 0;
						double StampFraction = 0.0;
						DecodeStamp(Stamps[Index], StampStep, StampFraction);
						const double StateInstant = static_cast<double>(StampStep) + StampFraction;
						if (StateInstant < Span.Start && Span.Start - StateInstant <= 1.0 && (Span.EdgesFrom < 0.0 || StateInstant < Span.EdgesFrom))
						{
							Span.EdgesFrom = StateInstant;
						}
					}
				}
			}
			const FCadenceFrameMeta* PreviousMeta = ReplayContext.StateCache->FindFrameMeta(ReplayFrame - 1);
			if (bHasSpan || PreviousMeta == nullptr || PreviousMeta->ServerStamp != Meta->ServerStamp)
			{
				for (const FCadenceReplayPlayer& ReplayPlayer : Replay.ReplayPlayers)
				{
					if (ReplayPlayer.Mode == ECadenceReplayInput::RemoteSinks)
					{
						RemoteInput->FireResimInputForPlayer(ReplayPlayer, ReplayFrame, ReplayContext.ReplayObjects, bHasSpan ? &Span : nullptr);
					}
				}
			}
		}
	}
	else if (UCadenceInputSubsystem* InputBuffer = ReplayContext.InputBuffer)
	{
		/** One entry per player, so no player's input fires twice in one frame. */
		for (const FCadenceReplayPlayer& ReplayPlayer : Replay.ReplayPlayers)
		{
			InputBuffer->FireResimInputForPlayer(ReplayPlayer, ReplayFrame, ReplayContext.ReplayObjects);
		}
	}
}

void UCadenceSubsystem::ReplayGameThreadFrame(const FCadenceGameThreadReplayContext& ReplayContext, uint64 ReplayFrame, TConstArrayView<FCadenceReplayPlayer> ReplayPlayers)
{
	/** TRACE scope shows resim depth as wall-clock in Insights (per replayed frame, not per resim): depth determines if hitch. */
	TRACE_CPUPROFILER_EVENT_SCOPE(Cadence_ReplayGameThreadFrame);
	UE::Cadence::FCadencePerfScope ReplayFrameScope(&PerfCounters, UE::Cadence::EPerfPhase::ReplayFrame);

	UWorld* World = ReplayContext.World;
	const uint64 HeadFrame = ReplayContext.LiveHeadFrame;

	/** A variable frame replays with the dt and clocks it recorded; a fixed one with the step. */
	const FCadenceFrameMeta* Meta = (ReplayContext.bVariableFrame && ReplayContext.StateCache != nullptr) ? ReplayContext.StateCache->FindFrameMeta(ReplayFrame) : nullptr;
	const bool bRecordedClock = Meta != nullptr && Meta->FrameDt > 0.0;
	const double FixedDeltaTime = bRecordedClock ? Meta->FrameDt : ReplayContext.FixedDeltaTime;

	/** Only place both resim paths replay frames: sole location to count without forgetting a path. */
	++DriverStats.GTReplayFrames;
	++DriverStats.TotalGTReplayFrames;

	CadenceFrameNumber = ReplayFrame;

	/** The frame's own stamp under the variable frame, what the driver reports while the frame replays: the live physics clock stays at the head through a game-thread replay. */
	int64 ReplayStamp = INDEX_NONE;
	if (ReplayContext.bVariableFrame)
	{
		const double StepSeconds = GetPhysicsStepSeconds(World);
		if (Meta != nullptr && Meta->ServerStamp > 0 && StepSeconds > 0.0)
		{
			ReplayStamp = EncodeStamp(Meta->ServerStamp, Meta->CarrySeconds / StepSeconds);
		}
	}
	TGuardValue<int64> ReplayedStampGuard(ReplayedFrameStamp, ReplayStamp);

	/** This frame again on the world's CVD game-thread track, numbered as its forward frame was: the slot's stamp under the variable frame, the server frame under fixed sub-ticks. */
	TOptional<UE::Cadence::VD::FScopedGameThreadFrame> GameThreadTrackFrame;
	if (UE::Cadence::VD::IsGameThreadTrackEnabled())
	{
		int64 TrackStamp = INDEX_NONE;
		if (ReplayContext.bVariableFrame)
		{
			TrackStamp = ReplayStamp;
		}
		else if (const uint64 TrackServerFrame = GetCadenceServerFrameNumber(World); TrackServerFrame > 0)
		{
			/**
			 * The live Cadence tick offset, not the one the frame was captured under: no slot records it. They differ only if the offset moved
			 * between the frame and its replay, which a replay within the rings rarely spans; a recorded offset per slot would make it exact.
			 */
			TrackStamp = EncodeStamp(static_cast<int64>(TrackServerFrame), 0.0);
		}
		GameThreadTrackFrame.Emplace(*World, TrackStamp, UE::Cadence::VD::EGameThreadFrameKind::Replay);
		if (FCadenceVDFrameInfo* TrackFrameInfo = UE::Cadence::VD::GetOpenFrameInfo(*World))
		{
			TrackFrameInfo->CadenceFrameNumber = CadenceFrameNumber;
		}
	}

	/** Guard scope ensures bResimulatingFrame cannot remain set if a resimulated tick throws or early-returns. */
	TGuardValue<bool> ResimulatingGuard(bResimulatingFrame, true);

	/** Restore world time for this frame so predicted ticks see correct time (not head frame's time); components cannot fix this themselves. */
	const double HeadTimeSeconds = World->TimeSeconds;
	const double HeadUnpausedTimeSeconds = World->UnpausedTimeSeconds;
	const double HeadRealTimeSeconds = World->RealTimeSeconds;
	const float HeadDeltaTimeSeconds = World->DeltaTimeSeconds;

	const double FramesBack = (HeadFrame > ReplayFrame) ? static_cast<double>(HeadFrame - ReplayFrame) : 0.0;
	const double RewoundBy = FramesBack * FixedDeltaTime;

	if (bRecordedClock)
	{
		World->TimeSeconds = Meta->TimeSeconds;
		World->UnpausedTimeSeconds = Meta->UnpausedTimeSeconds;
		World->RealTimeSeconds = Meta->RealTimeSeconds;
	}
	else
	{
		/** Game time advanced by the step each frame; real time by the undilated delta UWorld::Tick was handed. */
		World->TimeSeconds = HeadTimeSeconds - RewoundBy;
		World->UnpausedTimeSeconds = HeadUnpausedTimeSeconds - RewoundBy;
		World->RealTimeSeconds = HeadRealTimeSeconds - RewoundBy / (double)FrameWorldDilation;
	}
	World->DeltaTimeSeconds = static_cast<float>(FixedDeltaTime);

	/** The replayed frame's clock on its CVD frame info, and the slot the resim rewound to, numbered as the track numbers frames. */
	if (FCadenceVDFrameInfo* TrackFrameInfo = UE::Cadence::VD::GetOpenFrameInfo(*World))
	{
		TrackFrameInfo->FrameDt = World->DeltaTimeSeconds;
		TrackFrameInfo->HandlerDeltaSeconds = static_cast<float>(FixedDeltaTime);
		TrackFrameInfo->TimeSeconds = World->TimeSeconds;
		if (ReplayContext.bVariableFrame)
		{
			const double StepSeconds = GetPhysicsStepSeconds(World);
			const FCadenceFrameMeta* RewindMeta = ReplayContext.StateCache ? ReplayContext.StateCache->FindFrameMeta(ReplayContext.FirstReplayFrame) : nullptr;
			TrackFrameInfo->CarrySeconds = Meta != nullptr ? Meta->CarrySeconds : 0.0;
			TrackFrameInfo->StepSeconds = StepSeconds;
			if (RewindMeta != nullptr && RewindMeta->ServerStamp > 0 && StepSeconds > 0.0)
			{
				TrackFrameInfo->RewindSlotStamp = EncodeStamp(RewindMeta->ServerStamp, RewindMeta->CarrySeconds / StepSeconds);
			}
		}
		else
		{
			const uint64 TrackServerFrame = GetCadenceServerFrameNumber(World);
			const uint64 FramesSinceRewind = ReplayFrame - ReplayContext.FirstReplayFrame;
			TrackFrameInfo->StepSeconds = ReplayContext.FixedDeltaTime;
			if (TrackServerFrame > FramesSinceRewind)
			{
				TrackFrameInfo->RewindSlotStamp = EncodeStamp(static_cast<int64>(TrackServerFrame - FramesSinceRewind), 0.0);
			}
		}
	}

	FCadenceActiveReplay Replay;
	Replay.Context = &ReplayContext;
	Replay.ReplayFrame = ReplayFrame;
	Replay.ReplayPlayers = ReplayPlayers;

	/** Frame's simulation: same ordered registry walk as the forward pass (one implementation); the replay's input re-fires inside it. */
	{
		const UE::Cadence::VD::FScopedGameThreadStage ReplayPredictedStepStage(TEXT("ReplayPredictedStep"));
		ExecutePredictedStep(World, static_cast<float>(FixedDeltaTime), &Replay);
	}

	World->TimeSeconds = HeadTimeSeconds;
	World->UnpausedTimeSeconds = HeadUnpausedTimeSeconds;
	World->RealTimeSeconds = HeadRealTimeSeconds;
	World->DeltaTimeSeconds = HeadDeltaTimeSeconds;

	/** Overwrite predictions with the replay result, keeping history truthful for the next compare (only ReplayObjects scoped). The state leaving this frame is the next frame's slot. */
	if (ReplayContext.StateCache != nullptr)
	{
		const UE::Cadence::VD::FScopedGameThreadStage RecaptureStage(TEXT("Recapture"));
		ReplayContext.StateCache->RecaptureFrame(ReplayFrame + 1, ReplayContext.ReplayObjects, ReplayContext.LiveHeadFrame + 1);

		/** A later slot holding server state was restored at the server's instant, as the rewind slot was: same alignment. */
		if (ReplayContext.bVariableFrame && GAlignEveryAuthoritativeSlot != 0)
		{
			RunPartialPredictedStep(World, *ReplayContext.StateCache, ReplayFrame + 1, ReplayContext.ReplayObjects);
		}
		UE::Cadence::VD::TraceTrackedSourceParticles(*World, *ReplayContext.StateCache);
	}
}

namespace
{
	/**
	 * Opens the CVD game-thread frame of a partial step from RewindFrame when the track is traced. It is numbered with the instant the step
	 * starts from, the server's: the slot's authoritative stamp. INDEX_NONE when no server state landed in the slot (the partial step then
	 * does nothing). The frame stays open through the skip decision: after a skip its particles show the restored prediction pose, traced as
	 * it closes, while the correction the skip judged is in the frame info (UE::Cadence::VD::SetPartialStepOutcome).
	 */
	void OpenPartialStepTrackFrame(TOptional<UE::Cadence::VD::FScopedGameThreadFrame>& OutFrame, const UWorld& World, const UCadenceStateCacheSubsystem& StateCache, uint64 RewindFrame)
	{
		if (!UE::Cadence::VD::IsGameThreadTrackEnabled())
		{
			return;
		}

		const FCadenceFrameMeta* Meta = StateCache.FindFrameMeta(RewindFrame);
		const int64 TrackStamp = (Meta != nullptr && (Meta->AuthoritativeStamp >> UCadenceSubsystem::GetStampFractionBits()) > 0) ? Meta->AuthoritativeStamp : static_cast<int64>(INDEX_NONE);
		OutFrame.Emplace(World, TrackStamp, UE::Cadence::VD::EGameThreadFrameKind::PartialStep);

		/** The frame RunPartialPredictedStep runs as (the tail of the frame before the slot), set here so a step that returns early still carries it. */
		if (FCadenceVDFrameInfo* TrackFrameInfo = UE::Cadence::VD::GetOpenFrameInfo(World))
		{
			TrackFrameInfo->CadenceFrameNumber = (RewindFrame > 0) ? RewindFrame - 1 : 0;
		}
	}

	/**
	 * Reads, once the partial step has aligned them, the states the correction at RewindFrame compares for each of the Restored objects whose
	 * slot holds a server summary over a prediction: the client's prediction at the slot (FCadenceAuthoritativeSlot::PredictedSummary) into
	 * OutPredicted and the aligned current state into OutAligned, the pair AlignedStateMatchesPrediction judges. An object without a predicted
	 * summary is skipped. For the partial step's frame (UE::Cadence::VD::SetPartialStepOutcome); reads only while that frame is open and traced,
	 * so a resim the track does not record reads nothing.
	 */
	void ReadPartialStepCorrection(const TOptional<UE::Cadence::VD::FScopedGameThreadFrame>& PartialStepTrackFrame, const UWorld& World, const UCadenceStateCacheSubsystem& StateCache,
		uint64 RewindFrame, TConstArrayView<UObject*> Restored, TArray<FCadenceTrackedState>& OutPredicted, TArray<FCadenceTrackedState>& OutAligned)
	{
		if (!PartialStepTrackFrame.IsSet() || UE::Cadence::VD::GetOpenFrameInfo(World) == nullptr)
		{
			return;
		}

		for (UObject* Object : Restored)
		{
			FCadenceAuthoritativeSlot Slot;
			FCadenceBodyState Aligned;
			if (Object == nullptr || !StateCache.ReadAuthoritativeSlot(Object, RewindFrame, Slot) || !Slot.bSummaryAuthoritative || !Slot.PredictedSummary.IsSet()
				|| !StateCache.ReadCurrentState(Object, Aligned))
			{
				continue;
			}
			FCadenceTrackedState& Predicted = OutPredicted.AddDefaulted_GetRef();
			Predicted.Object = Object;
			Predicted.State = *Slot.PredictedSummary;
			FCadenceTrackedState& AlignedState = OutAligned.AddDefaulted_GetRef();
			AlignedState.Object = Object;
			AlignedState.State = Aligned;
		}
	}
}

void UCadenceSubsystem::DriveGameThreadResim(UWorld* World)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(Cadence_DriveGameThreadResim);

	check(IsInGameThread());

	/** Same guard as DrivePhysicsResim (called sequentially, not nested). */
	if (!ensureMsgf(!bInResimDrive, TEXT("Cadence game-thread resim driver re-entered while a resim was already in progress")))
	{
		return;
	}
	TGuardValue<bool> ResimDriveGuard(bInResimDrive, true);

	if (bGameThreadResimDrivenByPhysicsThisFrame)
	{
		bGameThreadResimDrivenByPhysicsThisFrame = false;

		/** Physics already replayed the GT interleaved with its steps; replaying again would double-apply, unless it re-queued divergences older than its start, which are served here rather than left to starve. */
		const bool bServeOwed = bGameThreadResimOwedAfterPhysics;
		bGameThreadResimOwedAfterPhysics = false;
		if (!bServeOwed)
		{
			return;
		}
	}
	bGameThreadResimOwedAfterPhysics = false;

	if (GCadenceGTResimEnable == 0 || World == nullptr)
	{
		/** Drain queue (don't let it accumulate for multi-second hitches when driver re-enabled). */
		if (World != nullptr)
		{
			if (UCadenceStateCacheSubsystem* StateCache = UCadenceStateCacheSubsystem::GetActiveFor(World))
			{
				StateCache->DiscardPendingGTResims();
			}
		}
		return;
	}
	/** Client only: only client runs ahead and mispredicts. */
	if (World->GetNetMode() != NM_Client)
	{
		return;
	}
	UCadenceStateCacheSubsystem* StateCache = UCadenceStateCacheSubsystem::GetActiveFor(World);
	if (StateCache == nullptr)
	{
		return;
	}

	/** Already aged out against the rings in RunFixedTicks, so every target here is restorable. */
	TArray<FCadenceGTResimTarget> Targets;
	StateCache->TakePendingGTResims(Targets);
	if (Targets.Num() == 0)
	{
		/** Absence of "GT resim DRIVEN" line is signal that no resim ran. */
		return;
	}

	const bool bLog = GCadenceGTResimDebugLog != 0;

	/** Rewind to earliest divergence, replay whole registered set (rewinding one object alone breaks interactions). */
	uint64 RewindFrame = TNumericLimits<uint64>::Max();
	for (const FCadenceGTResimTarget& Target : Targets)
	{
		if (Target.Object.IsValid() && Target.LocalFrame < RewindFrame)
		{
			RewindFrame = Target.LocalFrame;
		}
	}

	/** Every queued object died. */
	const uint64 LiveHeadFrame = CadenceFrameNumber;
	if (RewindFrame == TNumericLimits<uint64>::Max())
	{
		return;
	}

	/** Slot Head+1 is the live state after the head frame. A divergence past it cannot be applied yet, so it waits for the head. */
	const uint64 NextFrame = LiveHeadFrame + 1;
	if (RewindFrame > NextFrame)
	{
		StateCache->RequeuePendingGTResims(Targets);
		return;
	}

	const uint64 ResimStartCycles = UE::Cadence::Reports::IsEnabled() ? FPlatformTime::Cycles64() : 0;
	/** Set when the aligned server state matched the prediction, so the report says nothing replayed by choice. */
	bool bSkipped = false;
	/** Every tracked object's head pose before the rewind, so the report can say how far the resim moved each one. */
	TArray<FCadenceTrackedState> HeadStatesBefore;
	if (UE::Cadence::Reports::IsEnabled())
	{
		StateCache->ReadTrackedStates(HeadStatesBefore);
	}
	const int32 NumTargets = Targets.Num();

	/** The aligned error at the rewind slot, for the report: the largest distance between a target's server state and the prediction there; negative until measured. */
	double RewindErrorCm = -1.0;

	/** After rewind and alignment: whether every target's server state matches the prediction closely enough to skip; measures the aligned error for the report either way. */
	auto AlignedStateMatchesPrediction = [this, World, StateCache, &Targets, RewindFrame, bLog, &RewindErrorCm]() -> bool
	{
		double MaxPosErr = 0.0;
		double MaxRotErrDeg = 0.0;
		double MaxScaleErr = 0.0;
		const UObject* WorstObject = nullptr;
		bool bMeasured = false;
		bool bJudgeable = true;
		for (const FCadenceGTResimTarget& Target : Targets)
		{
			/** A divergence queued at a later slot, or for a corrected input, needs the replay: only a rewind slot every target diverged at on server state can be judged here. */
			if (Target.LocalFrame != RewindFrame || Target.bReplaysInput)
			{
				bJudgeable = false;
				continue;
			}
			UObject* Object = Target.Object.Get();
			FCadenceAuthoritativeSlot Slot;
			if (Object == nullptr || !StateCache->ReadAuthoritativeSlot(Object, RewindFrame, Slot))
			{
				bJudgeable = false;
				continue;
			}
			/** An assumed correction stands in for a server state nobody compared the prediction with: it is applied, never skipped. */
			if (Slot.bAssumed)
			{
				bJudgeable = false;
			}
			/** No server state at the rewind slot is an input misprediction: only a replay can tell what followed. */
			if ((!Slot.bSummaryAuthoritative && !Slot.bOpaqueAuthoritative) || (Slot.bOpaqueAuthoritative && !Slot.bOpaqueMatched))
			{
				bJudgeable = false;
			}
			FCadenceBodyState Aligned;
			if (!Slot.bSummaryAuthoritative)
			{
				continue;
			}
			if (!Slot.PredictedSummary.IsSet() || !StateCache->ReadCurrentState(Object, Aligned))
			{
				bJudgeable = false;
				continue;
			}
			const double PosErr = FVector::Dist(Aligned.X, Slot.PredictedSummary->X);
			const double RotErrDeg = FMath::RadiansToDegrees(Aligned.R.AngularDistance(Slot.PredictedSummary->R));
			bMeasured = true;
			if (PosErr >= MaxPosErr)
			{
				WorstObject = Object;
			}
			MaxPosErr = FMath::Max(MaxPosErr, PosErr);
			MaxRotErrDeg = FMath::Max(MaxRotErrDeg, RotErrDeg);
			if (EnumHasAnyFlags(Slot.ComparedFields, ECadenceStateFields::Scale))
			{
				MaxScaleErr = FMath::Max(MaxScaleErr, (Aligned.S - Slot.PredictedSummary->S).GetAbsMax());
			}
		}
		if (bMeasured)
		{
			RewindErrorCm = MaxPosErr;
		}
		const double WithinCm = GSkipResimWithinCm;
		if (EngagedFrameModel != ECadenceFrameModel::VariableFrame || WithinCm <= 0.0 || !bJudgeable)
		{
			return false;
		}
		const double WithinDeg = GSkipResimWithinDeg;
		const double WithinScale = GSkipResimWithinScale;
		if (MaxPosErr > WithinCm || MaxRotErrDeg > WithinDeg || MaxScaleErr > WithinScale)
		{
			UE_CLOGF(bLog, LogCadence, Log, "[gtresim] lf=%llu %ls aligned server state is %.3f cm / %.3f deg / %.3f scale from the prediction: replaying",
				(unsigned long long)RewindFrame, *GetNameSafe(WorstObject), MaxPosErr, MaxRotErrDeg, MaxScaleErr);
			return false;
		}
		return true;
	};
	/** Slot Head+1 is the live state, so restoring it applies the correction with nothing to replay. */
	if (RewindFrame == NextFrame)
	{
		ON_SCOPE_EXIT{ ReportResim(World, RewindFrame, LiveHeadFrame, 0, NumTargets, ResimStartCycles, StateCache, HeadStatesBefore, bSkipped, RewindErrorCm); };
		UE::Cadence::FCadencePerfScope HeadRestoreScope(&PerfCounters, UE::Cadence::EPerfPhase::HeadRestore);
		FCadenceReplayScope HeadScope(*World, StateCache);
		TArray<UObject*> Restored;
		TArray<UObject*> Skipped;
		StateCache->RewindAllToFrame(RewindFrame, Restored, Skipped, NextFrame);
		{
			/** The partial step's frame stays open through the skip decision, so it carries the outcome and the correction at the rewind slot. */
			TOptional<UE::Cadence::VD::FScopedGameThreadFrame> PartialStepTrackFrame;
			TArray<FCadenceTrackedState> PredictedAtSlot;
			TArray<FCadenceTrackedState> AlignedAtSlot;
			if (EngagedFrameModel == ECadenceFrameModel::VariableFrame)
			{
				OpenPartialStepTrackFrame(PartialStepTrackFrame, *World, *StateCache, RewindFrame);
				{
					const UE::Cadence::VD::FScopedGameThreadStage PartialStepStage(TEXT("PartialStep"));
					RunPartialPredictedStep(World, *StateCache, RewindFrame, Restored);
				}
				ReadPartialStepCorrection(PartialStepTrackFrame, *World, *StateCache, RewindFrame, Restored, PredictedAtSlot, AlignedAtSlot);
			}
			if (AlignedStateMatchesPrediction())
			{
				/** The server agrees with the prediction within tolerance: the prediction stays. */
				StateCache->RestorePredictedAtFrame(RewindFrame, Restored);
				bSkipped = true;
				++DriverStats.TotalSkippedGameThreadResims;
			}
			if (PartialStepTrackFrame.IsSet())
			{
				UE::Cadence::VD::SetPartialStepOutcome(*World, bSkipped, PredictedAtSlot, AlignedAtSlot);
			}
		}
		++DriverStats.TotalHeadGameThreadResims;
		StateCache->RefreshOverlaps(Restored);
		if (bLog)
		{
			UE_CADENCE_LOG(Log, "CadenceFrame=%llu GT resim at head: restored %d actor(s) from lf=%llu, nothing to replay, %d corrected, %d skipped",
				(unsigned long long)LiveHeadFrame, Restored.Num(), (unsigned long long)RewindFrame, Targets.Num(), Skipped.Num());
		}
		return;
	}

	/** Opened before the rewind, whose restores already call out into gameplay. */
	FCadenceReplayScope ReplayScope(*World, StateCache);

	/** The same replay the physics driver interleaves with its steps, with no step bracket; no physics rewind, so only input driving the rewound objects re-fires. */
	FCadenceGameThreadReplayContext ReplayContext;
	if (!BeginGameThreadReplay(World, RewindFrame, /*bPhysicsRewound*/ false, Targets, ReplayContext))
	{
		/** Empty set dropped (not re-queued): no ring holds this frame, so retrying cannot succeed. */
		++DriverStats.TotalAbortedGameThreadResims;
		UE_CADENCE_LOG(Warning, "CadenceFrame=%llu GT resim ABORTED at lf=%llu: the rewind restored 0 of %d tracked actor(s) (no cached state at that frame). %d correction(s) dropped.",
			(unsigned long long)LiveHeadFrame, (unsigned long long)RewindFrame, ReplayContext.NumSkipped, Targets.Num());
		return;
	}

	/** Suppress local input recording (scoped scope-exit ensures release on all exit paths). */
	SetInputRecordersResimulating(World, true);
	ON_SCOPE_EXIT{ SetInputRecordersResimulating(World, false); };

	{
		/** The partial step's frame stays open through the skip decision, so it carries the outcome and the correction at the rewind slot; it closes before the replay opens its own. */
		TOptional<UE::Cadence::VD::FScopedGameThreadFrame> PartialStepTrackFrame;
		TArray<FCadenceTrackedState> PredictedAtSlot;
		TArray<FCadenceTrackedState> AlignedAtSlot;

		/** The server's state sits before the slot's instant; the recorded frames assume the slot's. */
		if (ReplayContext.bVariableFrame)
		{
			OpenPartialStepTrackFrame(PartialStepTrackFrame, *World, *StateCache, RewindFrame);
			{
				const UE::Cadence::VD::FScopedGameThreadStage PartialStepStage(TEXT("PartialStep"));
				RunPartialPredictedStep(World, *StateCache, RewindFrame, ReplayContext.ReplayObjects);
			}
			ReadPartialStepCorrection(PartialStepTrackFrame, *World, *StateCache, RewindFrame, ReplayContext.ReplayObjects, PredictedAtSlot, AlignedAtSlot);
		}

		/** Aligned, the server state may agree with the prediction within tolerance: the head stands and nothing replays. */
		if (AlignedStateMatchesPrediction())
		{
			StateCache->RestorePredictedAtFrame(NextFrame, ReplayContext.ReplayObjects);
			bSkipped = true;
		}
		if (PartialStepTrackFrame.IsSet())
		{
			UE::Cadence::VD::SetPartialStepOutcome(*World, bSkipped, PredictedAtSlot, AlignedAtSlot);
		}
	}

	if (bSkipped)
	{
		++DriverStats.TotalSkippedGameThreadResims;
		CadenceFrameNumber = ReplayContext.LiveHeadFrame;
		EndGameThreadReplay(ReplayContext);
		ReportResim(World, RewindFrame, LiveHeadFrame, 0, NumTargets, ResimStartCycles, StateCache, HeadStatesBefore, bSkipped, RewindErrorCm);
		if (bLog)
		{
			UE_CADENCE_LOG(Log, "CadenceFrame=%llu GT resim SKIPPED: the server's state at lf=%llu, aligned, matches the prediction for %d target(s)",
				(unsigned long long)LiveHeadFrame, (unsigned long long)RewindFrame, Targets.Num());
		}
		return;
	}

	ReplayGameThreadToHead(ReplayContext, RewindFrame);
	EndGameThreadReplay(ReplayContext);
	ReportResim(World, RewindFrame, LiveHeadFrame, static_cast<int32>(NextFrame - RewindFrame), NumTargets, ResimStartCycles, StateCache, HeadStatesBefore, bSkipped, RewindErrorCm);

	++DriverStats.GameThreadResims;
	++DriverStats.TotalGameThreadResims;
	DriverStats.LastResimSpanFrames = (int32)(NextFrame - RewindFrame);
	DriverStats.MaxResimSpanFrames = FMath::Max(DriverStats.MaxResimSpanFrames, DriverStats.LastResimSpanFrames);
	DriverStats.SumResimSpanFrames += DriverStats.LastResimSpanFrames;

	if (bLog)
	{
		UE_CADENCE_LOG(Log, "CadenceFrame=%llu GT resim DRIVEN: rewound %d actor(s) to lf=%llu, replayed %llu..%llu (%llu frame(s)), %d corrected, %d skipped, input re-fired for %ls",
			(unsigned long long)LiveHeadFrame, ReplayContext.ReplayObjects.Num(), (unsigned long long)RewindFrame,
			(unsigned long long)RewindFrame, (unsigned long long)LiveHeadFrame,
			(unsigned long long)(NextFrame - RewindFrame), Targets.Num(), ReplayContext.NumSkipped,
			*DescribeReplayPlayers(ReplayContext.ReplayPlayers));
	}
}

void UCadenceSubsystem::HandleClientCircuitBreakerChanged(const UWorld* World)
{
	if (World == GetWorld())
	{
		bEngagementReevaluationPending = true;
	}
}

void UCadenceSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	LLM_SCOPE_BYTAG(Cadence_Simulation);
	Super::Initialize(Collection);

	ClientCircuitBreakerChangedHandle = verse::FPredictsContextDelegates::OnClientCircuitBreakerChanged.AddUObject(this, &UCadenceSubsystem::HandleClientCircuitBreakerChanged);

	/** Engagement must be settled before FIRST tick: components query IsRunning() from OnRegister during level load. */
	EnsureCadenceCVarHooks();
	AppliedEngagementGeneration = GCadenceEngagementGeneration;
	TryEngage();

	/** Install world tick driver: MUST be before FIRST tick and survive runtime cadence.Enable toggle (per-frame decision via WantsToDriveWorld; latched engagement changes land in its BeginWorldFrame). */
	if (UWorld* World = GetWorld())
	{
		WorldTickDriver = MakeUnique<FCadenceWorldTickDriver>();
		World->SetWorldTickDriver(WorldTickDriver.Get());
	}

	/** Every world's recorder fires these; the handlers keep only this world's. */
	RecorderBeginDispatchHandle = UCadencePlayerInput::OnBeginInputDispatch().AddUObject(this, &UCadenceSubsystem::HandleRecorderBeginDispatch);
	RecorderEndDispatchHandle = UCadencePlayerInput::OnEndInputDispatch().AddUObject(this, &UCadenceSubsystem::HandleRecorderEndDispatch);

	/** Records are keyed like the state cache slots, which under the variable frame is not the simulation frame the driver reports. */
	if (!UCadencePlayerInput::OnResolveFrameKey().IsBound())
	{
		UCadencePlayerInput::OnResolveFrameKey().BindStatic(&UCadenceSubsystem::ResolveRecorderFrameKey);
	}
}

void UCadenceSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	LLM_SCOPE_BYTAG(Cadence_Simulation);
	Super::OnWorldBeginPlay(InWorld);

	/** Install CVar hooks so runtime cadence.Enable 0 reaches Disengage (stops silent solver ownership). */
	EnsureCadenceCVarHooks();

	/** A client's wait for the server's config starts once it is in the game, not during map load. */
	if (InWorld.GetNetMode() == NM_Client)
	{
		ServerConfigWaitStartSeconds = FPlatformTime::Seconds();
	}

	/** THE engage point: validation and CVar overrides (once per world begin-play). */
	const bool bEngaged = TryEngage();

	/** Subscribe unconditionally (not behind engagement test): allows runtime cadence.Enable 0->1 to spawn managers. */
	if (InWorld.GetNetMode() != NM_Client)
	{
		SubscribeGameModeEvents();
	}

	if (bEngaged)
	{
		SweepExistingPlayerControllers();
	}
}

void UCadenceSubsystem::SweepExistingPlayerControllers()
{
	check(IsInGameThread());

	UWorld* World = GetWorld();
	if (World == nullptr || World->GetNetMode() == NM_Client)
	{
		return;
	}

	/** Not backstop: covers 4 cases including seamless travel (only thing recreating managers) and runtime cadence.Enable. Registers only with players present: a NetDriver restarted before they connect, as a forked server's is, must not take the world's one registration. */
	if (GCadenceEnable != 0 && World->GetPlayerControllerIterator())
	{
		TryRegisterServerNetAnalytics();
	}
	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		EnsureManagerForController(It->Get());
	}
}

void UCadenceSubsystem::Deinitialize()
{
	verse::FPredictsContextDelegates::OnClientCircuitBreakerChanged.Remove(ClientCircuitBreakerChangedHandle);
	ClientCircuitBreakerChangedHandle.Reset();

	/** Clear world BEFORE reset (UWorld holds raw ptr it doesn't own). */
	if (UWorld* World = GetWorld())
	{
		World->ClearWorldTickDriver(WorldTickDriver.Get());
	}
	WorldTickDriver.Reset();

	UCadencePlayerInput::OnBeginInputDispatch().Remove(RecorderBeginDispatchHandle);
	UCadencePlayerInput::OnEndInputDispatch().Remove(RecorderEndDispatchHandle);
	RecorderBeginDispatchHandle.Reset();
	RecorderEndDispatchHandle.Reset();
	ObservedInputFrames.Reset();
	InputDispatchPreDirtyBodies.Reset();
	InputDispatchCaptureDepth = 0;
	bInputDispatchCaptureOpen = false;

	UnsubscribeGameModeEvents();
	FoldServerNetAnalytics();
	SpawnedManagers.Reset();
	LocalPlayerManager.Reset();
	LocalManager.Reset();

	/** Clear tick offset (per-world: tearing one world down doesn't disturb another's). */
	CurrentTickOffset = 0;
	bTickOffsetAssigned = false;

	bServerConfigReceived = false;
	bServerRatePending = false;
	AnnouncedFixedDeltaTime = 0.0;

	/** Re-arm frame-model check for next world (solver gets same startup grace). */
	bFrameModelCheckArmed = false;
	FrameModelPreArmFrames = 0;
	bFrameModelEnsureFired = false;

	/** Hand solver back and restore CVar overrides, so teardown cannot leave the solver owned. */
	Disengage();

	/** Ticks still ordered here belong to features tearing down with the world; none may keep a prerequisite on a controller. */
	for (FCadenceInputOrderedTick& Ordered : InputOrderedTicks)
	{
		SyncInputOrdering(Ordered, TConstArrayView<APlayerController*>());
	}
	InputOrderedTicks.Reset();

	Super::Deinitialize();
}

void UCadenceSubsystem::SubscribeGameModeEvents()
{
	if (bSubscribedToGameModeEvents)
	{
		return;
	}

	PostLoginHandle = FGameModeEvents::OnGameModePostLoginEvent().AddUObject(this, &UCadenceSubsystem::OnGameModePostLogin);
	LogoutHandle = FGameModeEvents::OnGameModeLogoutEvent().AddUObject(this, &UCadenceSubsystem::OnGameModeLogout);
	bSubscribedToGameModeEvents = true;
}

void UCadenceSubsystem::UnsubscribeGameModeEvents()
{
	if (!bSubscribedToGameModeEvents)
	{
		return;
	}

	FGameModeEvents::OnGameModePostLoginEvent().Remove(PostLoginHandle);
	FGameModeEvents::OnGameModeLogoutEvent().Remove(LogoutHandle);
	PostLoginHandle.Reset();
	LogoutHandle.Reset();
	bSubscribedToGameModeEvents = false;
}

void UCadenceSubsystem::OnGameModePostLogin(AGameModeBase* GameMode, APlayerController* NewPlayer)
{
	/** FGameModeEvents are global; filter to our own world. */
	if (GameMode == nullptr || GameMode->GetWorld() != GetWorld())
	{
		return;
	}

	/** Logins follow the game's attach of the NetDriver's analytics; a refused physics config reports from here too, with cadence.Enable on and nothing engaged. */
	if (GCadenceEnable != 0)
	{
		TryRegisterServerNetAnalytics();
	}

	EnsureManagerForController(NewPlayer);
}

void UCadenceSubsystem::OnGameModeLogout(AGameModeBase* GameMode, AController* Exiting)
{
	if (GameMode == nullptr || GameMode->GetWorld() != GetWorld())
	{
		return;
	}

	APlayerController* PC = Cast<APlayerController>(Exiting);
	if (PC == nullptr)
	{
		return;
	}

	UNetConnection* Parent = ResolveParentConnection(PC);
	if (Parent == nullptr)
	{
		/** Null on remote disconnect (OnNetCleanup clears connection before Destroy); fall back to manager owner identity. */
		if (DestroyManagerOwnedBy(PC))
		{
			return;
		}

		/** No manager for this controller; the local player's manager persists for the session. */
		return;
	}

	/** Only tear down shared manager if parent connection has no other PlayerController left (split-screen child safe). */
	if (UWorld* World = GetWorld())
	{
		for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
		{
			APlayerController* Other = It->Get();
			if (Other != nullptr && Other != PC && ResolveParentConnection(Other) == Parent)
			{
				/** Connection still in use. */
				return;
			}
		}
	}

	if (TObjectPtr<ACadenceClientManager>* Found = SpawnedManagers.Find(Parent))
	{
		if (ACadenceClientManager* Manager = Found->Get())
		{
			if (GCadenceDebugLogClientManager != 0)
			{
				UE_CADENCE_LOG(Log, "Destroying ClientManager %ls for departing connection [%ls]", *Manager->GetName(), *CadenceWorldTag(GetWorld()));
			}
			Manager->Destroy();
		}
		SpawnedManagers.Remove(Parent);
	}
}

bool UCadenceSubsystem::DestroyManagerOwnedBy(const APlayerController* PC)
{
	check(IsInGameThread());

	if (PC == nullptr)
	{
		return false;
	}

	/** Keyed on ownership (survives OnNetCleanup nulling): child controller never owner, so child departing cannot destroy shared manager (same protection as connection-based path). */
	for (TMap<TObjectPtr<UNetConnection>, TObjectPtr<ACadenceClientManager>>::TIterator It = SpawnedManagers.CreateIterator(); It; ++It)
	{
		ACadenceClientManager* Manager = It->Value.Get();
		if (Manager == nullptr)
		{
			It.RemoveCurrent();
			continue;
		}

		if (Manager->GetOwner() == PC)
		{
			if (GCadenceDebugLogClientManager != 0)
			{
				UE_CADENCE_LOG(Log, "Destroying ClientManager %ls for departing connection, matched by owner %ls [%ls]",
					*Manager->GetName(), *GetNameSafe(PC), *CadenceWorldTag(GetWorld()));
			}
			/** Removed before Destroy: EndPlay reaches NotifyClientManagerEndPlay, which would remove this entry again under the live iterator. */
			It.RemoveCurrent();
			Manager->Destroy();
			return true;
		}
	}

	return false;
}

void UCadenceSubsystem::ReconcileSpawnedManagers()
{
	check(IsInGameThread());

	/** Backstop for event-driven teardown misses (timeout/travel/crash); stale entry pins dead connection and manager. */
	int32 NumDropped = 0;
	TArray<ACadenceClientManager*, TInlineAllocator<4>> ManagersToDestroy;
	for (TMap<TObjectPtr<UNetConnection>, TObjectPtr<ACadenceClientManager>>::TIterator It = SpawnedManagers.CreateIterator(); It; ++It)
	{
		const UNetConnection* Connection = It->Key.Get();
		const ACadenceClientManager* Manager = It->Value.Get();

		/** Closed connection signal: Driver cleared on close (catches dropouts without Logout). */
		const bool bConnectionDead = (Connection == nullptr) || (Connection->Driver == nullptr);
		const bool bManagerDead = (Manager == nullptr);

		if (bConnectionDead || bManagerDead)
		{
			if (ACadenceClientManager* LiveManager = It->Value.Get())
			{
				ManagersToDestroy.Add(LiveManager);
			}
			It.RemoveCurrent();
			++NumDropped;
		}
	}

	/** Destroyed after the loop: EndPlay reaches NotifyClientManagerEndPlay, which iterates and edits SpawnedManagers. */
	for (ACadenceClientManager* Manager : ManagersToDestroy)
	{
		Manager->Destroy();
	}

	if (NumDropped > 0 && GCadenceDebugLogClientManager != 0)
	{
		UE_CADENCE_LOG(Log, "Reconciled ClientManagers: dropped %d stale entry/entries [%ls]", NumDropped, *CadenceWorldTag(GetWorld()));
	}
}

void UCadenceSubsystem::EnsureManagerForController(APlayerController* PC)
{
	/** Reconcile on login/begin-play sweep (when map is about to be read, costs one pass). */
	ReconcileSpawnedManagers();

	UWorld* World = GetWorld();
	if (PC == nullptr || World == nullptr || World->GetNetMode() == NM_Client)
	{
		return;
	}
	if (!IsRunning(World))
	{
		return;
	}

	UNetConnection* Parent = ResolveParentConnection(PC);

	/** Dedup: one manager per parent connection (split-screen children share); one for local player on listen-server. */
	if (Parent != nullptr)
	{
		if (TObjectPtr<ACadenceClientManager>* Existing = SpawnedManagers.Find(Parent))
		{
			if (Existing->Get() != nullptr)
			{
				return;
			}
		}
	}
	else if (LocalPlayerManager.IsValid())
	{
		return;
	}

	LLM_SCOPE_BYTAG(Cadence_Simulation);
	/** SpawnActorDeferred so per-connection state in place before BeginPlay (SpawnActor dispatches BeginPlay immediately). */
	ACadenceClientManager* Manager = World->SpawnActorDeferred<ACadenceClientManager>(
		ResolveClientManagerClass(), FTransform::Identity, PC, /*Instigator*/ nullptr,
		ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	if (Manager == nullptr)
	{
		return;
	}

	/** SetOwningConnection drives IsNetRelevantFor; SetAutonomousProxy allows owning client Server RPC. */
	Manager->SetOwningConnection(Parent); /** Drives IsNetRelevantFor. */
	Manager->SetAutonomousProxy(true); /** The owning client's instance becomes AutonomousProxy so it can send the Server RPC. */

	/** BeginPlay runs once the manager is fully configured. */
	Manager->FinishSpawning(FTransform::Identity);

	if (Parent != nullptr)
	{
		SpawnedManagers.Add(Parent, Manager);
		PeakClientManagers = FMath::Max(PeakClientManagers, SpawnedManagers.Num());
	}
	else
	{
		LocalPlayerManager = Manager;
	}

	if (GCadenceDebugLogClientManager != 0)
	{
		UE_CADENCE_LOG(Log, "Spawned ClientManager %ls for PC %ls (%ls connection) [%ls]",
			*Manager->GetName(), *GetNameSafe(PC), Parent ? TEXT("remote") : TEXT("local"), *CadenceWorldTag(World));
	}
}

UNetConnection* UCadenceSubsystem::ResolveParentConnection(APlayerController* PC)
{
	if (PC == nullptr)
	{
		return nullptr;
	}

	UNetConnection* Connection = PC->GetNetConnection();
	if (UChildConnection* Child = Cast<UChildConnection>(Connection))
	{
		Connection = Child->GetParentConnection();
	}
	return Connection;
}

UClass* UCadenceSubsystem::ResolveClientManagerClass() const
{
	const FString Path = GCadenceClientManagerClass;
	if (!Path.IsEmpty())
	{
		if (UClass* Resolved = FSoftClassPath(Path).TryLoadClass<ACadenceClientManager>())
		{
			return Resolved;
		}
		UE_CADENCE_LOG(Warning, "cadence.ClientManagerClass '%ls' did not resolve to an ACadenceClientManager; using default.", *Path);
	}
	return ACadenceClientManager::StaticClass();
}

void UCadenceSubsystem::NotifyClientManagerBeginPlay(ACadenceClientManager* Manager)
{
	if (Manager == nullptr)
	{
		return;
	}

	/** A joining connection needs every subscription made before it. */
	if (Manager->HasAuthority())
	{
		if (UCadenceInputSubsystem* InputSubsystem = GetWorld() ? GetWorld()->GetSubsystem<UCadenceInputSubsystem>() : nullptr)
		{
			InputSubsystem->MarkServerInputSubscriptionsDirty();
		}
	}

	/** Server spawns managers; clients receive via replication and record as local manager. */
	if (!Manager->HasAuthority())
	{
		LocalManager = Manager;
		if (GCadenceDebugLogClientManager != 0)
		{
			UE_CADENCE_LOG(Log, "Client received ClientManager %ls [%ls]", *Manager->GetName(), *CadenceWorldTag(Manager->GetWorld()));
		}
	}
}

void UCadenceSubsystem::NotifyClientManagerEndPlay(ACadenceClientManager* Manager)
{
	if (LocalManager.Get() == Manager)
	{
		LocalManager.Reset();

		/** The server destroys the managers when it stops running Cadence; the config they carried goes with them. */
		UWorld* World = GetWorld();
		if (World != nullptr && World->GetNetMode() == NM_Client && bServerConfigReceived && !World->bIsTearingDown)
		{
			bServerConfigReceived = false;
			bServerRatePending = false;
			bEngagementReevaluationPending = true;
			ServerConfigWaitStartSeconds = FPlatformTime::Seconds();
			bLoggedAwaitingServerConfig = false;
			bLoggedServerConfigTimeout = false;

			/** The offset belonged to that manager's handshake; a new one must not be read as assigned before its own handshake. */
			SetClientTickOffset(0, false, 0.0);
			UE_CADENCE_LOG(Log, "The server's Cadence client manager went away; this client returns to the stock tick until the server announces its config again.");
		}
	}
	if (LocalPlayerManager.Get() == Manager)
	{
		LocalPlayerManager.Reset();
	}

	for (TMap<TObjectPtr<UNetConnection>, TObjectPtr<ACadenceClientManager>>::TIterator It(SpawnedManagers); It; ++It)
	{
		if (It->Value.Get() == Manager)
		{
			It.RemoveCurrent();
		}
	}
}

ACadenceClientManager* UCadenceSubsystem::FindManagerForConnection(const UNetConnection* Connection) const
{
	if (Connection == nullptr)
	{
		/** Listen-server local player: tracked separately from the per-connection map. */
		return LocalPlayerManager.Get();
	}

	/** Splitscreen child connections dedup to their parent, which is the SpawnedManagers key. */
	const UNetConnection* ParentConnection = Connection;
	if (const UChildConnection* Child = Cast<UChildConnection>(Connection))
	{
		ParentConnection = Child->Parent;
	}

	if (const TObjectPtr<ACadenceClientManager>* Found = SpawnedManagers.Find(const_cast<UNetConnection*>(ParentConnection)))
	{
		return *Found;
	}
	return nullptr;
}

ACadenceClientManager* UCadenceSubsystem::GetLocalClientManager() const
{
	return LocalManager.Get();
}

void UCadenceSubsystem::ServerFanOutProxyInput(int32 SourcePlayerId, const FCadenceNetInputBatch& Batch, const ACadenceClientManager* ExceptManager)
{
	check(IsInGameThread());
	if (Batch.Windows.IsEmpty())
	{
		return;
	}

	/** Windows oldest-first; the holdback withholds each window's newest N. Holdback covering whole window starves proxies (useful test case). */
	FCadenceNetInputBatch ToSend = Batch;
	const int32 Holdback = FMath::Max(GCadenceDebugFanOutHoldbackFrames, 0);
	if (Holdback > 0)
	{
		for (int32 Index = ToSend.Windows.Num() - 1; Index >= 0; --Index)
		{
			TArray<FCadenceNetInputEntry>& Entries = ToSend.Windows[Index].Entries;
			const int32 NumToSend = Entries.Num() - Holdback;
			if (NumToSend <= 0)
			{
				ToSend.Windows.RemoveAt(Index);
				continue;
			}
			Entries.SetNum(NumToSend);
		}
		if (ToSend.Windows.IsEmpty())
		{
			return;
		}
	}

	UCadenceInputSubsystem* InputSubsystem = GetWorld() ? GetWorld()->GetSubsystem<UCadenceInputSubsystem>() : nullptr;

	/** A subscription replicates as a property, later than this unreliable RPC; an observer resolves its ID only once the item has arrived, so a new item travels by reference for a grace period. */
	const double NotAddedAfterSeconds = (GetWorld() ? GetWorld()->GetRealTimeSeconds() : 0.0) - FMath::Max(GCadenceInputSubscriptionIdGraceSeconds, 0.0f);

	/** Each manager is owner-scoped so RPC reaches exact connection; subscription IDs are per connection. */
	for (const TPair<TObjectPtr<UNetConnection>, TObjectPtr<ACadenceClientManager>>& Pair : SpawnedManagers)
	{
		if (ACadenceClientManager* Manager = Pair.Value; Manager != nullptr && Manager != ExceptManager)
		{
			Manager->FillSubscriptionIds(ToSend, NotAddedAfterSeconds);
			Manager->ClientReceiveCadenceInput(SourcePlayerId, ToSend);
			if (InputSubsystem != nullptr)
			{
				InputSubsystem->RecordFanOutSent(ToSend);
			}
		}
	}
}

ACadenceClientManager* UCadenceSubsystem::FindManagerForPlayer(int32 PlayerId) const
{
	const AGameStateBase* GameState = GetWorld() ? GetWorld()->GetGameState() : nullptr;
	if (GameState == nullptr)
	{
		return nullptr;
	}
	/** The player's connection, through its state: a split-screen child resolves to its parent's manager. */
	const TObjectPtr<APlayerState>* Found = GameState->PlayerArray.FindByPredicate([PlayerId](const TObjectPtr<APlayerState>& PS) { return PS != nullptr && PS->GetPlayerId() == PlayerId; });
	const APlayerController* PC = (Found != nullptr && *Found != nullptr) ? (*Found)->GetPlayerController() : nullptr;
	return PC != nullptr ? FindManagerForConnection(PC->GetNetConnection()) : nullptr;
}

void UCadenceSubsystem::ServerSendOwnerInputEcho(int32 PlayerId, const FCadenceNetInputBatch& Batch)
{
	check(IsInGameThread());
	ACadenceClientManager* Manager = Batch.Windows.IsEmpty() ? nullptr : FindManagerForPlayer(PlayerId);
	if (Manager == nullptr)
	{
		return;
	}

	/** An action the connection never subscribed travels by reference, the owner has it since it raised the input; a new subscription travels by reference for the grace period, as in the fan-out, since its ID replicates later than this RPC. */
	FCadenceNetInputBatch ToSend = Batch;
	const double NotAddedAfterSeconds = (GetWorld() ? GetWorld()->GetRealTimeSeconds() : 0.0) - FMath::Max(GCadenceInputSubscriptionIdGraceSeconds, 0.0f);
	Manager->FillSubscriptionIds(ToSend, NotAddedAfterSeconds);
	Manager->ClientReceiveCadenceInput(PlayerId, ToSend);
	if (UCadenceInputSubsystem* InputSubsystem = GetWorld()->GetSubsystem<UCadenceInputSubsystem>())
	{
		InputSubsystem->RecordFanOutSent(ToSend);
	}
}

void UCadenceSubsystem::ServerAddInputSubscription(const UInputAction* Action, ETriggerEvent TriggerEventMask)
{
	check(IsInGameThread());
	for (const TPair<TObjectPtr<UNetConnection>, TObjectPtr<ACadenceClientManager>>& Pair : SpawnedManagers)
	{
		if (ACadenceClientManager* Manager = Pair.Value)
		{
			Manager->ServerAddInputSubscription(Action, TriggerEventMask);
		}
	}
}

void UCadenceSubsystem::ServerFanOutInputHeartbeat(TArray<FCadenceInputHeartbeat>& Heartbeats)
{
	check(IsInGameThread());

	/** The holdback withholds each window's newest frames, so the heartbeat claims only what the windows sent. */
	const uint32 Holdback = static_cast<uint32>(FMath::Max(GCadenceDebugFanOutHoldbackFrames, 0));
	for (int32 Index = Heartbeats.Num() - 1; Index >= 0; --Index)
	{
		if (Heartbeats[Index].ServerFrame < Holdback)
		{
			Heartbeats.RemoveAtSwap(Index);
			continue;
		}
		Heartbeats[Index].ServerFrame -= Holdback;
	}
	if (Heartbeats.IsEmpty())
	{
		return;
	}

	for (const TPair<TObjectPtr<UNetConnection>, TObjectPtr<ACadenceClientManager>>& Pair : SpawnedManagers)
	{
		if (ACadenceClientManager* Manager = Pair.Value)
		{
			Manager->ClientReceiveCadenceInputHeartbeat(Heartbeats);
		}
	}
}

void UCadenceSubsystem::EnsureCadenceCVarHooks()
{
	if (GCadenceCVarHooksInstalled)
	{
		return;
	}
	GCadenceCVarHooksInstalled = true;

	/** A change can come from a Blueprint or the console mid-sub-tick or mid-resim, so it only marks re-evaluation; every world applies it at the top of its next frame. */
	const auto OnCadenceCVarChanged = [](IConsoleVariable*)
	{
		++GCadenceEngagementGeneration;
	};

	CVarCadenceEnable->OnChangedDelegate().AddLambda(OnCadenceCVarChanged);
	CVarCadenceFixedDeltaTime->OnChangedDelegate().AddLambda(OnCadenceCVarChanged);
	CVarCadenceFrameModel->OnChangedDelegate().AddLambda(OnCadenceCVarChanged);
}

void UCadenceSubsystem::ApplyPendingEngagementChanges()
{
	check(IsInGameThread());

	UWorld* World = GetWorld();
	if (World == nullptr || World->bIsTearingDown)
	{
		return;
	}

	if (bEngagementReevaluationPending || AppliedEngagementGeneration != GCadenceEngagementGeneration)
	{
		bEngagementReevaluationPending = false;
		AppliedEngagementGeneration = GCadenceEngagementGeneration;

		/** TryEngage calls Disengage when disabled or config invalid (one call covers both directions). */
		TryEngage();
	}

	if (World->GetNetMode() == NM_Client && !bServerConfigReceived && !bLoggedServerConfigTimeout && ServerConfigWaitStartSeconds > 0.0
		&& GCadenceEnable != 0
		&& FPlatformTime::Seconds() - ServerConfigWaitStartSeconds > CadenceServerConfigTimeoutSeconds)
	{
		/** Log, not Warning: a server that vetoed this world's Cadence announces nothing, and the client cannot tell that from a server without Cadence. */
		bLoggedServerConfigTimeout = true;
		UE_CADENCE_LOG(Log, "cadence.Enable=1 on this client, but no Cadence config arrived from the server within %.0f s: the server is not running Cadence (it vetoed it, or runs a build without it). This client stays on the stock tick.",
			CadenceServerConfigTimeoutSeconds);
	}
}

double UCadenceSubsystem::GetDesiredFixedDeltaTime() const
{
	const UWorld* World = GetWorld();
	if (World != nullptr && World->GetNetMode() == NM_Client && bServerConfigReceived)
	{
		return ServerFixedDeltaTime;
	}
	return FMath::Max((double)GCadenceFixedDeltaTime, CadenceMinFixedDeltaTime);
}

void UCadenceSubsystem::SendServerConfig(ACadenceClientManager* Manager)
{
	check(IsInGameThread());

	if (Manager == nullptr || !bRunning)
	{
		return;
	}

	const double FixedDeltaTime = (EngagedFrameModel == ECadenceFrameModel::VariableFrame) ? VariableFrameAnnouncedStep
		: (FrameFixedDeltaTime > 0.0) ? FrameFixedDeltaTime : GetDesiredFixedDeltaTime();
	Manager->ClientCadenceConfig(UE::Cadence::ProtocolVersion, FixedDeltaTime, HistoryBudget.DepthSeconds, static_cast<int32>(CadenceFrameNumber));
}

void UCadenceSubsystem::BroadcastServerConfig()
{
	AnnouncedFixedDeltaTime = FrameFixedDeltaTime;
	for (const TPair<TObjectPtr<UNetConnection>, TObjectPtr<ACadenceClientManager>>& Pair : SpawnedManagers)
	{
		SendServerConfig(Pair.Value.Get());
	}
}

void UCadenceSubsystem::ReceiveServerConfig(int32 InProtocolVersion, double InFixedDeltaTime, double InHistoryDepthSeconds, int32 EffectiveServerFrame)
{
	check(IsInGameThread());

	if (InProtocolVersion != UE::Cadence::ProtocolVersion)
	{
		bServerConfigRefused = true;
		if (!bLoggedProtocolMismatch)
		{
			bLoggedProtocolMismatch = true;
			UE_CADENCE_LOG(Error, "The server runs Cadence protocol %d but this client supports protocol %d: running the stock tick. Server and client builds must match.",
				InProtocolVersion, UE::Cadence::ProtocolVersion);
		}

		if (bServerConfigReceived)
		{
			bServerConfigReceived = false;
			bServerRatePending = false;
			bEngagementReevaluationPending = true;
		}
		return;
	}

	/** The models differ in who steps the solver and who owns the tick offset, so a client never runs one against a server on the other. */
	const bool bServerVariableFrame = (InFixedDeltaTime == VariableFrameAnnouncedStep);
	const bool bClientVariableFrame = (GCadenceFrameModel != 0);
	if (bServerVariableFrame != bClientVariableFrame)
	{
		bServerConfigRefused = true;
		if (!bLoggedFrameModelMismatch)
		{
			bLoggedFrameModelMismatch = true;
			UE_CADENCE_LOG(Error, "The server runs Cadence's %ls frame model but this client is set to the %ls one: running the stock tick. Set the same cadence.FrameModel on both.",
				bServerVariableFrame ? TEXT("variable") : TEXT("fixed sub-tick"), bClientVariableFrame ? TEXT("variable") : TEXT("fixed sub-tick"));
		}

		if (bServerConfigReceived)
		{
			bServerConfigReceived = false;
			bServerRatePending = false;
			bEngagementReevaluationPending = true;
		}
		return;
	}

	/** The server's depth sizes this client's rings as it does the server's, so the stamps the server accepts always fit an observer's ring; a change while running latches the budget again. */
	const double DepthSeconds = (FMath::IsFinite(InHistoryDepthSeconds) && InHistoryDepthSeconds > 0.0) ? InHistoryDepthSeconds : 0.0;
	const bool bDepthChanged = DepthSeconds > 0.0 && DepthSeconds != ServerHistoryDepthSeconds && bServerConfigReceived && bRunning;
	ServerHistoryDepthSeconds = DepthSeconds;
	if (bDepthChanged)
	{
		RelatchHistoryBudget(HistoryBudget.StepSeconds);
	}

	if (bServerVariableFrame)
	{
		if (!bServerConfigReceived || !bRunning)
		{
			const bool bFirst = !bServerConfigReceived;
			bServerConfigReceived = true;
			ServerFixedDeltaTime = InFixedDeltaTime;
			bServerRatePending = false;
			bEngagementReevaluationPending = true;
			if (bFirst)
			{
				UE_CADENCE_LOG(Log, "Server Cadence config received (protocol %d, variable frame model); this client engages at the top of the next frame.", InProtocolVersion);
			}
		}
		return;
	}

	if (!FMath::IsFinite(InFixedDeltaTime) || InFixedDeltaTime < CadenceMinFixedDeltaTime)
	{
		UE_CADENCE_LOG(Error, "The server announced a Cadence fixed step of %.8f s, which this client cannot run; ignoring it.", InFixedDeltaTime);
		return;
	}

	if (!bServerConfigReceived || !bRunning)
	{
		const bool bFirst = !bServerConfigReceived;
		bServerConfigReceived = true;
		ServerFixedDeltaTime = InFixedDeltaTime;
		bServerRatePending = false;
		bEngagementReevaluationPending = true;
		if (bFirst)
		{
			UE_CADENCE_LOG(Log, "Server Cadence config received (protocol %d, fixed dt %.8f); this client engages at the top of the next frame.",
				InProtocolVersion, InFixedDeltaTime);
		}
		return;
	}

	if (InFixedDeltaTime != ServerFixedDeltaTime)
	{
		bServerRatePending = true;
		PendingServerFixedDeltaTime = InFixedDeltaTime;
		PendingServerRateFrame = EffectiveServerFrame;
		UE_CADENCE_LOG(Log, "Server Cadence fixed dt changes %.8f -> %.8f at server frame %d.", ServerFixedDeltaTime, InFixedDeltaTime, EffectiveServerFrame);
	}
	else if (bServerRatePending)
	{
		/** The server reverted before the pending change took effect, and it only re-announces when its own step changes. */
		bServerRatePending = false;
		UE_CADENCE_LOG(Log, "Server Cadence fixed dt reverted to %.8f before the pending change to %.8f took effect; cancelled.", ServerFixedDeltaTime, PendingServerFixedDeltaTime);
	}
}

void UCadenceSubsystem::ApplyScheduledServerRate()
{
	if (!bServerRatePending)
	{
		return;
	}

	/** Without an offset there is no server frame to wait for, so the change applies at once. */
	const TOptional<int32> Offset = UE::Cadence::GetTickOffset(GetWorld());
	const int64 ServerFrame = static_cast<int64>(CadenceFrameNumber) + static_cast<int64>(Offset.Get(0));
	if (Offset.IsSet() && ServerFrame < static_cast<int64>(PendingServerRateFrame))
	{
		return;
	}

	ServerFixedDeltaTime = PendingServerFixedDeltaTime;
	bServerRatePending = false;

	/** Validated again next frame, as a cadence.FixedDeltaTime change would be. */
	bEngagementReevaluationPending = true;
}

void UCadenceSubsystem::DestroyAllManagers()
{
	TArray<ACadenceClientManager*> Managers;
	for (const TPair<TObjectPtr<UNetConnection>, TObjectPtr<ACadenceClientManager>>& Pair : SpawnedManagers)
	{
		if (ACadenceClientManager* Manager = Pair.Value.Get())
		{
			Managers.AddUnique(Manager);
		}
	}
	if (ACadenceClientManager* LocalManagerToDestroy = LocalPlayerManager.Get())
	{
		Managers.AddUnique(LocalManagerToDestroy);
	}

	SpawnedManagers.Reset();
	LocalPlayerManager.Reset();
	AnnouncedFixedDeltaTime = 0.0;

	for (ACadenceClientManager* Manager : Managers)
	{
		Manager->Destroy();
	}
}

void UCadenceSubsystem::UpdateLocalInputReplicationClaims(UWorld* World, const UCadenceInputSubsystem* InputBuffer)
{
	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		APlayerController* PC = It->Get();
		if (PC != nullptr && PC->IsLocalController())
		{
			PC->SetInputReplicatedExternally(InputBuffer != nullptr && InputBuffer->SendsInputFor(PC));
		}
	}
}

void UCadenceSubsystem::ClearLocalInputReplicationClaims(UWorld* World)
{
	if (World == nullptr)
	{
		return;
	}

	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		APlayerController* PC = It->Get();
		if (PC != nullptr && PC->IsLocalController())
		{
			PC->SetInputReplicatedExternally(false);
		}
	}
}

void UCadenceSubsystem::ReleaseSolverOwnership()
{
	check(IsInGameThread());

	UWorld* World = GetWorld();
	FPhysScene* PhysScene = World ? World->GetPhysicsScene() : nullptr;
	Chaos::FPhysicsSolver* Solver = PhysScene ? PhysScene->GetSolver() : nullptr;
	if (Solver == nullptr)
	{
		/** No solver: drop cached declaration key so later solver is re-declared, not compared against dead ptr. */
		DeclaredFullResimObjects.Reset();
		DeclaredFullResimSolver = nullptr;
		return;
	}

	if (Solver->GetResimulationManager().IsDrivenBy(this))
	{
		Solver->GetResimulationManager().ReleaseDriver(this);
		UE_CADENCE_LOG(Log, "Physics resim ownership RELEASED by Cadence (stock PT resim restored)");
	}

	/** Retract declaration (bodies left declared FullResim is unrecoverable HardDesync). */
	ReleaseFullResimDeclaration(Solver);
}

void UCadenceSubsystem::ReleaseFullResimDeclaration(Chaos::FPhysicsSolver* Solver)
{
	check(IsInGameThread());

	if (Solver != nullptr && !DeclaredFullResimObjects.IsEmpty())
	{
		/** An empty view retracts the declaration. */
		Solver->GetResimulationManager().SetFullResimObjects_External(TConstArrayView<Chaos::FConstPhysicsObjectHandle>());
		UE_CADENCE_LOG(Log, "Retracted the FullResim body declaration (nothing is replaying the game thread for these bodies)");
	}
	DeclaredFullResimObjects.Reset();

	/** Clear solver key so later declaration is pushed, not compared equal against stale key. */
	DeclaredFullResimSolver = nullptr;
}

bool UCadenceSubsystem::IsGameThreadResimEnabled()
{
	return GCadenceGTResimEnable != 0;
}

bool UCadenceSubsystem::IsRunning(const UWorld* World)
{
	/** Resolves this world's subsystem rather than reading a process-wide flag: PIE engages and disengages each world on its own schedule. */
	const UCadenceSubsystem* Subsystem = World ? World->GetSubsystem<UCadenceSubsystem>() : nullptr;
	return Subsystem != nullptr && Subsystem->bRunning;
}

void UCadenceSubsystem::Disengage()
{
	/** Release solver ownership first while scene is resolvable (key part even if nothing else installed). */
	ReleaseSolverOwnership();

	if (!bRunning)
	{
		return;
	}

	UWorld* World = GetWorld();

	/** Before bRunning is cleared, so the scene still resolves while the world is intact. */
	ReleaseMovementHandler(World);
	ClearLocalInputReplicationClaims(World);

	/** Make the recorders drop this engagement's frames and record nothing until the next engagement. */
	if (World != nullptr)
	{
		for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
		{
			const APlayerController* PC = It->Get();
			if (UCadencePlayerInput* Recorder = PC ? Cast<UCadencePlayerInput>(PC->PlayerInput) : nullptr)
			{
				Recorder->SetRecordingActive(false);
			}
		}
	}

	/** The input ring's frame mapping belonged to this engagement's model; unbound, the input subsystem falls back to the tick offset. */
	if (UCadenceInputSubsystem* InputBuffer = World ? World->GetSubsystem<UCadenceInputSubsystem>() : nullptr)
	{
		InputBuffer->MapLocalToServerFrameHook.Unbind();
		InputBuffer->MapServerToLocalFrameHook.Unbind();
	}
	CurrentFrameServerStamp = INDEX_NONE;
	LastSimProxyInputStamp = INDEX_NONE;
	LastServerInputStep = INDEX_NONE;

	if (bRunning)
	{
		--GCadenceRunningWorlds;
	}
	UE::Cadence::VD::UnbindRecords(World);
	bRunning = false;
	RefreshInputTickOrdering();
	RestoreSolverStepMode(World);
	ValidityVerdict = ECadenceValidity::Disabled;

	/** Clients learn that the server stopped running Cadence from their managers going away. */
	if (World != nullptr && World->GetNetMode() != NM_Client && !World->bIsTearingDown)
	{
		DestroyAllManagers();
	}

	EngagementChanged.Broadcast(false);

	UE_CADENCE_LOG(Log, "Cadence disengaged: solver stepping handed back, solver ownership released.");
}

FCadenceEngagementVeto& UCadenceSubsystem::OnQueryEngagementVeto()
{
	static FCadenceEngagementVeto EngagementVeto;
	return EngagementVeto;
}

void UCadenceSubsystem::RequestEngagementReevaluation(const UWorld* World)
{
	if (UCadenceSubsystem* Subsystem = World ? World->GetSubsystem<UCadenceSubsystem>() : nullptr)
	{
		Subsystem->bEngagementReevaluationPending = true;
	}
}

bool UCadenceSubsystem::IsEngagementVetoed() const
{
	return bEngagementVetoed;
}

const FString& UCadenceSubsystem::GetEngagementVetoReason() const
{
	return EngagementVetoReason;
}

bool UCadenceSubsystem::TryEngage()
{
	LLM_SCOPE_BYTAG(Cadence_Simulation);
	const UWorld* World = GetWorld();
	const bool bClientWorld = World != nullptr && World->GetNetMode() == NM_Client;
	if (ShouldStopForPredictsCircuitBreaker(World))
	{
		Disengage();
		return false;
	}

	/**
	 * The veto is the server's: a client runs the server's config or none, and a vetoed server announces none, so a client world is never asked.
	 * It is asked ahead of cadence.Enable so that a binding hears every server world, whatever the cvar says. Once it vetoes, this world stays
	 * off for its life, whatever the query answers later.
	 */
	if (!bEngagementVetoed && World != nullptr && !bClientWorld && OnQueryEngagementVeto().IsBound())
	{
		FString Reason;
		if (OnQueryEngagementVeto().Execute(World, Reason))
		{
			bEngagementVetoed = true;
			EngagementVetoReason = MoveTemp(Reason);
			UE_CADENCE_LOG(Log, "Cadence stays off in this world: %ls", *EngagementVetoReason);
		}
	}
	if (bEngagementVetoed)
	{
		Disengage();
		return false;
	}

	if (GCadenceEnable == 0)
	{
		/** Otherwise a silent degradation: this client's input goes unstamped and its state uncorrected while the server simulates at fixed frames. */
		if (bClientWorld && bServerConfigReceived && !bLoggedClientDisabledMismatch)
		{
			bLoggedClientDisabledMismatch = true;
			UE_CADENCE_LOG(Error, "The server runs Cadence (protocol %d, fixed dt %.8f) but this client has cadence.Enable 0: running the stock tick, so this client's input is not frame-stamped and Cadence does not correct its state. Set cadence.Enable 1 on the client.",
				UE::Cadence::ProtocolVersion, ServerFixedDeltaTime);
		}

		Disengage();
		return false;
	}

	/** Stamp precision is latched as the first world in the process engages, before anything is stamped, and holds while any world runs, so every stamp in flight decodes with the bits it was encoded with. */
	if (!bRunning && GCadenceRunningWorlds == 0)
	{
		GCadenceStampFractionBits = FMath::Clamp(GStampFractionBits, 6, 12);
	}

	/** A client runs the server's config or none, so it stays stock until the server announces one it can run. */
	if (bClientWorld && !bServerConfigReceived)
	{
		if (!bLoggedAwaitingServerConfig)
		{
			bLoggedAwaitingServerConfig = true;
			UE_CADENCE_LOG(Log, "cadence.Enable=1 on this client: running the stock tick until the server's Cadence config arrives.");
		}

		Disengage();
		return false;
	}

	/** A model change is a full re-engage: the solver's step ownership and the client handshake differ between the two. */
	const ECadenceFrameModel DesiredFrameModel = (GCadenceFrameModel != 0) ? ECadenceFrameModel::VariableFrame : ECadenceFrameModel::FixedSubTick;
	if (bRunning && DesiredFrameModel != EngagedFrameModel)
	{
		UE_CADENCE_LOG(Log, "cadence.FrameModel changed while running; re-engaging with the %ls model.", DesiredFrameModel == ECadenceFrameModel::VariableFrame ? TEXT("variable frame") : TEXT("fixed sub-tick"));
		Disengage();
	}
	const bool bVariableFrame = (DesiredFrameModel == ECadenceFrameModel::VariableFrame);

	const double FixedDeltaTime = GetDesiredFixedDeltaTime();

	TArray<FString> Failures;
	if (!ValidateCadencePhysicsConfig(GetWorld(), FixedDeltaTime, bVariableFrame, Failures))
	{
		Disengage();

		/** Refuse to enable: run stock and explain why (logged once on transition). */
		if (ValidityVerdict != ECadenceValidity::Invalid)
		{
			ValidityVerdict = ECadenceValidity::Invalid;
			UE_CADENCE_LOG(Error, "cadence.Enable=1 but the physics config is invalid - REFUSING to enable (running stock). Fix:");
			for (const FString& Failure : Failures)
			{
				UE_CADENCE_LOG(Error, "  - %ls", *Failure);
			}
		}
		return false;
	}

	const bool bWasRunning = bRunning;
	if (!bWasRunning)
	{
		/** Every history is sized for the depth at the step and model this engage runs, latched until the next engage: the rings are allocated from it on their first write. */
		/** The solver's own async step where a solver exists already, the project's setting until then; the variable frame latches again when the clock it reads differs. */
		const Chaos::FPhysicsSolver* BudgetSolver = bVariableFrame ? CadenceResolveSolver(GetWorld()) : nullptr;
		const double SolverAsyncStep = (BudgetSolver != nullptr) ? static_cast<double>(BudgetSolver->GetAsyncDeltaTime()) : 0.0;
		const UPhysicsSettings* BudgetPhysicsSettings = UPhysicsSettings::Get();
		const double SettingsAsyncStep = BudgetPhysicsSettings ? static_cast<double>(BudgetPhysicsSettings->AsyncFixedTimeStepSize) : 0.0;
		const double BudgetStepSeconds = !bVariableFrame ? FixedDeltaTime : ((SolverAsyncStep > 0.0) ? SolverAsyncStep : SettingsAsyncStep);
		HistoryBudget = UE::Cadence::FCadenceHistoryBudget::Compute(BudgetStepSeconds, bVariableFrame, BudgetDepthSeconds());
		ObservedInputFrames.Reset();
		/** The counters and the rewind history belong to the engagement that starts. */
		PerfCounters.Reset();
		bRewindCaptureFresh = false;
	}

	/** The variable frame leaves the solver its own async fixed step; only the sub-tick model steps it. */
	if (!bVariableFrame)
	{
		ApplySolverStepMode(GetWorld());
	}
	EngagedFrameModel = DesiredFrameModel;

	/** Sweep on false->true transition: runtime cadence.Enable 1 creates managers for logged-in players (tested before flag set, sweep's IsRunning gates would refuse later). */
	bRunning = true;
	if (!bWasRunning)
	{
		++GCadenceRunningWorlds;
		bEverEngaged = true;
		/** The counters describe one engagement; the track's CVD solver id lives as long as the world. */
		if (World != nullptr)
		{
			UE::Cadence::VD::ResetStats(*World);
		}
		UE_CADENCE_LOG(Log, "Cadence history: %.2f s deep; %d frame records (%.2f s at %d fps), %d step records (%.2f s at %.1f Hz), %d remote input records, input lead %lld steps, %d state slots (%d per step, %.1f ms apart).",
			HistoryBudget.DepthSeconds, HistoryBudget.FrameRecords, UE::Cadence::FCadenceHistoryBudget::SecondsCovered(HistoryBudget.FrameRecords, 1.0 / static_cast<double>(HistoryBudget.MaxFrameRate)),
			HistoryBudget.MaxFrameRate, HistoryBudget.StepRecords, UE::Cadence::FCadenceHistoryBudget::SecondsCovered(HistoryBudget.StepRecords, HistoryBudget.StepSeconds), 1.0 / HistoryBudget.StepSeconds,
			HistoryBudget.RemoteInputRecords, static_cast<long long>(HistoryBudget.MaxInputFrameLead), HistoryBudget.StateSlots, HistoryBudget.CaptureFractionsPerStep, HistoryBudget.CaptureSpacingSeconds * 1000.0);
		WarnIfStateCapturesCapped();
		SweepExistingPlayerControllers();
	}

	/** Install replication AFTER bRunning is set: claim path resolves state cache via GetActiveFor (gated on running). */
	InstallMovementHandler(GetWorld());

	if (!bWasRunning)
	{
		EngagementChanged.Broadcast(true);
	}

	if (ValidityVerdict != ECadenceValidity::Valid)
	{
		ValidityVerdict = ECadenceValidity::Valid;
		if (bVariableFrame)
		{
			const UPhysicsSettings* PhysicsSettings = UPhysicsSettings::Get();
			UE_CADENCE_LOG(Log, "Cadence enabled: variable frame model, one World->Tick per frame over async fixed-step physics (%.5f), state and input stamped with the physics frame.",
				PhysicsSettings ? PhysicsSettings->AsyncFixedTimeStepSize : 0.f);
		}
		else
		{
			UE_CADENCE_LOG(Log, "Cadence enabled: driving the solver at a fixed dt of %.5f (%ls), single-threaded, no time accumulation.",
				FixedDeltaTime, bClientWorld ? TEXT("the server's") : TEXT("cadence.FixedDeltaTime"));
		}

		if (GCadenceDebugLogPhysicsStep != 0)
		{
			const UPhysicsSettings* PhysicsSettings = UPhysicsSettings::Get();
			const Chaos::FPhysicsSolver* Solver = CadenceResolveSolver(GetWorld());
			UE_CADENCE_LOG(Log, "  Config: bTickPhysicsAsync=%d AsyncFixedTimeStepSize=%.8f MaxPhysicsDeltaTime=%.5f | solver: ThreadingMode=%d (2 == SingleThread) IsUsingFixedDt=%d IsUsingAsyncResults=%d",
				PhysicsSettings ? (PhysicsSettings->bTickPhysicsAsync ? 1 : 0) : -1,
				PhysicsSettings ? PhysicsSettings->AsyncFixedTimeStepSize : 0.f,
				PhysicsSettings ? PhysicsSettings->MaxPhysicsDeltaTime : 0.f,
				Solver ? (int32)Solver->GetThreadingMode() : -1,
				Solver ? (Solver->IsUsingFixedDt() ? 1 : 0) : -1,
				Solver ? (Solver->IsUsingAsyncResults() ? 1 : 0) : -1);
		}
	}
	return true;
}

FCadenceAnalyticsSnapshot UCadenceSubsystem::GetAnalyticsSnapshot() const
{
	FCadenceAnalyticsSnapshot Snapshot;
	Snapshot.bEverEngaged = bEverEngaged;
	Snapshot.bServerConfigRefused = bServerConfigRefused;
	Snapshot.FrameModel = static_cast<uint8>(EngagedFrameModel);
	Snapshot.ValidityVerdict = static_cast<uint8>(ValidityVerdict);
	Snapshot.PeakClientManagers = PeakClientManagers;
	Snapshot.FixedDeltaTime = bEverEngaged ? GetDesiredFixedDeltaTime() : 0.0;
	Snapshot.NumClampedFrames = DriverStats.TotalClampedFrames;
	Snapshot.DiscardedSeconds = DriverStats.TotalDiscardedSeconds;
	Snapshot.PeakFullResimObjects = PeakDeclaredFullResimObjects;
	Snapshot.NumTickOffsetChanges = NumTickOffsetChanges;
	Snapshot.MaxTickOffsetChangeFrames = MaxTickOffsetChangeFrames;

	Snapshot.NumPhysicsResims = DriverStats.TotalPhysicsResims;
	Snapshot.NumGameThreadResims = DriverStats.TotalGameThreadResims;
	Snapshot.NumHeadGameThreadResims = DriverStats.TotalHeadGameThreadResims;
	Snapshot.NumSkippedGameThreadResims = DriverStats.TotalSkippedGameThreadResims;
	Snapshot.NumAbortedGameThreadResims = DriverStats.TotalAbortedGameThreadResims;
	Snapshot.NumReplayedFrames = DriverStats.TotalGTReplayFrames;
	Snapshot.MaxResimSpanFrames = DriverStats.MaxResimSpanFrames;
	Snapshot.SumResimSpanFrames = DriverStats.SumResimSpanFrames;

	const UWorld* World = GetWorld();
	if (const UCadenceStateCacheSubsystem* StateCache = World ? World->GetSubsystem<UCadenceStateCacheSubsystem>() : nullptr)
	{
		const FCadenceStateCacheCounters& Counters = StateCache->GetCounters();
		Snapshot.NumCompares = Counters.NumCompares;
		Snapshot.NumAboveThreshold = Counters.NumAboveThreshold;
		Snapshot.NumPositionCompares = Counters.NumPositionCompares;
		Snapshot.MaxPosErrCm = Counters.MaxPosErrCm;
		Snapshot.SumPosErrCm = Counters.SumPosErrCm;
		Snapshot.NumOpaqueCompares = Counters.NumOpaqueCompares;
		Snapshot.NumOpaqueMismatches = Counters.NumOpaqueMismatches;
		Snapshot.NumAgedOutCorrections = Counters.NumAgedOutCorrections;
		Snapshot.NumVisualSnaps = Counters.NumVisualSnaps;
	}
	return Snapshot;
}

void FCadenceAnalyticsSnapshot::Accumulate(const FCadenceAnalyticsSnapshot& Other)
{
	bEverEngaged |= Other.bEverEngaged;
	bServerConfigRefused |= Other.bServerConfigRefused;
	if (Other.bEverEngaged)
	{
		FrameModel = Other.FrameModel;
		FixedDeltaTime = Other.FixedDeltaTime;
	}
	ValidityVerdict = Other.ValidityVerdict;
	PeakClientManagers = FMath::Max(PeakClientManagers, Other.PeakClientManagers);
	NumClampedFrames += Other.NumClampedFrames;
	DiscardedSeconds += Other.DiscardedSeconds;
	PeakFullResimObjects = FMath::Max(PeakFullResimObjects, Other.PeakFullResimObjects);

	NumCompares += Other.NumCompares;
	NumAboveThreshold += Other.NumAboveThreshold;
	NumPositionCompares += Other.NumPositionCompares;
	MaxPosErrCm = FMath::Max(MaxPosErrCm, Other.MaxPosErrCm);
	SumPosErrCm += Other.SumPosErrCm;
	NumOpaqueCompares += Other.NumOpaqueCompares;
	NumOpaqueMismatches += Other.NumOpaqueMismatches;

	NumPhysicsResims += Other.NumPhysicsResims;
	NumGameThreadResims += Other.NumGameThreadResims;
	NumHeadGameThreadResims += Other.NumHeadGameThreadResims;
	NumSkippedGameThreadResims += Other.NumSkippedGameThreadResims;
	NumAbortedGameThreadResims += Other.NumAbortedGameThreadResims;
	NumAgedOutCorrections += Other.NumAgedOutCorrections;
	NumReplayedFrames += Other.NumReplayedFrames;
	MaxResimSpanFrames = FMath::Max(MaxResimSpanFrames, Other.MaxResimSpanFrames);
	SumResimSpanFrames += Other.SumResimSpanFrames;

	NumTickOffsetChanges += Other.NumTickOffsetChanges;
	MaxTickOffsetChangeFrames = FMath::Max(MaxTickOffsetChangeFrames, Other.MaxTickOffsetChangeFrames);
	NumVisualSnaps += Other.NumVisualSnaps;
}

void UCadenceSubsystem::TryRegisterServerNetAnalytics()
{
	if (bServerNetAnalyticsRegistered)
	{
		return;
	}

	const UWorld* World = GetWorld();
	const UNetDriver* NetDriver = World ? World->GetNetDriver() : nullptr;
	if (NetDriver == nullptr || !NetDriver->AnalyticsAggregator.IsValid() || !NetDriver->AnalyticsAggregator->IsAnalyticsDataEnabled("Cadence.ServerStats"))
	{
		return;
	}

	if (TNetAnalyticsDataPtr<FCadenceServerAnalyticsData> AnalyticsData = REGISTER_NET_ANALYTICS(NetDriver->AnalyticsAggregator, FCadenceServerAnalyticsData, "Cadence.ServerStats"); AnalyticsData.IsValid())
	{
		bServerNetAnalyticsRegistered = true;
		AnalyticsData->Subsystem = this;
		ServerNetAnalyticsData = AnalyticsData;
	}
}

void UCadenceSubsystem::FoldServerNetAnalytics()
{
	/** Expired in the common case: the NetDriver shut down, and sent, before the world was cleaned up. */
	if (TNetAnalyticsDataPtr<FCadenceServerAnalyticsData> AnalyticsData = ServerNetAnalyticsData.Pin())
	{
		AnalyticsData->Accumulated.Accumulate(GetAnalyticsSnapshot());
		if (AnalyticsData->Subsystem == this)
		{
			AnalyticsData->Subsystem.Reset();
		}
	}
	ServerNetAnalyticsData.Reset();
}

void UCadenceSubsystem::SetClientTickOffset(int32 InOffset, bool bInAssigned, double InAssignedTime)
{
	if (bInAssigned && bTickOffsetAssigned && InOffset != CurrentTickOffset)
	{
		++NumTickOffsetChanges;
		MaxTickOffsetChangeFrames = FMath::Max(MaxTickOffsetChangeFrames, FMath::Abs(InOffset - CurrentTickOffset));
	}

	/** These three members ARE the storage GetTickOffset reads (single write point). */
	CurrentTickOffset = InOffset;
	bTickOffsetAssigned = bInAssigned;
	TickOffsetLastAssignedTime = InAssignedTime;
}

bool FCadenceWorldTickDriver::WantsToDriveWorld(const UWorld* World) const
{
	return UCadenceSubsystem::GetActiveFor(World) != nullptr;
}

void FCadenceWorldTickDriver::BeginWorldFrame(UWorld* World)
{
	/** Not GetActiveFor: a disengaged world is the one that must get to re-evaluate. */
	if (UCadenceSubsystem* Cadence = World ? World->GetSubsystem<UCadenceSubsystem>() : nullptr)
	{
		Cadence->ApplyPendingEngagementChanges();
	}
}

FString FCadenceWorldTickDriver::GetDriverName() const
{
	return TEXT("Cadence");
}

TOptional<uint64> FCadenceWorldTickDriver::GetSimulationFrame(const UWorld* World) const
{
	if (const UCadenceSubsystem* Cadence = UCadenceSubsystem::GetActiveFor(World))
	{
		/** The variable frame's shared identity is the physics frame; one less, because the predicts payload stamps the frame after this one. */
		if (Cadence->GetFrameModel() == ECadenceFrameModel::VariableFrame)
		{
			/** A game-thread replay leaves the physics clock at the head: a replayed frame, or the alignment step, names its own stamp. */
			if (Cadence->GetReplayedFrameStamp() > 0)
			{
				return TOptional<uint64>(static_cast<uint64>(Cadence->GetReplayedFrameStamp()) - 1);
			}
			/** Sub-step input, server: the payload is gathered next frame, so the instant recorded after the step is the state's own. */
			const int64 PredictedStateStamp = Cadence->GetLastServerPredictedStateStamp();
			if (CadenceIsSubStepInputEnabled() && World != nullptr && World->GetNetMode() != NM_Client && PredictedStateStamp > 0)
			{
				UE_CLOGF(GCadenceGTResimDebugLog != 0, LogCadence, Log, "[server] predicts payload stamp %lld (physics clock now %llu)",
					(long long)PredictedStateStamp, (unsigned long long)Cadence->GetPhysicsStateFrame());
				return TOptional<uint64>(static_cast<uint64>(PredictedStateStamp) - 1);
			}
			const uint64 StateFrame = Cadence->GetPhysicsStateFrame();
			return (StateFrame > 0) ? TOptional<uint64>(StateFrame - 1) : TOptional<uint64>();
		}

		/** Same value the replay assigns, so a caller reading it from a replayed tick sees the frame being replayed rather than the head frame. */
		return Cadence->GetCadenceFrameNumber();
	}

	return TOptional<uint64>();
}

bool FCadenceWorldTickDriver::IsResimulatingFrame(const UWorld* World) const
{
	/** What the engine's has_dynamics guard asks: a physics write made now would be resimulated, so it stands down. */
	return UCadenceSubsystem::IsResimulatingFrame(World);
}

void FCadenceWorldTickDriver::TickWorld(UWorld* World, ELevelTick TickType, float DeltaSeconds)
{
	if (ShouldStopForPredictsCircuitBreaker(World))
	{
		if (UCadenceSubsystem* Cadence = World->GetSubsystem<UCadenceSubsystem>())
		{
			Cadence->Disengage();
		}
	}

	/** Null if Cadence off/validation refused; decision per frame (not lifetime) keeps driver install free. */
	if (UCadenceSubsystem* Cadence = UCadenceSubsystem::GetActiveFor(World))
	{
		if (Cadence->GetFrameModel() == ECadenceFrameModel::VariableFrame)
		{
			Cadence->RunVariableFrame(World, DeltaSeconds);
		}
		else
		{
			Cadence->RunFixedTicks(World, DeltaSeconds);
		}

		/** After every game-thread frame of the engine frame (forward, partial step and replay run inside the frame driver, under either model). */
		UE::Cadence::VD::EndEngineFrameRecords(*World);
		return;
	}

	World->Tick(TickType, DeltaSeconds);
}
