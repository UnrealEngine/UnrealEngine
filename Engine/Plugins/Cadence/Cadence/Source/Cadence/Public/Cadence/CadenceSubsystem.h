// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "CoreGlobals.h"
#include "CoreTypes.h"
#include "Delegates/Delegate.h"
#include "Delegates/IDelegateInstance.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/AssertionMacros.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Templates/UniquePtr.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectPtr.h"
#include "UObject/WeakObjectPtr.h"
#include "Subsystems/WorldSubsystem.h"
#include "Cadence/CadenceStateCacheSubsystem.h"
#include "Cadence/CadenceHistoryBudget.h"
#include "Cadence/CadenceInputSubsystem.h"
#include "CadencePerfCounters.h"
#include "Chaos/Declares.h"
#include "Chaos/GeometryParticlesfwd.h"
#include "Chaos/ParticleHandleFwd.h"
#include "Chaos/PhysicsObject.h"
#include "Engine/EngineBaseTypes.h"
#include "WorldTickDriver.h"
#include "CadenceSubsystem.generated.h"

class UCadenceSubsystem;
class UWorld;
class UNetConnection;
class AController;
class APawn;
class APlayerController;
class AGameModeBase;
class ACadenceClientManager;
class UCadenceStateCacheSubsystem;
class UCadenceInputSubsystem;
class UCadencePlayerInput;
class IPhysicsProxyBase;
struct FCadenceNetInputBatch;
struct FCadenceInputHeartbeat;
namespace Chaos { enum class EThreadingModeTemp : uint8; enum class EPhysicsSolverStepMode : uint8; }
namespace UE::Cadence::VD { struct FCadenceVDStats; }

/**
 * The predicted step of a replayed frame or a partial step: fired once per step after the input re-fire,
 * with the world marked in-tick at PrePhysics.
 * Whoever owns predicted work runs it from here, in its own order.
 * A forward frame has no step of its own, the engine tick is it.
 */
DECLARE_MULTICAST_DELEGATE_OneParam(FCadencePredictedStep, float /*DeltaTime*/);

/** A world's Cadence driver engaged (true) or disengaged (false). */
DECLARE_MULTICAST_DELEGATE_OneParam(FCadenceEngagementChanged, bool);

/**
 * The server's veto: true keeps Cadence off World for the rest of its life, OutReason saying why. Asked of every world GetNetMode() does not report as
 * a client, first from the subsystem's Initialize during UWorld::InitWorld (before the world's actors are initialized), then on every later attempt
 * until it answers true. A client is never asked: it runs the server's config or none.
 */
DECLARE_DELEGATE_RetVal_TwoParams(bool, FCadenceEngagementVeto, const UWorld* /*World*/, FString& /*OutReason*/);

/** How Cadence advances a world's game thread: fixed sub-ticks paired 1:1 with physics steps, or one variable-dt frame per engine frame over the solver's own async fixed step. */
enum class ECadenceFrameModel : uint8
{
	FixedSubTick = 0,
	VariableFrame = 1,
};


/**
 * One world's Cadence counters since the world was created, for an analytics event sent once per session (UCadenceSubsystem::GetAnalyticsSnapshot).
 * Counters are plain increments on paths that already compute the value; nothing here is sampled or gated.
 * The compare, resim and tick-offset counters describe the client: a server compares nothing.
 */
struct FCadenceAnalyticsSnapshot
{
	bool bEverEngaged = false;
	/** A client that refused the server's config (protocol or frame model mismatch) runs the stock tick with cadence.Enable on. */
	bool bServerConfigRefused = false;
	/** The engaged ECadenceFrameModel (0 FixedSubTick, 1 VariableFrame) and the physics-config verdict (0 Unknown, 1 Disabled, 2 Invalid, 3 Valid). */
	uint8 FrameModel = 0;
	uint8 ValidityVerdict = 0;

	/** Server: the most per-connection managers alive at once. */
	int32 PeakClientManagers = 0;

	/** The engaged fixed step in seconds (0 before an engagement); frames whose sub-tick backlog hit cadence.MaxSubsteps, and the simulated seconds they discarded. */
	double FixedDeltaTime = 0.0;
	uint64 NumClampedFrames = 0;
	double DiscardedSeconds = 0.0;
	/** The most bodies declared for full physics resim at once. */
	int32 PeakFullResimObjects = 0;

	/** Transform compares against received server state, and how many were past the mispredict thresholds; with cadence.VariableFrame.ResimAlways every compare resims, so NumAboveThreshold is the misprediction signal, not NumGameThreadResims. */
	uint64 NumCompares = 0;
	uint64 NumAboveThreshold = 0;
	/** Position error over the compares whose source declares position meaningful (mean = Sum / NumPositionCompares). */
	uint64 NumPositionCompares = 0;
	double MaxPosErrCm = 0.0;
	double SumPosErrCm = 0.0;

	/** Opaque-state compares (Verse <predicts> vars and other source-owned state) and their mismatches. */
	uint64 NumOpaqueCompares = 0;
	uint64 NumOpaqueMismatches = 0;

	/** Resims by driver: a physics resim replays game-thread frames between its physics steps, a game-thread resim replays them alone. */
	uint64 NumPhysicsResims = 0;
	uint64 NumGameThreadResims = 0;
	uint64 NumHeadGameThreadResims = 0;
	uint64 NumSkippedGameThreadResims = 0;
	uint64 NumAbortedGameThreadResims = 0;
	/** Corrections dropped because their frame left the state rings, one per target. */
	uint64 NumAgedOutCorrections = 0;
	uint64 NumReplayedFrames = 0;
	/** Frames rewound by a resim of either kind: the deepest, and the sum over NumPhysicsResims + NumGameThreadResims for the mean. */
	int32 MaxResimSpanFrames = 0;
	uint64 SumResimSpanFrames = 0;

	/** Changes of an assigned client tick offset published by ACadenceClientManager, and the largest change in frames. */
	uint64 NumTickOffsetChanges = 0;
	int32 MaxTickOffsetChangeFrames = 0;

	/** Render smoothing corrections too large to fade: a visible snap. */
	uint64 NumVisualSnaps = 0;

	/** Folds another world's snapshot into this one: flags OR, peaks and maxima max, counters sum, frame model and verdict from Other (the later world). */
	CADENCE_API void Accumulate(const FCadenceAnalyticsSnapshot& Other);
};

namespace UE::Cadence
{
	/** Cadence-owned per-world tick offset (LocalFrame + Offset == ServerFrame); 0 on the server, unset on a client until the handshake completes, which callers must not treat as 0; game thread only. */
	CADENCE_API TOptional<int32> GetTickOffset(const UWorld* World);
}

/** Per-world state subsystem for Cadence fixed-tick system; not ticked itself: FCadenceWorldTickDriver, installed on its world, runs the world through it. Owns accumulator, N fixed-dt ticks, per-world frame number, physics config validation, dilation, client managers, resim drivers. */
UCLASS(MinimalAPI)
class UCadenceSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	/** Active Cadence subsystem for World, or nullptr if disabled (cadence.Enable==0), World is null, or no subsystem; engine tick driver uses this to decide fixed-tick vs stock tick. Game thread only. */
	static CADENCE_API UCadenceSubsystem* GetActiveFor(const UWorld* World);

	/** Run N fixed-dt World->Tick calls to consume OuterDt of wall-clock time (N from accumulator); called once per outer frame in place of stock World->Tick. Game thread only. */
	CADENCE_API void RunFixedTicks(UWorld* World, float OuterDt);

	/** Variable frame: one stock World->Tick per engine frame with the predicted step after it; capture and resim are keyed by a per-frame counter whose slots carry the physics frame. Game thread only. */
	CADENCE_API void RunVariableFrame(UWorld* World, float OuterDt);

	/** Top of this world's frame (the tick driver's BeginWorldFrame, driven or not), never mid-sub-tick or mid-resim: re-evaluate engagement when a CVar hook or the server config asked for it, and time out a client still waiting for the server's config. Game thread only. */
	CADENCE_API void ApplyPendingEngagementChanges();

	/** The frame model this world engaged with (cadence.FrameModel latched at engage, so a change re-engages instead of switching mid-frame). */
	ECadenceFrameModel GetFrameModel() const
	{
		return EngagedFrameModel;
	}

	/** True when Cadence runs World with the variable frame model. */
	static CADENCE_API bool IsVariableFrame(const UWorld* World);

	/** Variable frame: the physics-frame identity of this world's current state, the steps dispatched so far rounded by the accumulator carry, plus the network physics tick offset on a client; 0 with no solver. */
	CADENCE_API uint64 GetPhysicsStateFrame() const;

	/** The frame a replicated state of Replicated written now is stamped with: the frame the next one starts from under fixed sub-ticks, the physics frame the state is at under the variable frame, inside the forward tick the one it ends on. */
	CADENCE_API int32 GetReplicatedStateFrame(const UObject* Replicated) const;

	/** Variable frame, inside the forward tick: the time the physics scene advances by this frame, the world delta under the world's and the scene's dilation as the scene holds it now; 0 outside the tick or with cadence.VariableFrame.StepWithPhysicsClock off. */
	CADENCE_API float GetForwardFrameDeltaSeconds() const;

	/** Variable frame: whether every authoritative state a client receives resimulates, not only one past the compare thresholds (cadence.VariableFrame.ResimAlways). */
	static CADENCE_API bool IsVariableFrameResimAlways();

	/** The async physics step in seconds, 0 without a fixed-step solver. */
	static CADENCE_API double GetPhysicsStepSeconds(const UWorld* World);

	/** A variable-frame stamp is the physics step over GetStampFractionBits() bits of fraction: one precision per process, latched as the first world engages and held while any runs, so a server and its clients must run the same cadence.VariableFrame.StampFractionBits. */
	static CADENCE_API int32 GetStampFractionBits();
	static CADENCE_API int64 EncodeStamp(int64 Step, double Fraction);
	static CADENCE_API void DecodeStamp(int64 Encoded, int64& OutStep, double& OutFraction);

	/** True while the partial step that aligns restored server state with its slot's instant runs; only the objects in GetPartialStepObjects may step. */
	bool IsPartialStepActive() const
	{
		return bPartialStepActive;
	}
	TConstArrayView<UObject*> GetPartialStepObjects() const
	{
		return PartialStepObjects;
	}

	/** Per-world simulation frame, 1:1 with the physics step: the frame being simulated inside a sub-tick or replayed inside a resim, else the last simulated frame (flat across render-only frames); use this, never GFrameCounter. */
	uint64 GetCadenceFrameNumber() const
	{
		return CadenceFrameNumber;
	}

	/** Cadence sim frame for World (or 0 if no subsystem); uses raw subsystem not GetActiveFor so frame is available even when Cadence not running. */
	static CADENCE_API uint64 GetCadenceFrameNumber(const UWorld* World);

	/** The frame a local input executed now is recorded under, which a resimulation of that frame replays: the Cadence frame while Cadence runs, else the world tick driver's simulation frame. */
	static CADENCE_API uint64 GetLocalInputFrameKey(const UWorld* World);

	/** Server sim frame for World (local+offset on client, local on server for comparison across machines); the offset is per world. */
	static CADENCE_API uint64 GetCadenceServerFrameNumber(const UWorld* World);

	/** Bounds on dilation; used by server-ack setter and cadence.Debug.ForceDilation override. */
	static constexpr float MinDilation = 0.05f;
	static constexpr float MaxDilation = 20.0f;

	/** Time-dilation multiplier (single source): scales accumulator wall-clock budget to modulate sub-tick COUNT, never per-step dt. */
	CADENCE_API void SetCurrentDilation(float InDilation);
	float GetCurrentDilation() const
	{
		return CurrentDilation;
	}

	/** Per-frame and cumulative driver measurements (reset at top of RunFixedTicks); published to CSV, on-screen, DumpState. */
	struct FCadenceDriverStats
	{
		/** Reset every outer frame. */
		int32 SubTicks = 0;
		double UnspentTime = 0.0;
		float Dilation = 1.0f;
		bool bClamped = false;
		/** Simulated seconds the MaxSubsteps clamp threw away this frame. The number that makes a clamp actionable. */
		double DiscardedSeconds = 0.0;
		int32 PhysicsResims = 0;
		int32 GameThreadResims = 0;
		int32 GTReplayFrames = 0;

		/** Kept across frames, like the totals below: frames replayed by the most recent resim of either kind; 0 until one runs. */
		int32 LastResimSpanFrames = 0;
		/** The deepest resim of either kind, and the sum over both totals. */
		int32 MaxResimSpanFrames = 0;
		uint64 SumResimSpanFrames = 0;
		uint64 TotalPhysicsResims = 0;
		uint64 TotalGameThreadResims = 0;
		uint64 TotalGTReplayFrames = 0;
		uint64 TotalClampedFrames = 0;
		double TotalDiscardedSeconds = 0.0;

		/**
		 * Game-thread resims whose earliest divergence was the live slot (head + 1): restored with nothing to replay, and not counted in
		 * TotalGameThreadResims. It moves under both frame models; only under the variable frame does such a restore also run a partial step.
		 */
		uint64 TotalHeadGameThreadResims = 0;

		/** Game-thread resims that replayed nothing: the aligned server state matched the prediction (skipped; a head restore that skips is in both this and TotalHeadGameThreadResims), or the rewind restored no object (aborted). Neither is in TotalGameThreadResims. */
		uint64 TotalSkippedGameThreadResims = 0;
		uint64 TotalAbortedGameThreadResims = 0;

		/** Rolling one-second window for resims/second RATE (average hides burst behavior); uses FPlatformTime not FApp (which resim rewrites every sub-tick). */
		double RateWindowStartTime = 0.0;
		uint64 RateWindowResims = 0;
		float ResimsPerSecond = 0.0f;
	};

	const FCadenceDriverStats& GetDriverStats() const
	{
		return DriverStats;
	}

	/** This world's counters for a once-per-session analytics event, merged from the driver and the state cache; allocates nothing. Game thread. */
	CADENCE_API FCadenceAnalyticsSnapshot GetAnalyticsSnapshot() const;

	/** Cycles and calls per phase of this world's Cadence frames (UE::Cadence::EPerfPhase); the frame's part restarts at the top of RunFixedTicks and RunVariableFrame. */
	const UE::Cadence::FCadencePerfCounters& GetPerfCounters() const
	{
		return PerfCounters;
	}
	UE::Cadence::FCadencePerfCounters& GetPerfCountersMutable()
	{
		return PerfCounters;
	}

	/** The ring capacities this world's histories run with, latched by the last engage (cadence.History.*); the defaults before one. */
	const UE::Cadence::FCadenceHistoryBudget& GetHistoryBudget() const
	{
		return HistoryBudget;
	}

	/** Bytes Cadence owns in this world by structure: the driver's, the state cache's, the input's, the local recorders' and what OnMemoryFootprint adds. */
	CADENCE_API void GetMemoryFootprint(UE::Cadence::FCadenceMemoryFootprint& OutFootprint) const;

	DECLARE_MULTICAST_DELEGATE_OneParam(FCadenceMemoryFootprintRequested, UE::Cadence::FCadenceMemoryFootprint&);
	/** Other modules add what they own for this world to GetMemoryFootprint here. */
	FCadenceMemoryFootprintRequested OnMemoryFootprint;

	/** Log engagement, frame numbers, tick offset, accumulator state, resim rate, clamp toll, FullResim declaration count, SpawnedManagers registry. */
	CADENCE_API void DumpState() const;

#if WITH_DEV_AUTOMATION_TESTS
	/** What this world's Chaos Visual Debugger game-thread track traced since Cadence last engaged here (UE::Cadence::VD). */
	CADENCE_API const UE::Cadence::VD::FCadenceVDStats& GetVisualDebuggerStatsForTest() const;
#endif

	/** Called by ACadenceClientManager::BeginPlay / EndPlay to (de)register with this subsystem. */
	CADENCE_API void NotifyClientManagerBeginPlay(ACadenceClientManager* Manager);
	CADENCE_API void NotifyClientManagerEndPlay(ACadenceClientManager* Manager);

	/** Server: per-connection ACadenceClientManager for Connection (splitscreen child resolves to parent), or null; pass null for listen-server local player. */
	CADENCE_API ACadenceClientManager* FindManagerForConnection(const UNetConnection* Connection) const;

	/** The manager of the connection PlayerId's player state leads to, a split-screen child resolving to its parent's; null without one. */
	CADENCE_API ACadenceClientManager* FindManagerForPlayer(int32 PlayerId) const;

	/** Client: the per-connection manager replicated to this client (the local player's manager), or null. */
	CADENCE_API ACadenceClientManager* GetLocalClientManager() const;

	/** Server: send this world's Cadence config (protocol version, fixed step, effective frame) to Manager's client. */
	CADENCE_API void SendServerConfig(ACadenceClientManager* Manager);

	/** Client: the server's Cadence config arrived; engagement is re-evaluated at the top of the next outer frame, and a rate change waits for EffectiveServerFrame. */
	CADENCE_API void ReceiveServerConfig(int32 InProtocolVersion, double InFixedDeltaTime, double InHistoryDepthSeconds, int32 EffectiveServerFrame);

	/** Is Cadence driver currently running? THE hot-path query (one cached bool, no CVar writes); engagement is TryEngage/Disengage, not this query. World parameter required. */
	static CADENCE_API bool IsRunning(const UWorld* World);

	/** Validate the physics config and engage if sound: solver step mode under the fixed sub-tick model, player sweep, movement handler; refuses and runs stock on an invalid config or before the server's config arrives; idempotent. */
	CADENCE_API bool TryEngage();

	/** Stop running: release solver ownership and step mode, the movement handler, the input claims and frame mapping, and destroy the managers; idempotent. */
	CADENCE_API void Disengage();

	/** Fired on every engage / disengage transition; a client engages only once the server's config arrives, usually after level objects registered, so anything that sets itself up for Cadence at registration must also listen here. */
	FCadenceEngagementChanged& OnEngagementChanged()
	{
		return EngagementChanged;
	}

	/** Fired when the history budget is latched again while running, as a fixed step change does; the rings sized from it start over at their next write. */
	FSimpleMulticastDelegate& OnHistoryBudgetChanged()
	{
		return HistoryBudgetChanged;
	}

	/**
	 * The game's veto (FCadenceEngagementVeto), asked by TryEngage ahead of cadence.Enable so a binding hears every server world; once it vetoes a
	 * world, that world stays off until it goes away and is not asked again. Client worlds are never asked. Game thread only.
	 */
	static CADENCE_API FCadenceEngagementVeto& OnQueryEngagementVeto();

	/** Re-evaluates World's engagement at the top of the next engine frame, so a changed veto answer is heard; no-op for a null world or one without the subsystem. */
	static CADENCE_API void RequestEngagementReevaluation(const UWorld* World);

	/** Did the veto keep Cadence off this world? */
	CADENCE_API bool IsEngagementVetoed() const;

	/** The reason the veto gave; empty while not vetoed. */
	CADENCE_API const FString& GetEngagementVetoReason() const;

	/** The forward frame's tick and the input that closes it are done, so state read for clients here is what the frame ended on; a replayed frame fires OnPredictedStep instead. */
	FSimpleMulticastDelegate& OnForwardFrameComplete()
	{
		return ForwardFrameComplete;
	}

	/** Is GAME-THREAD-native replay available to correct tracked non-physics objects? (The state cache asks before suppressing the stock path.) */
	static CADENCE_API bool IsGameThreadResimEnabled();

	/** Would game-thread half accept a joint resim replaying from FirstReplayFrame? (Physics cannot un-rewind, so physics pre-check must use same logic.) */
	bool CanReplayGameThread(UWorld* World, uint64 FirstReplayFrame) const;

	/** The subscribers of the predicted step FCadencePredictedStep describes. */
	FCadencePredictedStep& OnPredictedStep()
	{
		return PredictedStep;
	}

	/**
	 * Brackets forward predicted work that may apply forces from input: every body it gives a force is recorded
	 * as input-driven at the current frame, as the input dispatch's own are, so a correction detaches the forward write
	 * and re-marshals the replayed one.
	 * Nothing on a server, during a resim or without an engaged Cadence.
	 */
	struct FInputDispatchCaptureScope
	{
		CADENCE_API explicit FInputDispatchCaptureScope(const UWorld* World);
		CADENCE_API ~FInputDispatchCaptureScope();

	private:
		UCadenceSubsystem* Cadence = nullptr;
	};

	/** True while resimulating a frame (replaces ELevelTick visibility to specific ticks); pair with GetCadenceFrameNumber for the current resim frame. */
	static CADENCE_API bool IsResimulatingFrame(const UWorld* World);

	/** Order TickFunction after every local PlayerController's tick, where Enhanced Input dispatches, while Cadence runs; refreshed once per outer frame so local players joining or leaving are followed. */
	CADENCE_API void OrderAfterLocalInput(FTickFunction& TickFunction);

	/** Stop ordering TickFunction after local input and remove the prerequisites it was given; must be called before the tick function is destroyed. Safe for one never ordered. */
	CADENCE_API void RemoveInputOrdering(FTickFunction& TickFunction);

private:
	/** A tick ordered after local input, and the controllers it currently waits for. */
	struct FCadenceInputOrderedTick
	{
		FTickFunction* TickFunction = nullptr;
		TArray<TWeakObjectPtr<APlayerController>> Controllers;
	};

	/** Point every ordered tick's prerequisites at exactly this world's local controllers, or at none while Cadence is not running. */
	void RefreshInputTickOrdering();

	/** Add and remove Ordered's prerequisites so it waits for exactly LocalControllers. */
	static void SyncInputOrdering(FCadenceInputOrderedTick& Ordered, TConstArrayView<APlayerController*> LocalControllers);

	TArray<FCadenceInputOrderedTick> InputOrderedTicks;

	/** Install the world's replicated-movement handler (frame stamping and receive routing for tracked objects). */
	void InstallMovementHandler(UWorld* World);

	/** Clear the world's replicated-movement handler. */
	void ReleaseMovementHandler(UWorld* World);

	/** Declare to this world's solver that Cadence owns its stepping: cadence.FixedDeltaTime becomes the solver's fixed step, run inline, one sub-tick's delta at a time. */
	void ApplySolverStepMode(UWorld* World);

	/** Hand this world's solver its stepping back (no-op if never declared). */
	void RestoreSolverStepMode(UWorld* World);

	/** Settle who owns the fixed step this frame and return it: Cadence pushes cadence.FixedDeltaTime, but follows the solver if anything else moved it. */
	double ReconcileSolverFixedDeltaTime(Chaos::FPhysicsSolver* Solver);

	struct FCadenceActiveReplay;

	/**
	 * Run the predicted step of a replayed frame or a partial step outside the tick manager:
	 * re-fire Replay's input, none from a partial step, then broadcast OnPredictedStep.
	 */
	void ExecutePredictedStep(UWorld* World, float DeltaTime, const FCadenceActiveReplay* Replay);

	/** Variable frame: integrate those of MovedObjects restored to server state at RewindFrame from the server's instant to the slot's own, so the recorded frames continue from aligned time. */
	void RunPartialPredictedStep(UWorld* World, UCadenceStateCacheSubsystem& StateCache, uint64 RewindFrame, TConstArrayView<UObject*> MovedObjects);

	/** Variable frame: execute again the local recorders' delegates of ReplayFrame that fed the controller, its player state or a replayed object. */
	void RefireRecordedInput(UWorld* World, uint64 ReplayFrame, TConstArrayView<UObject*> ReplayObjects) const;

	/** The solver clock on the game thread: steps dispatched so far, the carry past the last one and the fixed step; false with no solver or no fixed step. */
	bool ReadPhysicsClock(const UWorld* World, int32& OutDispatchedSteps, double& OutCarrySeconds, double& OutStepSeconds) const;

	/** Variable frame, server: the stamp the clock reaches once the tick advances the scene by FrameDelta from the clock read at the frame start. */
	int64 PredictForwardFrameEndStamp(int32 DispatchedSteps, double CarrySeconds, double StepSeconds, double FrameDelta) const;

	/** Variable frame, server: the clock read at the start of the running forward tick, from which GetReplicatedStateFrame names the frame's end; no steps outside the tick. */
	int32 ForwardFrameStartSteps = 0;
	double ForwardFrameStartCarry = 0.0;
	double ForwardFrameStepSeconds = 0.0;

	/** The world delta of the running forward tick, which the forward step's delta derives from; 0 outside the tick. */
	float ForwardFrameOuterDt = 0.0f;

	/** The stock network physics tick offset: 0 on a server, the local controller's once stock netphys assigned it, unset before. */
	static TOptional<int32> GetNetworkPhysicsOffset(const UWorld* World);

	/** The frame the input recorders key their records by: the slot counter while Cadence runs, else the world's simulation frame. */
	static uint64 ResolveRecorderFrameKey(const UWorld* World);

	/** Variable frame: announced in place of a fixed step, so a client on the other model refuses instead of running a step the server does not. */
	static constexpr double VariableFrameAnnouncedStep = -1.0;

	/** Cadence input under the variable frame: the physics step this frame's input is stamped with (INDEX_NONE while unknown), the step other players' input last fired on, and the step the server last applied input for. */
	int64 CurrentFrameServerStamp = INDEX_NONE;
	int64 LastSimProxyInputStamp = INDEX_NONE;
	int64 LastServerInputStep = INDEX_NONE;

	/** Variable frame, client: a local frame to the physics step its input is stamped with, from the slot's meta or this frame's clock, and back; false under the fixed model, which keys by tick offset. */
	bool MapLocalFrameToServerInputFrame(uint64 LocalFrame, uint64& OutServerFrame) const;
	bool MapServerInputFrameToLocal(uint64 ServerFrame, uint64& OutLocalFrame) const;

	/** Sub-step input, client: the fraction of its physics step at which a local frame started, from the slot's meta or the clock. */
	bool MapLocalFrameToStepFraction(uint64 LocalFrame, float& OutFraction) const;
	double CurrentFrameCarrySeconds = 0.0;
	double CurrentFrameStepSeconds = 0.0;

	/** Sub-step input, server: the stamp the last predicted step left the state at; the next frame's <predicts> payload carries it. */
	int64 LastServerPredictedStateStamp = INDEX_NONE;

public:
	int64 GetLastServerPredictedStateStamp() const { return LastServerPredictedStateStamp; }
	int64 GetReplayedFrameStamp() const { return ReplayedFrameStamp; }

private:

	ECadenceFrameModel EngagedFrameModel = ECadenceFrameModel::FixedSubTick;
	bool bPartialStepActive = false;
	TArray<UObject*> PartialStepObjects;

	/** Whether this world's driver is engaged: what IsRunning reports, owned by TryEngage and Disengage. Per-world, because single-process PIE engages and disengages each world separately. */
	bool bRunning = false;

	/** This world's last config verdict: re-evaluated live, logged only when it changes. */
	enum class ECadenceValidity : uint8 { Unknown, Disabled, Invalid, Valid };
	ECadenceValidity ValidityVerdict = ECadenceValidity::Unknown;

	/** Engagement history for the analytics snapshot. */
	bool bEverEngaged = false;
	bool bServerConfigRefused = false;
	int32 PeakClientManagers = 0;
	int32 PeakDeclaredFullResimObjects = 0;
	uint64 NumTickOffsetChanges = 0;
	int32 MaxTickOffsetChangeFrames = 0;

	/**
	 * Server: this world's "Cadence.ServerStats" data holder, owned by the game NetDriver's net analytics aggregator. Registered once per world, at the first login or sweep with players present, so only the NetDriver players connected to reports;
	 * a later world of the same NetDriver finds the same holder, into which this world folded its snapshot at cleanup. The weak pointer's mode is the aggregator's.
	 */
	TWeakPtr<struct FCadenceServerAnalyticsData, ESPMode::ThreadSafe> ServerNetAnalyticsData;
	bool bServerNetAnalyticsRegistered = false;
	void TryRegisterServerNetAnalytics();
	void FoldServerNetAnalytics();

	/** When this world last warned that the sub-tick clamp discarded time (throttled to once a second). */
	double LastClampLogTime = 0.0;

	/** The threading mode this world's solver had before the declaration, and the declaration's only latch; per-world because single-process PIE runs a solver per world. */
	TOptional<Chaos::EThreadingModeTemp> SavedThreadingMode;

	/** The solver's own step mode and fixed step before Cadence took it over, put back on disengage. */
	Chaos::EPhysicsSolverStepMode SavedStepMode{};
	double SavedFixedDeltaTime = -1.0;

	/** The fixed step currently in force, and the cadence.FixedDeltaTime that produced it; the pair is what tells a CVar change apart from someone else moving the solver. */
	double AppliedFixedDeltaTime = 0.0;
	double RequestedFixedDeltaTime = 0.0;

	/** Non-physics movement-replication handler owned here; UWorld holds raw pointer and never destroys it. */
	TUniquePtr<class FCadenceReplicatedMovementHandler> ReplicatedMovementHandler;

	/** Tick driver for WHOLE life of gameplay world (not just while engaged): cadence.Enable is runtime toggle, installed driver falls through to stock when not driving. */
	TUniquePtr<class FCadenceWorldTickDriver> WorldTickDriver;

	/** Hand solver back to stock resim path and retract FullResim declaration (its own increment); cadence.Enable false->true at runtime requires release to avoid dead physics resim. */
	void ReleaseSolverOwnership();

	/** Retract FullResim body declaration (pushing empty set); skipping the call leaves the previous set standing. */
	void ReleaseFullResimDeclaration(Chaos::FPhysicsSolver* Solver);

	/** Install cadence.Enable / cadence.FixedDeltaTime change hooks (once per process); they only mark engagement for re-evaluation, which ApplyPendingEngagementChanges performs. */
	static void EnsureCadenceCVarHooks();

	/** The fixed step this world must run: the server's announced step on a client, cadence.FixedDeltaTime elsewhere. */
	double GetDesiredFixedDeltaTime() const;

	/** Client: adopt a scheduled server rate change once this client's server frame reaches its effective frame. */
	void ApplyScheduledServerRate();

	/** Server: send the config to every remote connection's manager (the fixed step changed). */
	void BroadcastServerConfig();

	/** Server: destroy every per-connection manager, so clients see the server stop running Cadence. */
	void DestroyAllManagers();

	/** Warn once per engage when the solver keeps more rewind history than the state and input rings can serve. */
	void WarnIfRewindHistoryExceedsRings(Chaos::FPhysicsSolver* Solver) const;

	/** One stock tick of a paused world: no sub-ticks, no input, no capture, no resim, no accumulation. */
	void RunPausedFrame(UWorld* World, float OuterDt);

	/** Mark each local controller's input as replicated by Cadence exactly when Cadence sends it. */
	void UpdateLocalInputReplicationClaims(UWorld* World, const UCadenceInputSubsystem* InputBuffer);

	/** Hand every local controller's input replication back to its own features. */
	void ClearLocalInputReplicationClaims(UWorld* World);

	FCadenceEngagementChanged EngagementChanged;
	FSimpleMulticastDelegate HistoryBudgetChanged;
	/** The subscribers OnForwardFrameComplete hands out. */
	FSimpleMulticastDelegate ForwardFrameComplete;

	/** Bumped by the CVar hooks; each world re-evaluates when its applied value falls behind. */
	uint32 AppliedEngagementGeneration = 0;

	/** Set when this world's engagement must be re-evaluated for a reason local to it (the server config, a veto request). */
	bool bEngagementReevaluationPending = false;

	/** Set once the veto keeps this world off, for the world's life, with the reason it gave. */
	bool bEngagementVetoed = false;
	FString EngagementVetoReason;

	FDelegateHandle BeginFrameHandle;

	/** Client: the server's config, and whether one has arrived; a client world engages only with it. */
	bool bServerConfigReceived = false;
	double ServerFixedDeltaTime = 0.0;
	bool bServerRatePending = false;
	double PendingServerFixedDeltaTime = 0.0;
	int32 PendingServerRateFrame = 0;
	/** Client: the seconds of history the server's budget covers, 0 until its config arrives; the budget takes it over the cvar. */
	double ServerHistoryDepthSeconds = 0.0;

	/** Client: when this world began waiting for the server's config, and which one-time messages were logged. */
	double ServerConfigWaitStartSeconds = 0.0;
	bool bLoggedAwaitingServerConfig = false;
	bool bLoggedServerConfigTimeout = false;
	bool bLoggedClientDisabledMismatch = false;
	bool bLoggedProtocolMismatch = false;
	bool bLoggedFrameModelMismatch = false;

	/** Server: the fixed step last announced to clients. */
	double AnnouncedFixedDeltaTime = 0.0;

	/** The fixed step and world time dilation this outer frame ran with; replay uses them rather than re-reading anything. */
	double FrameFixedDeltaTime = 0.0;
	float FrameWorldDilation = 1.0f;

	/** Variable frame: the dt the last forward frame ran with, the fallback for a slot with no record. */
	double LastVariableFrameDt = 0.0;

public:

	/** Server: fan player's authoritative input, every action's window in one batch, to every connection's ACadenceClientManager but ExceptManager via Client RPC, each named by that connection's subscription IDs. Game thread only; no-op with no managers. */
	CADENCE_API void ServerFanOutProxyInput(int32 SourcePlayerId, const FCadenceNetInputBatch& Batch, const ACadenceClientManager* ExceptManager = nullptr);

	/** Server: Batch, the input the server applied for PlayerId's own actions, to that player's connection alone as its echo. Game thread only; no-op without its manager. */
	CADENCE_API void ServerSendOwnerInputEcho(int32 PlayerId, const FCadenceNetInputBatch& Batch);

	/** Server: subscribe every connection to Action; entries are only ever added, so this is cheap to repeat every frame. */
	CADENCE_API void ServerAddInputSubscription(const UInputAction* Action, ETriggerEvent TriggerEventMask);

	/** Server: send every source's newest processed frame to every connection, held back like the windows (cadence.Debug.FanOutHoldbackFrames) so a delayed window is never declared idle; GT only. */
	CADENCE_API void ServerFanOutInputHeartbeat(TArray<FCadenceInputHeartbeat>& Heartbeats);

	/** Client: publish the per-connection tick offset computed by the local ACadenceClientManager. */
	CADENCE_API void SetClientTickOffset(int32 InOffset, bool bInAssigned, double InAssignedTime);
	int32 GetClientTickOffset() const
	{
		return CurrentTickOffset;
	}
	bool IsClientTickOffsetAssigned() const
	{
		return bTickOffsetAssigned;
	}

protected:
	//~ Begin USubsystem / UWorldSubsystem interface
	CADENCE_API virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;
	/** Engage here (not OnWorldBeginPlay): components ask IsRunning while REGISTERING during level load, before begin-play (subsystem init closes that window). */
	CADENCE_API virtual void Initialize(FSubsystemCollectionBase& Collection) override;

	CADENCE_API virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	CADENCE_API virtual void Deinitialize() override;
	//~ End interface

private:
	/** When cadence.PhysicsResim.DriveFromGameThread is set, take ownership of solver's CHAOS PHYSICS resimulation and drive it (one fixed step at a time) instead of stock PT resim; no-op when disabled, under the variable frame or no rigids solver. */
	void DrivePhysicsResim(UWorld* World);

	/** Sync physics resim ownership and the FullResim body declaration with the CVars, before the frame's dispatch; the variable frame only ever releases, the physics thread owns its resim. */
	void SyncPhysicsResimOwnership(UWorld* World, Chaos::FPhysicsSolver* Solver);

	/** Close out outer frame's measurements: latch per-frame values, advance resim rate window, emit CSV stats and on-screen line; called at end of RunFixedTicks after FApp restore. */
	void PublishDriverStats(UWorld* World, int32 NumSubticks);

	/** GAME-THREAD-NATIVE resim: rewind and replay tracked NON-physics objects entirely on game thread (sibling of DrivePhysicsResim, not part of it); skipped if physics interleaved it this frame. */
	void DriveGameThreadResim(UWorld* World);

	/** Everything per-frame game-thread replay needs, gathered once per resim by BeginGameThreadReplay; shared by both resim drivers. */
	struct FCadenceGameThreadReplayContext
	{
		UWorld* World = nullptr;
		UCadenceStateCacheSubsystem* StateCache = nullptr;
		TArray<UObject*> ReplayObjects;
		TArray<FCadenceReplayPlayer> ReplayPlayers;
		/** Queued divergences this resim consumed; their server states are already in the ring slots the replay reads. */
		int32 NumCorrections = 0;
		/** Tracked objects the rewind could not restore. */
		int32 NumSkipped = 0;
		/** This world's input buffer, resolved once per resim. Null when there is none (cadence.Input never engaged). */
		UCadenceInputSubsystem* InputBuffer = nullptr;
		double FixedDeltaTime = 0.0;
		uint64 LiveHeadFrame = 0;
		/** The frame the replay rewound to: the slot its first replayed frame starts from. */
		uint64 FirstReplayFrame = 0;
		/** Physics was rewound with the game thread, which widens who re-fires on the frames physics steps. */
		bool bPhysicsRewound = false;
		/** Frames replay with their recorded dt and clocks, and input re-fires from the local recorders. */
		bool bVariableFrame = false;
		/** Per-step body re-assert totals, summarised in one log line per resim. */
		int32 NumReassertedBodies = 0;
		int32 NumReassertedObjects = 0;
		int32 NumReassertSteps = 0;
	};

	/** Drain the queued game-thread divergences a physics resim from FirstReplayFrame can serve; older ones are re-queued and owed a game-thread resim this frame. */
	void TakeTargetsForPhysicsResim(UCadenceStateCacheSubsystem& StateCache, uint64 FirstReplayFrame, TArray<FCadenceGTResimTarget>& OutTargets);

	/** Rewind tracked objects to FirstReplayFrame, the slot that frame starts from, and gather who re-fires; false when nothing was restored and there is no input-only replay to run (Targets are the divergences this replay serves). */
	bool BeginGameThreadReplay(UWorld* World, uint64 FirstReplayFrame, bool bPhysicsRewound, TConstArrayView<FCadenceGTResimTarget> Targets, FCadenceGameThreadReplayContext& OutContext);

	/** Replay FirstFrame .. head with no physics step (empty when FirstFrame is past the head), then point CadenceFrameNumber back at the head. */
	void ReplayGameThreadToHead(const FCadenceGameThreadReplayContext& ReplayContext, uint64 FirstFrame);

	/** Close a game-thread replay at head: refresh the overlaps the restores and recaptures suppressed. */
	void EndGameThreadReplay(const FCadenceGameThreadReplayContext& ReplayContext);

	/** The replay a frame belongs to, which the input re-fire at the head of the predicted step needs. */
	struct FCadenceActiveReplay
	{
		const FCadenceGameThreadReplayContext* Context = nullptr;
		uint64 ReplayFrame = 0;
		TConstArrayView<FCadenceReplayPlayer> ReplayPlayers;
	};

	/** Replayed frame: re-fire the frame's input at the head of its PrePhysics slice, where the forward frame had it. */
	void RefireReplayInput(const FCadenceActiveReplay& Replay);

	/** Tell solver which bodies Cadence re-derives on game thread during replay (FullResim, not ResimAsFollower from object state); MUST call before body records history (once per outer frame, not at rewind time). */
	void DeclareGameThreadDrivenBodies(UWorld* World, Chaos::FPhysicsSolver* Solver);

	/** Release the bodies of ReplayObjects (as tracked sources name them) from the forward producer buffer's dirty set so replay can marshal them (call after game-thread rewind, before first replayed frame). */
	void DetachTrackedProxiesFromForwardProducer(Chaos::FPhysicsSolver* Solver, const UCadenceStateCacheSubsystem* StateCache, const TArray<UObject*>& ReplayObjects);

	/** Force every replayed source's current pose onto its bodies so the step overlay wins over recorded push data, adding to the context's re-assert totals (call each replayed frame, before EndStepMarshalling_External). */
	void MarkResimBodiesDirtyForMarshalling(FCadenceGameThreadReplayContext& ReplayContext);

	/** The players a resim re-fires, one entry each: drivers of ReplayObjects, owners of a rewound pawn, and every player when physics was rewound; empty when cadence.Input is off. */
	void GatherReplayPlayers(UWorld* World, UCadenceStateCacheSubsystem* StateCache, const TArray<UObject*>& ReplayObjects, bool bPhysicsRewound, TArray<FCadenceReplayPlayer>& OutPlayers) const;

	/** Whether the bodies an input dispatch dirties are worth noting: only the fixed tick's game-thread-driven physics resim, re-firing input into them, reads the observed frames. */
	bool WantsObservedInputBodies() const;
	/** Snapshot which bodies already carry a pending force before an input dispatch, so EndInputDispatchCapture sees only what the dispatch added. */
	void BeginInputDispatchCapture();

	/** Record every body the dispatch since BeginInputDispatchCapture gave a force or torque, as input-driven at Frame. */
	void EndInputDispatchCapture(uint64 Frame);

	void HandleClientCircuitBreakerChanged(const UWorld* World);
	void HandleRecorderBeginDispatch(const UCadencePlayerInput& PlayerInput, uint64 Frame);
	void HandleRecorderEndDispatch(const UCadencePlayerInput& PlayerInput, uint64 Frame);

	/** Release the bodies observed as input-driven in [FirstFrame, LastFrame] from the forward producer, as DetachTrackedProxiesFromForwardProducer does for tracked actors. */
	void DetachObservedInputBodiesFromForwardProducer(Chaos::FPhysicsSolver* Solver, uint64 FirstFrame, uint64 LastFrame);

	/** Put the bodies observed as input-driven at Frame in the replayed step's overlay, so their recorded forces never outlive a corrected input. */
	void MarkObservedInputBodiesDirtyForMarshalling(Chaos::FPhysicsSolver* Solver, uint64 Frame);

	/** Visit the proxy of every observed input-driven body in [FirstFrame, LastFrame] that still exists. */
	void ForEachLiveObservedInputBody(Chaos::FPhysicsSolver* Solver, uint64 FirstFrame, uint64 LastFrame, TFunctionRef<void(IPhysicsProxyBase&)> Visit) const;

	/** Replay ONE frame on game thread: point CadenceFrameNumber at it, re-fire buffered input, run the predicted step, re-capture corrected state; shared by standalone GT resim and physics-interleaved path. */
	void ReplayGameThreadFrame(const FCadenceGameThreadReplayContext& ReplayContext, uint64 ReplayFrame, TConstArrayView<FCadenceReplayPlayer> ReplayPlayers);

	/** Server, per sub-tick: push each tracked object's state to the connection its source names (an owner excluded from its replicated state), and every cadence.StateCache.EntityKeyframeFrames frames each tracked non-actor object's state to every client. */
	void ServerPushOwnerStates(UWorld* World, UCadenceStateCacheSubsystem* StateCache);

	/** Point every local player's CadenceInput recorder at this subsystem for frame numbers, bound record buffer to resim reach; called once per outer frame (input object created lazily). */
	void EnsureInputRecordersConfigured(UWorld* World);

	/** Bracket resim on every local CadenceInput recorder (Begin/EndResimulation); replay rewinds CadenceFrameNumber so recorders need to know not to discard buffer. */
	void SetInputRecordersResimulating(UWorld* World, bool bResimulating);

	void SubscribeGameModeEvents();
	void UnsubscribeGameModeEvents();
	void OnGameModePostLogin(AGameModeBase* GameMode, APlayerController* NewPlayer);
	void OnGameModeLogout(AGameModeBase* GameMode, AController* Exiting);
	/** Server: ensure a manager exists for the PC's parent connection (dedups split-screen / re-login). */
	void EnsureManagerForController(APlayerController* PC);
	/** Resolve a PC's parent UNetConnection (a UChildConnection dedups to its parent). Null for the local player. */
	static UNetConnection* ResolveParentConnection(APlayerController* PC);

	/** Destroy the manager OWNED by PC, returning whether one was found; the teardown that still works after OnNetCleanup nulled the PC's connection, when connection-keyed lookup finds nothing. */
	bool DestroyManagerOwnedBy(const APlayerController* PC);

	/** Drop SpawnedManagers entries whose connection or manager has died without a Logout. See its definition. */
	void ReconcileSpawnedManagers();

	/** Ensure a manager exists for every PlayerController already on this (non-client) world; run on begin-play AND the cadence.Enable false->true transition, since no PostLogin fires for an already-logged-in player. */
	void SweepExistingPlayerControllers();
	/** Resolve the manager class from cadence.ClientManagerClass, falling back to ACadenceClientManager. */
	UClass* ResolveClientManagerClass() const;

	/** Wall-clock time (seconds) accumulated but not yet consumed by a fixed sub-tick. */
	double UnspentTime = 0.0;

	/** Per-world simulation-frame counter: mirrored from the solver before the sub-ticks, incremented once per sub-tick after the first (every sub-tick with no solver), left at the last simulated frame after the loop. */
	uint64 CadenceFrameNumber = 0;

	/** The subscribers OnPredictedStep hands out. */
	FCadencePredictedStep PredictedStep;

	/** True for the duration of one resimulated frame; what IsResimulatingFrame reports. */
	bool bResimulatingFrame = false;

	/** Variable frame: the stamp of the frame a replay or the alignment step is running, what the driver reports as the simulation frame in place of the live physics clock; INDEX_NONE outside one. */
	int64 ReplayedFrameStamp = INDEX_NONE;

	/** Frame of the last cadence.Debug.ForceResimInterval resim. */
	uint64 DebugLastForcedResimFrame = 0;

	/** A body by the solver's own particle index; valid only while the solver still maps UniqueIdx to that same particle, so a destroyed body is never dereferenced. */
	struct FCadenceObservedBody
	{
		Chaos::FUniqueIdx UniqueIdx;
		const Chaos::FGeometryParticle* Particle = nullptr;
	};

	/** Bodies an input dispatch gave a force or torque on one frame. */
	struct FCadenceObservedInputFrame
	{
		uint64 Frame = TNumericLimits<uint64>::Max();
		TArray<FCadenceObservedBody> Bodies;
	};

	/** Ring indexed by frame, deep enough for any resim reach-back (same depth as the input ring). */
	TArray<FCadenceObservedInputFrame> ObservedInputFrames;

	/** Bodies that already carried a pending force when the open dispatch began. */
	TSet<const Chaos::FGeometryParticle*> InputDispatchPreDirtyBodies;
	bool bInputDispatchCaptureOpen = false;

	/** Begin/End calls may nest (a dispatch inside a predicted tick); only the outermost pair captures. */
	int32 InputDispatchCaptureDepth = 0;

	FDelegateHandle ClientCircuitBreakerChangedHandle;
	FDelegateHandle RecorderBeginDispatchHandle;
	FDelegateHandle RecorderEndDispatchHandle;

	/** Set by DrivePhysicsResim when it interleaved game-thread replay with physics steps; cleared by DriveGameThreadResim so replay happens exactly once per outer frame. */
	bool bGameThreadResimDrivenByPhysicsThisFrame = false;

	/** Set when that interleaved replay re-queued divergences older than its start, so DriveGameThreadResim still services them this frame instead of letting them starve. */
	bool bGameThreadResimOwedAfterPhysics = false;

	/** True while either resim driver is running (re-entrancy check); waiting on PT task pumps GT tasks while waiting. */
	bool bInResimDrive = false;

	/** Frame-model self-check state (armed on first frame solver advances, enforced from frame after); FrameModelPreArmFrames reported once when arming. */
	bool bFrameModelCheckArmed = false;
	int32 FrameModelPreArmFrames = 0;
	bool bFrameModelEnsureFired = false;

	/** What one sub-tick did to the counters the frame model pairs, plus the marshalling timestamp that separates "never dispatched" from "dispatched but not executed here". */
	struct FCadenceSubTickTrace
	{
		uint64 GFrame = 0;
		int32 SolverFrameAfterTick = 0;
		int32 ExternalTimestampAfterTick = 0;
	};

	/** Per-sub-tick trace, so a broken frame model names the sub-tick that lost its step; a member so the loop does not allocate. */
	TArray<FCadenceSubTickTrace> SubTickTraceScratch;

	/** Full-resim body set last pushed to solver, and the solver it was pushed to; compared to avoid redundant physics-thread dispatch. */
	TArray<Chaos::FConstPhysicsObjectHandle> DeclaredFullResimObjects;
	const Chaos::FPhysicsSolver* DeclaredFullResimSolver = nullptr;

	/** Time-dilation multiplier applied to accumulator's wall-clock budget; modulates sub-tick COUNT, never per-step dt; fed by server ack; stays 1.0 on server and until first ack. */
	float CurrentDilation = 1.0f;

	/** See FCadenceDriverStats. Written by RunFixedTicks and the resim drivers, read by CSV / on-screen / DumpState. */
	FCadenceDriverStats DriverStats;

	/** See GetPerfCounters: the sibling subsystems and the local recorders time their phases into it. */
	UE::Cadence::FCadencePerfCounters PerfCounters;

	/** See GetHistoryBudget; latched in TryEngage from the model and step it engages with, again by RelatchHistoryBudget when the fixed step changes while running. */
	UE::Cadence::FCadenceHistoryBudget HistoryBudget;
	/** Latches the budget for StepSeconds under the engaged model and tells the subsystems; the observed input frames start over with it. */
	void RelatchHistoryBudget(double StepSeconds);
	/** The depth the budget is computed for: the server's on a client, cadence.History.MaxResimDepthTime elsewhere. */
	double BudgetDepthSeconds() const;
	/** Warns when the fixed tick's state captures, one per step, stop at cadence.History.MaxStateCaptures short of the depth. */
	void WarnIfStateCapturesCapped() const;
	/** Whether Cadence turned the solver's rewind capture on, so a relatch may size it again. */
	bool bRewindCaptureEnabledByCadence = false;
	/** Whether that rewind history was started for the engagement and budget now running; false after an engage or a relatch until the next frame starts it over. */
	bool bRewindCaptureFresh = false;
	/** The network physics tick offset the previous variable frame ran with; a change shifts the held frame clocks. */
	TOptional<int32> LastFrameNetOffset;

	/** Server: one manager per parent UNetConnection. */
	UPROPERTY(Transient)
	TMap<TObjectPtr<UNetConnection>, TObjectPtr<ACadenceClientManager>> SpawnedManagers;

	/** Server: the local player's manager (listen server / standalone; null connection). */
	TWeakObjectPtr<ACadenceClientManager> LocalPlayerManager;

	/** Client: the manager replicated to this client. */
	TWeakObjectPtr<ACadenceClientManager> LocalManager;

	/** GameMode login/logout subscriptions (server only). */
	FDelegateHandle PostLoginHandle;
	FDelegateHandle LogoutHandle;
	bool bSubscribedToGameModeEvents = false;

	/** Client: per-connection offset published by the local ACadenceClientManager (0/unassigned on server). */
	int32 CurrentTickOffset = 0;
	bool bTickOffsetAssigned = false;
	double TickOffsetLastAssignedTime = 0.0;
};

/** IWorldTickDriver implementation: Cadence's fixed-tick loop; installed for every gameplay world (cadence.Enable is runtime toggle); owned by UCadenceSubsystem. */
class FCadenceWorldTickDriver : public IWorldTickDriver
{
public:
	CADENCE_API virtual void TickWorld(UWorld* World, ELevelTick TickType, float DeltaSeconds) override;
	CADENCE_API virtual bool WantsToDriveWorld(const UWorld* World) const override;
	CADENCE_API virtual FString GetDriverName() const override;

	/** Where latched engagement changes land for this world, running or idle: the engine asks it before every tick of the world, so a harness that ticks worlds through TickWorldForContext needs no engine frame delegate. */
	CADENCE_API virtual void BeginWorldFrame(UWorld* World) override;

	/** Unset unless Cadence is actually running this world, so a world it is installed-but-idle on still reports the engine frame. */
	CADENCE_API virtual TOptional<uint64> GetSimulationFrame(const UWorld* World) const override;

	CADENCE_API virtual bool IsResimulatingFrame(const UWorld* World) const override;
};
