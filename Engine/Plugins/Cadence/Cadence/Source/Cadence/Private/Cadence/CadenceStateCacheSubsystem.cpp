// Copyright Epic Games, Inc. All Rights Reserved.

#include "Cadence/CadenceStateCacheSubsystem.h"
#include "Cadence/CadenceReports.h"

#include "CadenceLog.h"
#include "CadenceMemory.h"
#include "Cadence/CadenceSubsystem.h"
#include "Cadence/CadenceInputSubsystem.h"
#include "Cadence/CadenceActorStateSource.h"
#include "GameFramework/Actor.h"
#include "Engine/NetConnection.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Math/UnrealMathUtility.h"
#include "Algo/Sort.h"
#include "DrawDebugHelpers.h"
#include "Misc/Optional.h"
#include "Misc/ScopeExit.h"
#include "Net/ReplicatedMovementHandler.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(CadenceStateCacheSubsystem)

namespace
{
	int32 GCadenceStateReplicationEnable = 1;
	/** Receive gate only; capture runs always to build cache independently. */
	FAutoConsoleVariableRef CVarCadenceStateReplicationEnable(
		TEXT("cadence.StateReplication.Enable"),
		GCadenceStateReplicationEnable,
		TEXT("Client: route received replicated state for Cadence-tracked objects into the Cadence state cache (compare +\n")
		TEXT("resim), suppressing the stock correction. 0 = fall through to the stock replicated-movement apply."),
		ECVF_Default);

	int32 GCadenceStateCacheTrackPredictedReads = 1;
	FAutoConsoleVariableRef CVarCadenceStateCacheTrackPredictedReads(
		TEXT("cadence.StateCache.TrackPredictedReads"),
		GCadenceStateCacheTrackPredictedReads,
		TEXT("Client: a predicted read of an object's state registers it for tracking, with what its state depends on (IReplicatedMovementHandler::TrackPredictedState).\n")
		TEXT("0 = only predicted writes register; a rewind then leaves what predicted code merely reads where it stands."),
		ECVF_Default);

	float GCadenceTransformWaitsForPayloadSteps = 2.0f;
	FAutoConsoleVariableRef CVarCadenceTransformWaitsForPayloadSteps(
		TEXT("cadence.VariableFrame.TransformWaitsForPayloadSteps"),
		GCadenceTransformWaitsForPayloadSteps,
		TEXT("Variable frame, client: a replicated transform of a predicted object whose newest state came along the <predicts> payload is left to the payload's copy of the same write,\n")
		TEXT("which follows within this many physics steps and lands with the vars it was written from, so one slot holds the whole state and the alignment step integrates it once.\n")
		TEXT("A transform further ahead of the newest payload lands on its own. Default 2; 0 lands every replicated transform at once."),
		ECVF_Default);

	int32 GCadenceStateCacheRestoreDependentTransforms = 1;
	FAutoConsoleVariableRef CVarCadenceStateCacheRestoreDependentTransforms(
		TEXT("cadence.StateCache.RestoreDependentTransforms"),
		GCadenceStateCacheRestoreDependentTransforms,
		TEXT("Client: a replay hands each source the dependent transform its captures recorded, what the source's state was relative to in that frame (ICadenceStateSource::RestoreDependentTransform_GameThread).\n")
		TEXT("0 = the captures still record it and a replay hands nothing back, so every frame is read against the dependent in place."),
		ECVF_Default);

	int32 GCadenceStateCacheDebugLog = 0;
	FAutoConsoleVariableRef CVarCadenceStateCacheDebugLog(
		TEXT("cadence.StateCache.Debug.Log"),
		GCadenceStateCacheDebugLog,
		TEXT("When non-zero, logs the Cadence state cache: per-frame capture counts and each detected mispredict\n")
		TEXT("(server frame, local frame, per-axis error vs threshold)."),
		ECVF_Default);

	int32 GCadenceStateForceMispredict = 0;
	FAutoConsoleVariableRef CVarCadenceStateForceMispredict(
		TEXT("cadence.StateCache.Debug.ForceMispredict"),
		GCadenceStateForceMispredict,
		TEXT("Client dev override: treat every received authoritative state for a tracked actor as a mispredict, so the\n")
		TEXT("GT compare -> resim-request -> Cadence-driven resim path is exercised deterministically."),
		ECVF_Cheat);

	int32 GCadenceStateMispredictTimeoutEnable = 1;
	FAutoConsoleVariableRef CVarCadenceStateMispredictTimeoutEnable(
		TEXT("cadence.StateCache.MispredictTimeout.Enable"),
		GCadenceStateMispredictTimeoutEnable,
		TEXT("Client: the misprediction timeout. A tracked source's predicted state left the last state the server sent, and no new state arrived for it although the server is known to have run past that point\n")
		TEXT("(other sources' states, or the frames it reports run) and the source's own delivery time has passed: the server never made that change (transforms and <predicts> vars replicate only on change),\n")
		TEXT("so the client is corrected back to the last state the server sent, by a resim from the newest capture the server is known past (MispredictTimeout.Resim). 1 (default) on, 0 off."),
		ECVF_Default);

	int32 GCadenceStateMispredictTimeoutMarginFrames = 3;
	FAutoConsoleVariableRef CVarCadenceStateMispredictTimeoutMarginFrames(
		TEXT("cadence.StateCache.MispredictTimeout.MarginFrames"),
		GCadenceStateMispredictTimeoutMarginFrames,
		TEXT("Misprediction timeout: frames added to a source's measured lag and gap before its silence counts as a timeout; the jitter a late arrival may have without being taken for silence. Default 3."),
		ECVF_Default);

	int32 GCadenceStateMispredictTimeoutMinGapFrames = 3;
	FAutoConsoleVariableRef CVarCadenceStateMispredictTimeoutMinGapFrames(
		TEXT("cadence.StateCache.MispredictTimeout.MinGapFrames"),
		GCadenceStateMispredictTimeoutMinGapFrames,
		TEXT("Misprediction timeout: floor for a source's measured interval between arrivals, for a source heard from once so far. Default 3."),
		ECVF_Default);

	int32 GCadenceStateMispredictTimeoutMaxGapFrames = 30;
	FAutoConsoleVariableRef CVarCadenceStateMispredictTimeoutMaxGapFrames(
		TEXT("cadence.StateCache.MispredictTimeout.MaxGapFrames"),
		GCadenceStateMispredictTimeoutMaxGapFrames,
		TEXT("Misprediction timeout: cap on a measured interval between two arrivals; a longer one is a silence the source came back from, not how often it sends. Default 30."),
		ECVF_Default);

	int32 GCadenceStateMispredictTimeoutUseServerFrames = 1;
	FAutoConsoleVariableRef CVarCadenceStateMispredictTimeoutUseServerFrames(
		TEXT("cadence.StateCache.MispredictTimeout.UseServerFrames"),
		GCadenceStateMispredictTimeoutUseServerFrames,
		TEXT("Misprediction timeout: the frames the server reports run (its replicated progress, the fixed tick's dilation acks) date a silence as well as other sources' real states,\n")
		TEXT("so a change the server never made is corrected on a server where nothing else changes. 1 (default) on, 0 dates by real states only."),
		ECVF_Default);

	int32 GCadenceStateMispredictTimeoutResim = 1;
	FAutoConsoleVariableRef CVarCadenceStateMispredictTimeoutResim(
		TEXT("cadence.StateCache.MispredictTimeout.Resim"),
		GCadenceStateMispredictTimeoutResim,
		TEXT("Misprediction timeout: 1 (default) corrects by a resim from the newest capture at or before the instant the server is known past, so the frames that produced the change are not resimulated and the resim serves every source;\n")
		TEXT("0 stands the last state the server sent at the head with no resim."),
		ECVF_Default);

	int32 GCadenceStateMispredictTimeoutWaitForCapture = 1;
	FAutoConsoleVariableRef CVarCadenceStateMispredictTimeoutWaitForCapture(
		TEXT("cadence.StateCache.MispredictTimeout.WaitForCapture"),
		GCadenceStateMispredictTimeoutWaitForCapture,
		TEXT("Misprediction timeout, under MispredictTimeout.Resim 1: 1 (default) a correction lands at the head frame's capture at the latest, and one with no capture past its baseline, the later of its last real state and its last landing, waits for a later frame's;\n")
		TEXT("0 lands those in the live slot with nothing to resim, where a handler that derives the state again every frame undoes them the next frame, so the state flips between the two every frame, for comparison."),
		ECVF_Default);

	int32 GCadenceStateMispredictTimeoutSkipUntilDue = 1;
	FAutoConsoleVariableRef CVarCadenceStateMispredictTimeoutSkipUntilDue(
		TEXT("cadence.StateCache.MispredictTimeout.SkipUntilDue"),
		GCadenceStateMispredictTimeoutSkipUntilDue,
		TEXT("Misprediction timeout: 1 (default) skips the compare and the history walk for a source whose timeout cannot have elapsed this frame (judged from its baseline, or from the departure it remembers), while its baselines' captures are still held;\n")
		TEXT("0 compares every source every frame, for comparison."),
		ECVF_Default);

	int32 GCadenceResimCoalescingInterpolateFoldedCaptures = 1;
	FAutoConsoleVariableRef CVarCadenceResimCoalescingInterpolateFoldedCaptures(
		TEXT("cadence.Resim.Coalescing.InterpolateFoldedCaptures"),
		GCadenceResimCoalescingInterpolateFoldedCaptures,
		TEXT("Client, variable frame: 1 (default) a coalesced resim step writes an interpolated prediction into every capture it passes over, for the objects it resimulated: the transform and velocities between the step's start and end by recorded time, the opaque state as cadence.Resim.Coalescing.InterpolatedOpaque says. Those captures stay usable: a server state landing there is judged against the interpolated prediction and, when it differs, the resim starts from that capture rather than from the fresh capture before it, so the landing window is not applied. 0 the captures a step passes over are stale and the landing window (cadence.Resim.Coalescing.LandingWindowGroupFrames) keeps the groups near the head small."),
		ECVF_Default);

	int32 GCadenceResimCoalescingInterpolatedOpaque = 3;
	FAutoConsoleVariableRef CVarCadenceResimCoalescingInterpolatedOpaque(
		TEXT("cadence.Resim.Coalescing.InterpolatedOpaque"),
		GCadenceResimCoalescingInterpolatedOpaque,
		TEXT("Client, variable frame, with InterpolateFoldedCaptures: the opaque state (vars, handler state) of a capture a coalesced step passed over. 2: the capture keeps the opaque state the forward pass recorded at that frame where the resim agrees with it (the source entered the step on the forward pass's own state, not one the resim corrected, and the step ended on the opaque state the forward pass had there; or the capture already holds the step's start or end state while the step changed it), and takes the state the step started from otherwise, so a capture never keeps a value a correction replaced. 3 (default): as 2, and where 2 takes the state the step started from, a source that can blend its state (the <predicts> var source: its floats) also keeps its state between the step's start and end at the capture's instant beside it, which a later landing there is judged against instead of the step's start; a rewind still restores the start. 0 every such capture keeps the forward pass's opaque state. 1 every such capture takes the opaque state the step started from."),
		ECVF_Default);

	/** cadence.Resim.Coalescing.InterpolatedOpaque 2 or 3: a capture keeps the forward pass's opaque state only where the resim agrees with it. */
	bool KeepsAgreedForwardOpaque()
	{
		return GCadenceResimCoalescingInterpolatedOpaque == 2 || GCadenceResimCoalescingInterpolatedOpaque == 3;
	}

	float GCadenceStatePastHistoryWarnSeconds = 10.0f;
	FAutoConsoleVariableRef CVarCadenceStatePastHistoryWarnSeconds(
		TEXT("cadence.StateCache.PastHistoryWarnSeconds"),
		GCadenceStatePastHistoryWarnSeconds,
		TEXT("Client: while server states keep arriving for frames older than the history (the head takes them, nothing resims), warn again this often with their count and how far past the oldest capture they landed, in frames and server steps; 0 warns once per engagement."),
		ECVF_Default);

	float GCadenceStatePosThreshold = 5.0f;
	/** Thresholds (above FRepMovement quantization) to avoid resinning on every packet; rotation/angular in degrees. */
	FAutoConsoleVariableRef CVarCadenceStatePosThreshold(
		TEXT("cadence.StateCache.PosThresholdCm"), GCadenceStatePosThreshold, TEXT("Position divergence (cm) that triggers a resim."), ECVF_Default);
	float GCadenceStateRotThreshold = 3.0f;
	FAutoConsoleVariableRef CVarCadenceStateRotThreshold(
		TEXT("cadence.StateCache.RotThresholdDeg"), GCadenceStateRotThreshold, TEXT("Rotation divergence (degrees) that triggers a resim."), ECVF_Default);
	float GCadenceStateScaleThreshold = 0.01f;
	FAutoConsoleVariableRef CVarCadenceStateScaleThreshold(
		TEXT("cadence.StateCache.ScaleThreshold"), GCadenceStateScaleThreshold, TEXT("Scale divergence (the largest difference on one axis) that triggers a resim. An absolute difference, not a ratio: content far from unit scale needs its own value."), ECVF_Default);
	float GCadenceStateLinVelThreshold = 15.0f;
	FAutoConsoleVariableRef CVarCadenceStateLinVelThreshold(
		TEXT("cadence.StateCache.LinVelThresholdCmS"), GCadenceStateLinVelThreshold, TEXT("Linear-velocity divergence (cm/s) that triggers a resim."), ECVF_Default);
	float GCadenceStateAngVelThreshold = 10.0f;
	FAutoConsoleVariableRef CVarCadenceStateAngVelThreshold(
		TEXT("cadence.StateCache.AngVelThresholdDegS"), GCadenceStateAngVelThreshold, TEXT("Angular-velocity divergence (deg/s) that triggers a resim."), ECVF_Default);

	/** Cache and interface both carry radians/s; thresholds are degrees/s. */
	constexpr double RadToDeg = 180.0 / 3.141592653589793;

	int32 GCadenceRenderSmoothingEnable = 1;
	/** Render smoothing of game-thread corrections: the counterpart of p.RenderInterp.ErrorCorrection* for Chaos bodies, for the objects the state cache rewinds. */
	FAutoConsoleVariableRef CVarCadenceRenderSmoothingEnable(
		TEXT("cadence.RenderSmoothing.Enable"),
		GCadenceRenderSmoothingEnable,
		TEXT("Client: when a game-thread correction moves a tracked object, show the pre-correction pose plus a render-only offset that\n")
		TEXT("fades out, instead of snapping. Transform only; what follows the object, as an entity's children do, is shown with it; the simulation state is corrected at once."),
		ECVF_Default);
	int32 GCadenceRenderSmoothingMode = 1;
	FAutoConsoleVariableRef CVarCadenceRenderSmoothingMode(
		TEXT("cadence.RenderSmoothing.Mode"),
		GCadenceRenderSmoothingMode,
		TEXT("1 (default) = exponential: the offset halves every cadence.RenderSmoothing.HalfLife seconds (rotation: AngularHalfLife) and clears below\n")
		TEXT("cadence.RenderSmoothing.MinErrorCm; a run of small corrections shows as a lag of about the half-life times the speed rather than a ripple.\n")
		TEXT("0 = linear: the offset reaches zero after cadence.RenderSmoothing.Duration seconds (rotation: AngularDuration)."),
		ECVF_Default);
	float GCadenceRenderSmoothingDuration = 0.1f;
	FAutoConsoleVariableRef CVarCadenceRenderSmoothingDuration(
		TEXT("cadence.RenderSmoothing.Duration"), GCadenceRenderSmoothingDuration, TEXT("Linear mode: seconds a positional correction takes to fade out of view."), ECVF_Default);
	float GCadenceRenderSmoothingAngularDuration = 0.07f;
	FAutoConsoleVariableRef CVarCadenceRenderSmoothingAngularDuration(
		TEXT("cadence.RenderSmoothing.AngularDuration"), GCadenceRenderSmoothingAngularDuration, TEXT("Linear mode: seconds a rotational correction takes to fade out of view."), ECVF_Default);
	float GCadenceRenderSmoothingHalfLife = 0.12f;
	FAutoConsoleVariableRef CVarCadenceRenderSmoothingHalfLife(
		TEXT("cadence.RenderSmoothing.HalfLife"), GCadenceRenderSmoothingHalfLife, TEXT("Exponential mode: seconds for the shown positional correction to halve."), ECVF_Default);
	float GCadenceRenderSmoothingAngularHalfLife = 0.1f;
	FAutoConsoleVariableRef CVarCadenceRenderSmoothingAngularHalfLife(
		TEXT("cadence.RenderSmoothing.AngularHalfLife"), GCadenceRenderSmoothingAngularHalfLife, TEXT("Exponential mode: seconds for the shown rotational correction to halve."), ECVF_Default);
	float GCadenceRenderSmoothingMinErrorCm = 0.5f;
	FAutoConsoleVariableRef CVarCadenceRenderSmoothingMinErrorCm(
		TEXT("cadence.RenderSmoothing.MinErrorCm"), GCadenceRenderSmoothingMinErrorCm, TEXT("A correction smaller than this (and than MinErrorDeg) is shown at once; a fading offset below it clears."), ECVF_Default);
	float GCadenceRenderSmoothingMinErrorDeg = 0.5f;
	FAutoConsoleVariableRef CVarCadenceRenderSmoothingMinErrorDeg(
		TEXT("cadence.RenderSmoothing.MinErrorDeg"), GCadenceRenderSmoothingMinErrorDeg, TEXT("Rotation counterpart of MinErrorCm, in degrees."), ECVF_Default);
	float GCadenceRenderSmoothingMaxErrorCm = 500.0f;
	FAutoConsoleVariableRef CVarCadenceRenderSmoothingMaxErrorCm(
		TEXT("cadence.RenderSmoothing.MaxErrorCm"), GCadenceRenderSmoothingMaxErrorCm, TEXT("A correction larger than this snaps: fading it would show the object gliding across the map. 0 or less never snaps."), ECVF_Default);
	int32 GCadenceRenderSmoothingScale = 1;
	FAutoConsoleVariableRef CVarCadenceRenderSmoothingScale(
		TEXT("cadence.RenderSmoothing.Scale"), GCadenceRenderSmoothingScale, TEXT("1 (default) = a correction of a tracked object's scale fades out of view with its position, by HalfLife or Duration; 0 = a scale correction shows at once."), ECVF_Default);
	float GCadenceRenderSmoothingMinErrorScale = 0.001f;
	FAutoConsoleVariableRef CVarCadenceRenderSmoothingMinErrorScale(
		TEXT("cadence.RenderSmoothing.MinErrorScale"), GCadenceRenderSmoothingMinErrorScale, TEXT("Scale counterpart of MinErrorCm: the largest difference on one axis, an absolute difference as cadence.StateCache.ScaleThreshold is."), ECVF_Default);
	int32 GCadenceRenderSmoothingDebugLog = 0;
	FAutoConsoleVariableRef CVarCadenceRenderSmoothingDebugLog(
		TEXT("cadence.RenderSmoothing.Debug.Log"), GCadenceRenderSmoothingDebugLog, TEXT("1 = log every correction the render smoothing takes over (the jump, what was still fading, the offset shown) and every snap; 2 = also log every frame of the fade."), ECVF_Default);
	int32 GCadenceRenderSmoothingDebugDraw = 0;
	FAutoConsoleVariableRef CVarCadenceRenderSmoothingDebugDraw(
		TEXT("cadence.RenderSmoothing.Debug.Draw"), GCadenceRenderSmoothingDebugDraw, TEXT("Draw the smoothing like p.RenderInterp.DebugDraw: yellow box at the simulated pose, green box at the rendered pose, blue arrow for the offset; a red box at the simulated pose a correction landed on with a red arrow to where the mesh is still shown, standing for the fade; a red box alone on a snap."), ECVF_Default);
	float GCadenceRenderSmoothingDebugDrawZOffset = 0.0f;
	FAutoConsoleVariableRef CVarCadenceRenderSmoothingDebugDrawZOffset(
		TEXT("cadence.RenderSmoothing.Debug.DrawZOffset"), GCadenceRenderSmoothingDebugDrawZOffset, TEXT("Vertical offset of the debug draw, to lift it out of the mesh."), ECVF_Default);
	float GCadenceRenderSmoothingDebugDrawSeconds = 3.0f;
	FAutoConsoleVariableRef CVarCadenceRenderSmoothingDebugDrawSeconds(
		TEXT("cadence.RenderSmoothing.Debug.DrawSeconds"), GCadenceRenderSmoothingDebugDrawSeconds, TEXT("Seconds every debug draw element stays, so the fade leaves a trail of poses to read."), ECVF_Default);

	/** Fraction of a correction still shown Age seconds after it: linear mode fades both parts over the duration, exponential mode halves each by its own half-life. */
	double VisualErrorRemaining(double Age, bool bAngular)
	{
		if (GCadenceRenderSmoothingMode == 1)
		{
			const float HalfLifeSetting = bAngular ? GCadenceRenderSmoothingAngularHalfLife : GCadenceRenderSmoothingHalfLife;
			const double HalfLife = FMath::Max(static_cast<double>(HalfLifeSetting), 0.001);
			return FMath::Pow(0.5, Age / HalfLife);
		}
		const float DurationSetting = bAngular ? GCadenceRenderSmoothingAngularDuration : GCadenceRenderSmoothingDuration;
		const double Duration = FMath::Max(static_cast<double>(DurationSetting), 0.001);
		return FMath::Max(0.0, 1.0 - Age / Duration);
	}

	/** The shortest rotation angle in degrees. */
	double QuatAngleDegrees(const FQuat& Rotation)
	{
		return FMath::RadiansToDegrees(2.0 * FMath::Acos(FMath::Clamp(FMath::Abs(Rotation.W), 0.0, 1.0)));
	}
}

UCadenceStateCacheSubsystem* UCadenceStateCacheSubsystem::GetActiveFor(const UWorld* World)
{
	/** Only when Cadence is running; capture/compare require the fixed-tick frame clock. */
	if (World == nullptr || !UCadenceSubsystem::IsRunning(World))
	{
		return nullptr;
	}
	return World->GetSubsystem<UCadenceStateCacheSubsystem>();
}

bool UCadenceStateCacheSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	/** Gameplay worlds only, mirrors UCadenceSubsystem. */
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

void UCadenceStateCacheSubsystem::PostInitialize()
{
	LLM_SCOPE_BYTAG(Cadence_StateCache);
	Super::PostInitialize();

	UWorld* World = GetWorld();
	if (UCadenceSubsystem* Cadence = World ? World->GetSubsystem<UCadenceSubsystem>() : nullptr)
	{
		EngagementSource = Cadence;
		EngagementChangedHandle = Cadence->OnEngagementChanged().AddUObject(this, &UCadenceStateCacheSubsystem::HandleCadenceEngagementChanged);
		HistoryBudgetChangedHandle = Cadence->OnHistoryBudgetChanged().AddUObject(this, &UCadenceStateCacheSubsystem::HandleHistoryBudgetChanged);
		PerfCounters = &Cadence->GetPerfCountersMutable();
		RefreshCapacities(*Cadence);
	}
}

void UCadenceStateCacheSubsystem::HandleCadenceEngagementChanged(bool bRunning)
{
	if (bRunning)
	{
		bWarnedAgedOut = false;
		PastHistoryArrivalsSinceWarn = 0;
		PastHistoryMaxAgeFrames = 0;
		PastHistoryMaxAgeSteps = 0;
		PastHistoryWarnedAtSeconds = -1.0;
		if (const UCadenceSubsystem* Cadence = EngagementSource.Get())
		{
			RefreshCapacities(*Cadence);
		}
	}
	else
	{
		/** Nothing ages the offsets once the driver stops, so none may stay on a mesh. */
		ClearVisualOffsets();
		UntrackProviderObjects(nullptr, TEXT("Cadence disengaged"));

		/** The history's stamps belong to the precision this run latched, and the next engage may latch another, so it starts from empty slots. */
		ResetHistoryRings();
		/** The frames received are stamps as well, and so are the states kept for a payload copy, each the object's newest server transform: applied through its source first. */
		TArray<TPair<TWeakObjectPtr<const UObject>, FLeftToPayloadState>, TInlineAllocator<4>> KeptStates;
		for (const TPair<TObjectKey<const UObject>, FLeftToPayloadState>& Pair : LeftToPayloadStates)
		{
			KeptStates.Emplace(Pair.Key.ResolveObjectPtr(), Pair.Value);
		}
		LeftToPayloadStates.Reset();
		for (const TPair<TWeakObjectPtr<const UObject>, FLeftToPayloadState>& Pair : KeptStates)
		{
			if (const UObject* Object = Pair.Key.Get())
			{
				ApplyKeptStateThroughSource(Object, Pair.Value);
			}
		}
		NewestReceivedServerFrame.Reset();
		NewestPayloadServerFrame = INDEX_NONE;
		/** The baselines and arrival statistics belong to the run that ends; the next run judges silence from its own real states. */
		for (TPair<int32, FRegisteredSource>& Pair : Sources)
		{
			Pair.Value.LastRealSummary.Reset();
			Pair.Value.LastRealSummaryFrame = TNumericLimits<uint64>::Max();
			Pair.Value.LastRealOpaque.Reset();
			Pair.Value.LastRealOpaqueFrame = TNumericLimits<uint64>::Max();
			Pair.Value.LastTimeoutCorrectionSummaryFrame = TNumericLimits<uint64>::Max();
			Pair.Value.LastTimeoutCorrectionOpaqueFrame = TNumericLimits<uint64>::Max();
			Pair.Value.SummaryLeftSince = TNumericLimits<uint64>::Max();
			Pair.Value.OpaqueLeftSince = TNumericLimits<uint64>::Max();
			Pair.Value.TimeoutCorrections = 0;
			Pair.Value.SummaryArrivals = FRegisteredSource::FArrivalStats();
			Pair.Value.OpaqueArrivals = FRegisteredSource::FArrivalStats();
		}
		NewestRealSummaryFrame = TNumericLimits<uint64>::Max();
		NewestRealOpaqueFrame = TNumericLimits<uint64>::Max();
		HeardFrameMapped = TNumericLimits<uint64>::Max();
		HeardLocalFrame = TNumericLimits<uint64>::Max();
	}
}

void UCadenceStateCacheSubsystem::ResetHistoryRings()
{
	for (TPair<int32, FRegisteredSource>& Pair : Sources)
	{
		Pair.Value.Ring.Slots.Empty();
		Pair.Value.Ring.DependentTransforms.Empty();
	}
	FrameMetas.Empty();
	CapturePoints.Empty();
	PendingGTResims.Reset();
	PendingGTResimIndex.Reset();
	MappedServerFrame = INDEX_NONE;
	HeardFrameMapped = TNumericLimits<uint64>::Max();
	HeardLocalFrame = TNumericLimits<uint64>::Max();
}

void UCadenceStateCacheSubsystem::SetVisualErrorActive(FRegisteredSource& Reg, bool bActive)
{
	if (Reg.bVisualErrorActive != bActive)
	{
		NumVisualOffsetsActive += bActive ? 1 : -1;
		Reg.bVisualErrorActive = bActive;
	}
}

void UCadenceStateCacheSubsystem::ClearVisualOffset(FRegisteredSource& Reg)
{
	if (!Reg.bVisualErrorActive)
	{
		return;
	}
	SetVisualErrorActive(Reg, false);
	Reg.VisualBeforeCorrection.Reset();
	if (Reg.Source.IsValid() && Reg.Source->IsValid_GameThread())
	{
		Reg.Source->SetVisualOffset_GameThread(nullptr, nullptr, nullptr);
	}
}

void UCadenceStateCacheSubsystem::ClearVisualOffsets()
{
	for (TPair<int32, FRegisteredSource>& Pair : Sources)
	{
		ClearVisualOffset(Pair.Value);
	}
}

void UCadenceStateCacheSubsystem::Deinitialize()
{
	if (UCadenceSubsystem* Cadence = EngagementSource.Get())
	{
		Cadence->OnEngagementChanged().Remove(EngagementChangedHandle);
		Cadence->OnHistoryBudgetChanged().Remove(HistoryBudgetChangedHandle);
	}
	EngagementSource.Reset();
	EngagementChangedHandle.Reset();
	HistoryBudgetChangedHandle.Reset();
	PerfCounters = nullptr;
	TrackingProviders.Reset();
	ProviderTrackedObjects.Reset();

	ClearVisualOffsets();
	Sources.Reset();
	CapturePoints.Empty();
	ObjectToSourceId.Reset();
	TrackedObjectsById.Reset();
	PendingGTResims.Reset();
	PendingGTResimIndex.Reset();
	PendingRegistrations.Reset();
	PendingUnregistrations.Reset();
	bResimInProgress = false;

	Super::Deinitialize();
}

int32 UCadenceStateCacheSubsystem::GetRingCapacity() const
{
	return CachedRingCapacity;
}

int32 UCadenceStateCacheSubsystem::GetFrameRecordCapacity() const
{
	return CachedFrameRecordCapacity;
}

void UCadenceStateCacheSubsystem::HandleHistoryBudgetChanged()
{
	if (const UCadenceSubsystem* Cadence = EngagementSource.Get())
	{
		RefreshCapacities(*Cadence);
	}
	/** The held captures were spaced and stamped for the step that was latched, and a capacity left equal would keep them: the history starts over with the budget. */
	ResetHistoryRings();
	bWarnedAgedOut = false;
	PastHistoryArrivalsSinceWarn = 0;
	PastHistoryMaxAgeFrames = 0;
	PastHistoryMaxAgeSteps = 0;
	PastHistoryWarnedAtSeconds = -1.0;
}

void UCadenceStateCacheSubsystem::RefreshCapacities(const UCadenceSubsystem& Cadence)
{
	const UE::Cadence::FCadenceHistoryBudget& Budget = Cadence.GetHistoryBudget();
	CachedRingCapacity = FMath::Min(Budget.StateSlots, Budget.FrameRecords);
	CachedFrameRecordCapacity = Budget.FrameRecords;
	CachedCaptureSpacingSeconds = Budget.CaptureSpacingSeconds;
}

double UCadenceStateCacheSubsystem::GetHistoryHeldSeconds() const
{
	if (!FrameMetas.HasAny())
	{
		return 0.0;
	}
	const FCadenceFrameMeta* Newest = FrameMetas.Find(FrameMetas.Newest());
	/** From the oldest frame a rewind can restore, whichever ring bounds it; its slot may already hold the live frame's stamp, so the one after it is the oldest clock then. */
	const uint64 OldestRestorable = GetOldestRestorableFrame(FrameMetas.Newest());
	const FCadenceFrameMeta* Oldest = FrameMetas.Find(OldestRestorable);
	if (Oldest == nullptr)
	{
		Oldest = FrameMetas.Find(OldestRestorable + 1);
	}
	return (Newest != nullptr && Oldest != nullptr) ? FMath::Max(0.0, Newest->TimeSeconds - Oldest->TimeSeconds) : 0.0;
}

int32 UCadenceStateCacheSubsystem::RegisterSource(TSharedRef<ICadenceStateSource> Source, UObject* Object)
{
	LLM_SCOPE_BYTAG(Cadence_StateCache);
	check(IsInGameThread());

	/** Refuse attached sources: a source restored against a parent it does not rewind with fights the parent instead of converging. */
	if (Source->IsAttached_GameThread())
	{
		UE_CADENCE_LOG(Warning, "[statecache] REFUSED to track '%ls': it is attached to a parent it is not rewound with, so it cannot be restored coherently. Detach it, or track the parent instead.",
			*Source->GetDebugName());
		return INDEX_NONE;
	}

	/** An explicit registration replaces a provider's one for the same object; SyncTrackedObjects then leaves the object alone. */
	if (Object != nullptr)
	{
		FProviderTrackedObject ProviderTracked;
		if (ProviderTrackedObjects.RemoveAndCopyValue(TObjectKey<const UObject>(Object), ProviderTracked) && ProviderTracked.SourceId != INDEX_NONE)
		{
			UnregisterSource(ProviderTracked.SourceId);
		}

		/** Registering an already-tracked object replaces its source, so it is never captured and rewound twice. */
		const int32 ExistingSourceId = FindSourceIdForObject(Object);
		if (ExistingSourceId != INDEX_NONE)
		{
			UnregisterSource(ExistingSourceId);
		}
	}

	const int32 SourceId = NextSourceId++;
	if (bResimInProgress)
	{
		/** The replace rule also covers a registration still queued from earlier in this resim. */
		if (Object != nullptr)
		{
			PendingRegistrations.RemoveAll([Object](const FPendingRegistration& Queued)
			{
				return Queued.bHasObject && Queued.Object.Get() == Object;
			});
		}

		FPendingRegistration& Pending = PendingRegistrations.AddDefaulted_GetRef();
		Pending.SourceId = SourceId;
		Pending.Source = Source;
		Pending.Object = Object;
		Pending.bHasObject = (Object != nullptr);
		return SourceId;
	}

	AddSource(SourceId, Source, Object);
	return SourceId;
}

void UCadenceStateCacheSubsystem::AddSource(int32 SourceId, const TSharedRef<ICadenceStateSource>& Source, UObject* Object)
{
	LLM_SCOPE_BYTAG(Cadence_StateCache);
	FRegisteredSource& Reg = Sources.Add(SourceId);
	Reg.Source = Source;
	bOrderedSourcesDirty = true;
	if (Object != nullptr)
	{
		Reg.bTracked = true;
		ObjectToSourceId.Add(TObjectKey<const UObject>(Object), SourceId);
		TrackedObjectsById.Add(SourceId, Object);

		FPredictedWriteBeforeRegistration Kept;
		if (PredictedWritesBeforeRegistration.RemoveAndCopyValue(TObjectKey<const UObject>(Object), Kept))
		{
			Source->MarkWrittenByPrediction_GameThread(Kept.Frame);
			if (Kept.AddFrame != TNumericLimits<uint64>::Max())
			{
				/** The server holds no state for an object it has not added: a timeout correction falls back on the default state the object read as before the add. */
				Reg.LastRealSummary = FCadenceBodyState();
				if (CapturePoints.HasAny())
				{
					/**
					 * The captures after the add were taken before this registration, with no source to read:
					 * they take what the object holds now, read as a capture reads it.
					 * Into locals, not the capture's scratch members: a source's callout during a capture can register a source.
					 */
					FCadenceBodyState Summary;
					TArray<uint8> Opaque;
					const bool bRead = CapturePoints.NewestFrame() > Kept.AddFrame && Source->ReadState_GameThread(Summary);
					if (bRead)
					{
						Source->SaveOpaqueState_GameThread(Opaque);
					}
					/** Looked up again: the source's callouts may have registered or unregistered sources, which moves or frees the slot. */
					if (FRegisteredSource* Current = Sources.Find(SourceId))
					{
						/** Before the add the object read as the default state: a rewind to a capture up to the add frame restores it. */
						for (int64 Ordinal = CapturePoints.Oldest(); Ordinal <= CapturePoints.Newest(); ++Ordinal)
						{
							const uint64 Frame = CapturePoints.PointAt(Ordinal)->Frame;
							if (Frame <= Kept.AddFrame)
							{
								WriteSlotAtOrdinal(Current->Ring, Ordinal, Frame, FCadenceBodyState(), TArray<uint8>());
							}
							else if (bRead)
							{
								WriteSlotAtOrdinal(Current->Ring, Ordinal, Frame, Summary, Opaque);
							}
						}
						/**
						 * Written again before this registration, the object went through states the one read here cannot stand for:
						 * a replay from the capture at or before the add records each frame's own.
						 * Nothing disagreed with the prediction, so that replay corrects nothing if it ages out, and the fill stands.
						 */
						const uint64 RecordFromFrame = FreshFrameAtOrBefore(Kept.AddFrame);
						if (bRead && Kept.bWrittenAfterAdd && RecordFromFrame != TNumericLimits<uint64>::Max())
						{
							FCadenceGTResimTarget Recording;
							Recording.Object = Object;
							Recording.LocalFrame = RecordFromFrame;
							Recording.bReplaysInput = true;
							Recording.bRecordsCaptures = true;
							QueueGTResim(Recording);
						}
					}
				}
			}
		}
	}
}

int32 UCadenceStateCacheSubsystem::RegisterActorSource(AActor* Actor)
{
	LLM_SCOPE_BYTAG(Cadence_StateCache);
	return RegisterSource(MakeShared<FCadenceActorStateSource>(Actor), Actor);
}

void UCadenceStateCacheSubsystem::UnregisterSource(int32 SourceId)
{
	check(IsInGameThread());

	if (bResimInProgress)
	{
		const int32 NumPendingRemoved = PendingRegistrations.RemoveAll([SourceId](const FPendingRegistration& Pending) { return Pending.SourceId == SourceId; });
		if (NumPendingRemoved == 0)
		{
			LLM_SCOPE_BYTAG(Cadence_StateCache);
			PendingUnregistrations.AddUnique(SourceId);
		}
		return;
	}

	RemoveSource(SourceId);
}

void UCadenceStateCacheSubsystem::AddTrackingProvider(ICadenceTrackingProvider* Provider)
{
	LLM_SCOPE_BYTAG(Cadence_StateCache);
	check(IsInGameThread());
	if (Provider != nullptr)
	{
		TrackingProviders.AddUnique(Provider);
	}
}

void UCadenceStateCacheSubsystem::RemoveTrackingProvider(ICadenceTrackingProvider* Provider)
{
	check(IsInGameThread());
	if (Provider != nullptr && TrackingProviders.Remove(Provider) > 0)
	{
		UntrackProviderObjects(Provider, TEXT("provider removed"));
	}
}

bool UCadenceStateCacheSubsystem::TrackPredictedState(UObject* Object, IReplicatedMovementHandler::EPredictedAccess Access)
{
	check(IsInGameThread());
	if (Object == nullptr)
	{
		return false;
	}

	/**
	 * A handler scanning many entities would track them all,
	 * a ring each: the reads can be turned off, the writes always count.
	 */
	if (Access == IReplicatedMovementHandler::EPredictedAccess::Read && GCadenceStateCacheTrackPredictedReads == 0)
	{
		return false;
	}

	/** An add is a write too, the one that created the object. */
	const bool bAdd = Access == IReplicatedMovementHandler::EPredictedAccess::Add;
	if (bAdd || Access == IReplicatedMovementHandler::EPredictedAccess::Write)
	{
		const uint64 Frame = UCadenceSubsystem::GetCadenceFrameNumber(GetWorld());
		if (FRegisteredSource* Reg = FindSource(Object))
		{
			Reg->Source->MarkWrittenByPrediction_GameThread(Frame);
		}
		else
		{
			/**
			 * The write that gets an object tracked lands before its source exists:
			 * kept for the registration a provider's next gather brings.
			 */
			LLM_SCOPE_BYTAG(Cadence_StateCache);
			FPredictedWriteBeforeRegistration& Kept = PredictedWritesBeforeRegistration.FindOrAdd(TObjectKey<const UObject>(Object));
			Kept.Frame = FMath::Max(Kept.Frame, Frame);
			if (bAdd)
			{
				Kept.AddFrame = Frame;
			}
			else if (Kept.AddFrame != TNumericLimits<uint64>::Max())
			{
				Kept.bWrittenAfterAdd = true;
			}
		}
	}

	/** Copied: a provider callout may add or remove providers. */
	const TArray<ICadenceTrackingProvider*, TInlineAllocator<4>> Providers(TrackingProviders);
	for (ICadenceTrackingProvider* Provider : Providers)
	{
		Provider->TrackPredictedState_GameThread(*Object);
	}

	return true;
}

void UCadenceStateCacheSubsystem::UntrackProviderObjects(const ICadenceTrackingProvider* Provider, const TCHAR* Reason)
{
	const bool bLog = GCadenceStateCacheDebugLog != 0;
	for (TMap<TObjectKey<const UObject>, FProviderTrackedObject>::TIterator It = ProviderTrackedObjects.CreateIterator(); It; ++It)
	{
		if (Provider == nullptr || It.Value().Provider == Provider)
		{
			if (bLog)
			{
				UE_CADENCE_LOG(Log, "[statecache] auto-tracking of '%ls' ended (source %d): %ls", *GetNameSafe(It.Key().ResolveObjectPtr()), It.Value().SourceId, Reason);
			}
			if (It.Value().SourceId != INDEX_NONE)
			{
				UnregisterSource(It.Value().SourceId);
			}
			It.RemoveCurrent();
		}
	}
}

void UCadenceStateCacheSubsystem::SyncTrackedObjects()
{
	check(IsInGameThread());
	UE::Cadence::FCadencePerfScope SyncScope(PerfCounters, UE::Cadence::EPerfPhase::SyncTracked);

	/** Registry changes mid-replay are deferred anyway; the next outer frame re-diffs. */
	if (bResimInProgress)
	{
		return;
	}

	LLM_SCOPE_BYTAG(Cadence_StateCache);
	const bool bLog = GCadenceStateCacheDebugLog != 0;
	UWorld* World = GetWorld();

	/** A write to an object no provider offers stays pending no longer than the history it could have marked. */
	const uint64 HeadFrame = UCadenceSubsystem::GetCadenceFrameNumber(World);
	for (TMap<TObjectKey<const UObject>, FPredictedWriteBeforeRegistration>::TIterator It = PredictedWritesBeforeRegistration.CreateIterator(); It; ++It)
	{
		if (HeadFrame > It.Value().Frame + static_cast<uint64>(GetFrameRecordCapacity()))
		{
			It.RemoveCurrent();
		}
	}

	TSet<TObjectKey<const UObject>>& Offered = SyncOffered;
	TArray<FCadenceTrackedCandidate>& Candidates = SyncCandidates;
	Offered.Reset();
	Candidates.Reset();
	if (World != nullptr)
	{
		/** Copied: a provider callout may add or remove providers. */
		const TArray<ICadenceTrackingProvider*> Providers = TrackingProviders;
		for (ICadenceTrackingProvider* Provider : Providers)
		{
			Candidates.Reset();
			Provider->GatherTracked_GameThread(*World, Candidates);

			for (FCadenceTrackedCandidate& Candidate : Candidates)
			{
				UObject* Object = Candidate.CorrelationObject;
				if (Object == nullptr || !Candidate.MakeSource)
				{
					continue;
				}

				const TObjectKey<const UObject> Key(Object);
				bool bAlreadyOffered = false;
				Offered.Add(Key, &bAlreadyOffered);

				/** Already ours, offered twice this frame, or explicitly registered by its owner. */
				if (bAlreadyOffered || ProviderTrackedObjects.Contains(Key) || IsTracked(Object))
				{
					continue;
				}

				const TSharedRef<ICadenceStateSource> Source = Candidate.MakeSource();
				FProviderTrackedObject Tracked;
				Tracked.Provider = Provider;
				Tracked.SourceId = RegisterSource(Source, Object);
				ProviderTrackedObjects.Add(Key, Tracked);
				if (bLog)
				{
					UE_CADENCE_LOG(Log, "[statecache] auto-tracking '%ls' (source %d)", *Source->GetDebugName(), Tracked.SourceId);
				}
			}
		}
	}

	for (TMap<TObjectKey<const UObject>, FProviderTrackedObject>::TIterator It = ProviderTrackedObjects.CreateIterator(); It; ++It)
	{
		if (Offered.Contains(It.Key()))
		{
			continue;
		}
		if (bLog)
		{
			UE_CADENCE_LOG(Log, "[statecache] auto-tracking of '%ls' ended (source %d): no longer offered", *GetNameSafe(It.Key().ResolveObjectPtr()), It.Value().SourceId);
		}
		if (It.Value().SourceId != INDEX_NONE)
		{
			UnregisterSource(It.Value().SourceId);
		}
		It.RemoveCurrent();
	}
}

void UCadenceStateCacheSubsystem::SetResimInProgress(bool bInProgress)
{
	check(IsInGameThread());
	ensureMsgf(bResimInProgress != bInProgress, TEXT("Cadence state cache resim bracket %s twice"), bInProgress ? TEXT("opened") : TEXT("closed"));
	bResimInProgress = bInProgress;
	if (bResimInProgress)
	{
		return;
	}

	/**
	 * A replay that ended short of the present left its sources on a capture's dependent: each takes its own back.
	 * Ids first, as a source taking one back can edit the registry.
	 */
	TArray<int32, TInlineAllocator<16>> RestoredSourceIds;
	for (const TPair<int32, FRegisteredSource>& Pair : Sources)
	{
		if (Pair.Value.bDependentTransformRestored)
		{
			RestoredSourceIds.Add(Pair.Key);
		}
	}
	for (const int32 SourceId : RestoredSourceIds)
	{
		RestoreLiveDependentTransform(SourceId);
	}

	/** Registrations first, in request order, so an add-then-remove requested during the resim nets out. */
	TArray<FPendingRegistration> Registrations = MoveTemp(PendingRegistrations);
	PendingRegistrations.Reset();
	for (const FPendingRegistration& Pending : Registrations)
	{
		UObject* Object = Pending.Object.Get();
		if (Pending.Source.IsValid() && (!Pending.bHasObject || Object != nullptr))
		{
			AddSource(Pending.SourceId, Pending.Source.ToSharedRef(), Object);
		}
	}

	TArray<int32> Unregistrations = MoveTemp(PendingUnregistrations);
	PendingUnregistrations.Reset();
	for (const int32 SourceId : Unregistrations)
	{
		RemoveSource(SourceId);
	}
}

void UCadenceStateCacheSubsystem::RemoveSource(int32 SourceId)
{
	/** A render offset must not outlive the registration that ages it. */
	if (FRegisteredSource* Reg = Sources.Find(SourceId))
	{
		ClearVisualOffset(*Reg);
	}

	/** Resolve object before unregistering to drop any queued GT resim (unregistered-source rewind would corrupt its state). */
	if (const TWeakObjectPtr<UObject>* TrackedObject = TrackedObjectsById.Find(SourceId))
	{
		const UObject* RemovedObject = TrackedObject->Get();
		/** A state kept for the payload's copy is the object's newest server transform: applied while the source is still here, so the object does not stay at the write before it. */
		if (const FLeftToPayloadState* Kept = (RemovedObject != nullptr) ? LeftToPayloadStates.Find(TObjectKey<const UObject>(RemovedObject)) : nullptr)
		{
			ApplyKeptStateThroughSource(RemovedObject, *Kept);
			LeftToPayloadStates.Remove(TObjectKey<const UObject>(RemovedObject));
		}
		/**
		 * A correction dropped here never reaches the object,
		 * which keeps its local state until replication delivers that write or a later one.
		 * The frame it landed still counts as received, lifetime not being handled yet,
		 * and goes on ordering later payload copies.
		 */
		if (PendingGTResims.RemoveAll([RemovedObject](const FCadenceGTResimTarget& Target)
		{
			/** Also drops entries whose object already died (Get() == nullptr on both sides). */
			return Target.Object.Get() == RemovedObject;
		}) > 0)
		{
			RebuildPendingGTResimIndex();
		}
	}

	Sources.Remove(SourceId);
	TrackedObjectsById.Remove(SourceId);
	bOrderedSourcesDirty = true;
	for (TMap<TObjectKey<const UObject>, int32>::TIterator It = ObjectToSourceId.CreateIterator(); It; ++It)
	{
		if (It.Value() == SourceId)
		{
			It.RemoveCurrent();
		}
	}
}

bool UCadenceStateCacheSubsystem::IsTracked(const UObject* Object) const
{
	return Object != nullptr && ObjectToSourceId.Contains(TObjectKey<const UObject>(Object));
}

bool UCadenceStateCacheSubsystem::IsTrackedBy(const UObject* Object, const ICadenceStateSource& Source) const
{
	const FRegisteredSource* Reg = Sources.Find(FindSourceIdForObject(Object));
	return Reg != nullptr && Reg->Source.Get() == &Source;
}

UCadenceStateCacheSubsystem::FSourceRing* UCadenceStateCacheSubsystem::FindRing(int32 SourceId)
{
	if (FRegisteredSource* Reg = Sources.Find(SourceId))
	{
		return &Reg->Ring;
	}
	return nullptr;
}

UCadenceStateCacheSubsystem::FStateFrameEntry* UCadenceStateCacheSubsystem::SlotAtOrdinal(FSourceRing& Ring, int64 Ordinal, uint64 Frame)
{
	if (Ordinal == INDEX_NONE || Ring.Slots.IsEmpty())
	{
		return nullptr;
	}
	FStateFrameEntry& Slot = Ring.Slots[Ordinal % static_cast<int64>(Ring.Slots.Num())];
	return (Slot.Frame == Frame) ? &Slot : nullptr;
}

const FCadenceSourceState* UCadenceStateCacheSubsystem::ReadEntry(const FSourceRing& Ring, uint64 Frame) const
{
	const FStateFrameEntry* Slot = FindLandingSlot(Ring, Frame);
	return Slot ? &Slot->State : nullptr;
}

UCadenceStateCacheSubsystem::FStateFrameEntry* UCadenceStateCacheSubsystem::FindSlot(FSourceRing& Ring, uint64 Frame) const
{
	return SlotAtOrdinal(Ring, CapturePoints.FindOrdinal(Frame), Frame);
}

const UCadenceStateCacheSubsystem::FStateFrameEntry* UCadenceStateCacheSubsystem::FindSlot(const FSourceRing& Ring, uint64 Frame) const
{
	return SlotAtOrdinal(const_cast<FSourceRing&>(Ring), CapturePoints.FindOrdinal(Frame), Frame);
}

const UCadenceStateCacheSubsystem::FStateFrameEntry* UCadenceStateCacheSubsystem::FindLandingSlot(const FSourceRing& Ring, uint64 Frame) const
{
	const int64 Ordinal = CapturePoints.FindLandingOrdinal(Frame);
	return (Ordinal != INDEX_NONE) ? SlotAtOrdinal(const_cast<FSourceRing&>(Ring), Ordinal, CapturePoints.PointAt(Ordinal)->Frame) : nullptr;
}

const UCadenceStateCacheSubsystem::FStateFrameEntry* UCadenceStateCacheSubsystem::FindPlaybackSlot(FSourceRing& Ring, uint64 Frame) const
{
	const int64 Ordinal = CapturePoints.FindOrdinal(Frame);
	const FStateFrameEntry* Slot = SlotAtOrdinal(Ring, Ordinal, Frame);
	if (Slot == nullptr || IsLandedSlot(*Slot))
	{
		return Slot;
	}
	/** Nothing in the replay produces this state: the server's latest landed state at or before Frame stands for it, held across the captures it did not land in. */
	for (int64 Earlier = Ordinal - 1; Earlier != INDEX_NONE && Earlier >= CapturePoints.Oldest(); --Earlier)
	{
		const FStateFrameEntry* Landed = SlotAtOrdinal(Ring, Earlier, CapturePoints.PointAt(Earlier)->Frame);
		if (Landed != nullptr && IsLandedSlot(*Landed))
		{
			return Landed;
		}
	}
	return Slot;
}

uint64 UCadenceStateCacheSubsystem::OldestRestorableFrameHeld() const
{
	const uint64 Newest = CapturePoints.NewestFrame();
	return (Newest == TNumericLimits<uint64>::Max()) ? 0 : GetOldestRestorableFrame(Newest);
}

bool UCadenceStateCacheSubsystem::IsPlayedBack(const FRegisteredSource& Reg) const
{
	/** Any predicted write within the held captures makes the source the replay's, the frames it did not write included. */
	return !Reg.Source->HasPredictedWriteSince_GameThread(OldestRestorableFrameHeld());
}

void UCadenceStateCacheSubsystem::WriteSlot(FSourceRing& Ring, uint64 Frame, const FCadenceSourceState& State)
{
	WriteSlotAtOrdinal(Ring, CapturePoints.FindOrdinal(Frame), Frame, State);
}

void UCadenceStateCacheSubsystem::WriteSlotAtOrdinal(FSourceRing& Ring, int64 Ordinal, uint64 Frame, const FCadenceSourceState& State)
{
	WriteSlotAtOrdinal(Ring, Ordinal, Frame, State.Summary, State.Opaque);
}

void UCadenceStateCacheSubsystem::WriteSlotAtOrdinal(FSourceRing& Ring, int64 Ordinal, uint64 Frame, const FCadenceBodyState& Summary, const TArray<uint8>& Opaque)
{
	if (Ordinal == INDEX_NONE)
	{
		return;
	}
	if (Ring.Slots.Num() != CapturePoints.Capacity())
	{
		Ring.Slots.Reset();
		Ring.Slots.SetNum(CapturePoints.Capacity());
	}
	FStateFrameEntry& Slot = Ring.Slots[Ordinal % static_cast<int64>(Ring.Slots.Num())];
	Slot.Frame = Frame;
	Slot.State.Summary = Summary;
	Slot.State.Opaque = Opaque;
	Slot.SummaryProvenance = ECadenceProvenance::Predicted;
	Slot.bSummaryDiverged = false;
	Slot.OpaqueProvenance = ECadenceProvenance::Predicted;
	Slot.PredictedSummary.Reset();
	Slot.PredictedOpaque.Reset();
	Slot.FoldedJudgeOpaque.Reset();
	Slot.bOpaqueMatched = true;
	Slot.AuthoritativeStamp = INDEX_NONE;
	Slot.SummaryServerFrame = INDEX_NONE;
}

void UCadenceStateCacheSubsystem::WriteDependentTransform(FSourceRing& Ring, int64 Ordinal, uint64 Frame, const FCadenceDependentTransform* Dependent)
{
	/** A source that never named a dependent keeps no entries. */
	if (Ordinal == INDEX_NONE || (Dependent == nullptr && Ring.DependentTransforms.IsEmpty()))
	{
		return;
	}
	if (Ring.DependentTransforms.Num() != CapturePoints.Capacity())
	{
		const bool bFirstNamed = Ring.DependentTransforms.IsEmpty();
		Ring.DependentTransforms.Reset();
		Ring.DependentTransforms.SetNum(CapturePoints.Capacity());
		/** The source named none at the captures it holds from before: a replay behind this one hands it that. */
		for (int64 Earlier = CapturePoints.Oldest(); bFirstNamed && Earlier <= CapturePoints.Newest(); ++Earlier)
		{
			const uint64 EarlierFrame = CapturePoints.PointAt(Earlier)->Frame;
			if (SlotAtOrdinal(Ring, Earlier, EarlierFrame) != nullptr)
			{
				Ring.DependentTransforms[Earlier % static_cast<int64>(Ring.DependentTransforms.Num())].Frame = EarlierFrame;
			}
		}
	}
	FDependentTransform& Entry = Ring.DependentTransforms[Ordinal % static_cast<int64>(Ring.DependentTransforms.Num())];
	Entry.Frame = Frame;
	Entry.bNamed = Dependent != nullptr;
	if (Dependent != nullptr)
	{
		static_cast<FCadenceDependentTransform&>(Entry) = *Dependent;
	}
}

const UCadenceStateCacheSubsystem::FDependentTransform* UCadenceStateCacheSubsystem::FindDependentTransform(const FSourceRing& Ring, int64 Ordinal, uint64 Frame)
{
	if (Ordinal == INDEX_NONE || Ring.DependentTransforms.IsEmpty())
	{
		return nullptr;
	}
	const FDependentTransform& Entry = Ring.DependentTransforms[Ordinal % static_cast<int64>(Ring.DependentTransforms.Num())];
	return (Entry.Frame == Frame) ? &Entry : nullptr;
}

void UCadenceStateCacheSubsystem::RestoreDependentTransform(int32 SourceId, int64 Ordinal, uint64 Frame, uint64 LiveSlotFrame)
{
	/** The live slot is the present: the source's own dependent, whatever the newest capture recorded. */
	if (Frame == LiveSlotFrame)
	{
		RestoreLiveDependentTransform(SourceId);
		return;
	}
	FRegisteredSource* Reg = Sources.Find(SourceId);
	if (Reg == nullptr || GCadenceStateCacheRestoreDependentTransforms == 0 || !Reg->Source.IsValid())
	{
		return;
	}
	const FDependentTransform* Recorded = FindDependentTransform(Reg->Ring, Ordinal, Frame);
	if (Recorded == nullptr)
	{
		return;
	}
	Reg->bDependentTransformRestored = true;
	/** Copied before the callout: handing a dependent back can run gameplay that edits the registry. */
	const TSharedPtr<ICadenceStateSource> Source = Reg->Source;
	const bool bNamed = Recorded->bNamed;
	const FCadenceDependentTransform RecordedDependent = *Recorded;
	Source->RestoreDependentTransform_GameThread(bNamed ? &RecordedDependent : nullptr);
}

void UCadenceStateCacheSubsystem::RestoreLiveDependentTransform(int32 SourceId)
{
	FRegisteredSource* Reg = Sources.Find(SourceId);
	if (Reg == nullptr || !Reg->bDependentTransformRestored)
	{
		return;
	}
	Reg->bDependentTransformRestored = false;
	/** Copied before the callout, as in RestoreDependentTransform. */
	const TSharedPtr<ICadenceStateSource> Source = Reg->Source;
	if (Source.IsValid() && Source->IsValid_GameThread())
	{
		Source->RestoreLiveDependentTransform_GameThread();
	}
}

void UCadenceStateCacheSubsystem::MoveDependentTransforms(int32 SourceId, int64 Ordinal)
{
	FRegisteredSource* Reg = Sources.Find(SourceId);
	if (Reg == nullptr || !Reg->Source.IsValid())
	{
		return;
	}
	/** A source that has named no dependent yet named none at every capture it holds: the capture at Ordinal is judged as such. */
	const FDependentTransform* Recorded = nullptr;
	while (!Reg->Ring.DependentTransforms.IsEmpty() && Ordinal <= CapturePoints.Newest())
	{
		Recorded = FindDependentTransform(Reg->Ring, Ordinal, CapturePoints.PointAt(Ordinal)->Frame);
		if (Recorded != nullptr)
		{
			break;
		}
		/** The source was first captured after this capture: its first one is judged. */
		++Ordinal;
	}
	if (Recorded == nullptr && !Reg->Ring.DependentTransforms.IsEmpty())
	{
		return;
	}
	const bool bRecordedNamed = Recorded != nullptr && Recorded->bNamed;
	const uint32 RecordedTag = bRecordedNamed ? Recorded->Tag : 0;
	/** Copied before the callout and the registration looked up again after it: the source's read can register or unregister sources. */
	const TSharedPtr<ICadenceStateSource> Source = Reg->Source;
	FCadenceDependentTransform InPlace;
	const bool bInPlaceNamed = Source->ReadDependentTransform_GameThread(InPlace);
	Reg = Sources.Find(SourceId);
	if (Reg != nullptr && (bInPlaceNamed != bRecordedNamed || (bInPlaceNamed && InPlace.Tag != RecordedTag)))
	{
		for (int64 Later = Ordinal; Later <= CapturePoints.Newest(); ++Later)
		{
			WriteDependentTransform(Reg->Ring, Later, CapturePoints.PointAt(Later)->Frame, bInPlaceNamed ? &InPlace : nullptr);
		}
	}
}

void UCadenceStateCacheSubsystem::ConsumeAuthoritativeDependentChange(const UObject* Object, int32 ServerFrame)
{
	check(IsInGameThread());
	const int32 SourceId = FindSourceIdForObject(Object);
	FRegisteredSource* Reg = (SourceId != INDEX_NONE) ? Sources.Find(SourceId) : nullptr;
	uint64 LocalFrame = 0;
	if (Reg == nullptr || !Reg->Source.IsValid() || !Reg->Source->IsValid_GameThread() || !MapServerFrameToLocal(ServerFrame, LocalFrame))
	{
		return;
	}
	/** A change from before the oldest capture held changed what every one of them is relative to. */
	const int64 Ordinal = IsOlderThanHistory(LocalFrame) ? CapturePoints.Oldest() : CapturePoints.FindLandingOrdinal(LocalFrame);
	UE_CLOGF(GCadenceStateCacheDebugLog != 0, LogCadence, Log, "[statecache] recv %ls sf=%d lf=%llu: a change of what its state is relative to", *GetNameSafe(Object), ServerFrame, (unsigned long long)LocalFrame);
	if (Ordinal != INDEX_NONE)
	{
		MoveDependentTransforms(SourceId, Ordinal);
	}
}

void UCadenceStateCacheSubsystem::WriteSlotSummaryOnly(FSourceRing& Ring, uint64 Frame, const FCadenceBodyState& Summary, ECadenceProvenance Provenance)
{
	WriteSlotSummaryOnlyAtOrdinal(Ring, CapturePoints.FindOrdinal(Frame), Frame, Summary, Provenance);
}

UCadenceStateCacheSubsystem::FStateFrameEntry* UCadenceStateCacheSubsystem::WriteSlotSummaryOnlyAtOrdinal(FSourceRing& Ring, int64 Ordinal, uint64 Frame,
	const FCadenceBodyState& Summary, ECadenceProvenance Provenance)
{
	if (Ordinal == INDEX_NONE)
	{
		return nullptr;
	}
	if (Ring.Slots.Num() != CapturePoints.Capacity())
	{
		LLM_SCOPE_BYTAG(Cadence_StateCache);
		Ring.Slots.Reset();
		Ring.Slots.SetNum(CapturePoints.Capacity());
	}
	FStateFrameEntry& Slot = Ring.Slots[Ordinal % static_cast<int64>(Ring.Slots.Num())];

	/** If slot held a different frame, drop its opaque blob; if this frame, keep the source's own record. */
	if (Slot.Frame != Frame)
	{
		Slot.State.Opaque.Reset();
		Slot.OpaqueProvenance = ECadenceProvenance::Predicted;
		Slot.bOpaqueMatched = true;
		Slot.PredictedSummary.Reset();
		Slot.PredictedOpaque.Reset();
		Slot.FoldedJudgeOpaque.Reset();
		Slot.AuthoritativeStamp = INDEX_NONE;
		Slot.SummaryServerFrame = INDEX_NONE;
		Slot.bSummaryDiverged = false;
		Slot.Frame = Frame;
	}
	else if (Slot.SummaryProvenance == ECadenceProvenance::Predicted && !CapturePoints.IsStaleAt(Ordinal))
	{
		/** A prediction a coalesced resim never recomputed is none to judge the server against: it stays unset. */
		Slot.PredictedSummary = Slot.State.Summary;
	}

	/** The summary takes its new provenance alone: the opaque blob keeps its own. */
	Slot.State.Summary = Summary;
	Slot.SummaryProvenance = Provenance;

	/** A state landing in the provisional capture keeps it: the next frame opens a new one. */
	CapturePoints.CommitAt(Ordinal);
	return &Slot;
}

uint64 UCadenceStateCacheSubsystem::SnapToCaptureFrame(uint64 LocalFrame) const
{
	const int64 Ordinal = CapturePoints.FindLandingOrdinal(LocalFrame);
	return (Ordinal != INDEX_NONE) ? CapturePoints.PointAt(Ordinal)->Frame : LocalFrame;
}

uint64 UCadenceStateCacheSubsystem::FirstBoundaryFrameAfter(uint64 FromFrame, uint64 ToFrame) const
{
	return CapturePoints.FirstBoundaryFrameAfter(FromFrame, ToFrame);
}

uint64 UCadenceStateCacheSubsystem::LastBoundaryFrameAfter(uint64 FromFrame, uint64 ToFrame) const
{
	return CapturePoints.LastBoundaryFrameAfter(FromFrame, ToFrame);
}

uint64 UCadenceStateCacheSubsystem::FirstTimeoutBoundaryFrameAfter(uint64 FromFrame, uint64 ToFrame) const
{
	return CapturePoints.FirstTimeoutBoundaryFrameAfter(FromFrame, ToFrame);
}

bool UCadenceStateCacheSubsystem::IsCaptureStale(uint64 Frame) const
{
	return CapturePoints.IsStaleAt(CapturePoints.FindOrdinal(Frame));
}

uint64 UCadenceStateCacheSubsystem::FreshFrameAtOrBefore(uint64 Frame) const
{
	check(IsInGameThread());
	const int64 Ordinal = FreshOrdinalAtOrBefore(CapturePoints.FindOrdinalAtOrBefore(Frame));
	return (Ordinal != INDEX_NONE) ? CapturePoints.PointAt(Ordinal)->Frame : TNumericLimits<uint64>::Max();
}

void UCadenceStateCacheSubsystem::MarkInputEdgeFrame(uint64 Frame, int32 SourcePlayerId)
{
	check(IsInGameThread());
	/** Only the variable frame's resims coalesce; the fixed tick keeps no marks. */
	if (!UCadenceSubsystem::IsVariableFrame(GetWorld()))
	{
		return;
	}
	FCadenceInputEdgeMarks* Marks = nullptr;
	if (FCadenceFrameMeta* Meta = FrameMetas.Find(Frame))
	{
		Marks = &Meta->InputEdges;
	}
	else
	{
		/** The frame's clock is written at the end of its tick; the mark waits for it. Marks older than the held clocks are dropped first, then the oldest, so the set stays small whatever the clocks hold. */
		if (PendingInputEdges.Num() >= 16)
		{
			const uint64 Oldest = FrameMetas.HasAny() ? FrameMetas.OldestHeld() : 0;
			for (auto It = PendingInputEdges.CreateIterator(); It; ++It)
			{
				if (It->Key < Oldest)
				{
					It.RemoveCurrent();
				}
			}
			while (PendingInputEdges.Num() >= 16)
			{
				uint64 OldestKey = TNumericLimits<uint64>::Max();
				for (const TPair<uint64, FCadenceInputEdgeMarks>& Pair : PendingInputEdges)
				{
					OldestKey = FMath::Min(OldestKey, Pair.Key);
				}
				PendingInputEdges.Remove(OldestKey);
			}
		}
		Marks = &PendingInputEdges.FindOrAdd(Frame);
	}
	if (Marks->Add(SourcePlayerId))
	{
		++Counters.NumInputEdgeBoundaries;
	}
}

uint64 UCadenceStateCacheSubsystem::FirstInputEdgeFrameAfter(uint64 FromFrame, uint64 ToFrame, bool bOwnerResimulated, TConstArrayView<int32> ResimulatedRemoteIds) const
{
	/** An empty range holds no edge; this also keeps FromFrame + 1 from wrapping at the largest frame. */
	if (FromFrame >= ToFrame)
	{
		return TNumericLimits<uint64>::Max();
	}
	for (uint64 Frame = FromFrame + 1; Frame <= ToFrame; ++Frame)
	{
		const FCadenceFrameMeta* Meta = FrameMetas.Find(Frame);
		if (Meta != nullptr && Meta->InputEdges.Cuts(bOwnerResimulated, ResimulatedRemoteIds))
		{
			return Frame;
		}
	}
	return TNumericLimits<uint64>::Max();
}

void UCadenceStateCacheSubsystem::MarkCapturesStale(uint64 FirstFrame, uint64 LastFrame)
{
	check(IsInGameThread());
	for (int64 Ordinal = CapturePoints.FindOrdinalAtOrPast(FirstFrame); Ordinal != INDEX_NONE && Ordinal <= CapturePoints.Newest(); ++Ordinal)
	{
		if (CapturePoints.PointAt(Ordinal)->Frame > LastFrame)
		{
			break;
		}
		Counters.NumBoundaryCapturesMarkedStale += CapturePoints.PointAt(Ordinal)->bResimBoundary ? 1 : 0;
		CapturePoints.MarkStaleAt(Ordinal, true);
	}
}

void UCadenceStateCacheSubsystem::NoteLandingLag(uint64 LandingFrame)
{
	const uint64 Newest = CapturePoints.NewestFrame();
	LandingLagMaxCurrent = FMath::Max(LandingLagMaxCurrent, (Newest > LandingFrame) ? Newest - LandingFrame : 0);
}

int64 UCadenceStateCacheSubsystem::FreshOrdinalAtOrBefore(int64 Ordinal) const
{
	/** A capture a coalesced resim stepped over holds the forward pass's prediction: a resim starts from the recomputed one before it, or nowhere when every older capture is such a one. */
	while (Ordinal != INDEX_NONE && Ordinal >= CapturePoints.Oldest() && CapturePoints.IsStaleAt(Ordinal))
	{
		--Ordinal;
	}
	return (Ordinal != INDEX_NONE && Ordinal >= CapturePoints.Oldest()) ? Ordinal : INDEX_NONE;
}

bool UCadenceStateCacheSubsystem::InterpolatesFoldedCaptures()
{
	return GCadenceResimCoalescingInterpolateFoldedCaptures != 0;
}

FCadenceBodyState UCadenceStateCacheSubsystem::InterpolateBodyState(const FCadenceBodyState& Start, const FCadenceBodyState& End, double Alpha)
{
	const double T = FMath::Clamp(Alpha, 0.0, 1.0);
	FCadenceBodyState Result;
	Result.X = FMath::Lerp(Start.X, End.X, T);
	Result.R = FQuat::Slerp(Start.R, End.R, T);
	Result.S = FMath::Lerp(Start.S, End.S, T);
	Result.V = FMath::Lerp(Start.V, End.V, T);
	Result.W = FMath::Lerp(Start.W, End.W, T);
	Result.bSleeping = Start.bSleeping;
	return Result;
}

void UCadenceStateCacheSubsystem::BeginFoldedGroup(const TArray<UObject*>& Objects, uint64 FirstFrame, uint64 EndCaptureFrame)
{
	check(IsInGameThread());
	FoldedStarts.Reset();
	FoldedPlayedBack.Reset();
	FoldedUnread.Reset();
	FoldedStaleBefore.Reset();
	/** The captures the step will pass over that an earlier step left stale: only a step that accounts for every tracked source in them makes those usable. */
	for (int64 Ordinal = CapturePoints.FindOrdinalAtOrPast(FirstFrame + 1); Ordinal != INDEX_NONE && Ordinal <= CapturePoints.Newest(); ++Ordinal)
	{
		if (CapturePoints.PointAt(Ordinal)->Frame >= EndCaptureFrame)
		{
			break;
		}
		if (CapturePoints.IsStaleAt(Ordinal))
		{
			FoldedStaleBefore.Add(Ordinal);
		}
	}
	const int64 EndOrdinal = KeepsAgreedForwardOpaque() ? CapturePoints.FindOrdinal(EndCaptureFrame) : static_cast<int64>(INDEX_NONE);
	const uint64 OldestRestorable = OldestRestorableFrameHeld();
	for (UObject* Object : Objects)
	{
		const int32 SourceId = FindSourceIdForObject(Object);
		FRegisteredSource* Reg = (SourceId != INDEX_NONE) ? Sources.Find(SourceId) : nullptr;
		if (Reg == nullptr || !Reg->bTracked || !Reg->Source.IsValid() || !Reg->Source->IsValid_GameThread())
		{
			continue;
		}
		/** Held by value: the source's code can edit the registry. */
		const TSharedPtr<ICadenceStateSource> Source = Reg->Source;
		FFoldedStart Start;
		Start.SourceId = SourceId;
		/** Read before the callouts below: what the capture the step ends in holds now, which the recapture replaces. */
		const FStateFrameEntry* EndSlot = (EndOrdinal != INDEX_NONE) ? SlotAtOrdinal(Reg->Ring, EndOrdinal, EndCaptureFrame) : nullptr;
		if (EndSlot != nullptr && EndSlot->OpaqueProvenance == ECadenceProvenance::Predicted)
		{
			Start.ForwardEndOpaque = EndSlot->State.Opaque;
		}
		/** A source the resim plays back keeps its ring as it is, as RecaptureFrame leaves it: nothing of it is interpolated. */
		if (!Source->HasPredictedWriteSince_GameThread(OldestRestorable))
		{
			FoldedPlayedBack.Add(SourceId);
			continue;
		}
		if (Source->ReadState_GameThread(Start.Summary))
		{
			if (GCadenceResimCoalescingInterpolatedOpaque != 0)
			{
				Source->SaveOpaqueState_GameThread(Start.Opaque);
			}
			FoldedStarts.Add(MoveTemp(Start));
		}
		else
		{
			/** Nothing to interpolate from: the source's slots in the captures the step passes over stay what no resim recomputed. */
			FoldedUnread.Add(SourceId);
		}
	}
}

void UCadenceStateCacheSubsystem::InterpolateFoldedCaptures(uint64 FirstFrame, uint64 LastFrame, TFunctionRef<double(uint64)> FrameDtOf)
{
	check(IsInGameThread());
	if ((FoldedStarts.IsEmpty() && FoldedPlayedBack.IsEmpty()) || LastFrame <= FirstFrame)
	{
		FoldedStarts.Reset();
		FoldedPlayedBack.Reset();
		FoldedUnread.Reset();
		FoldedStaleBefore.Reset();
		return;
	}

	/** Each object's state now is the interpolation's end: what the step left, read before the recapture at the group's end restores any server state there. */
	TArray<FCadenceBodyState, TInlineAllocator<16>> Ends;
	TArray<bool, TInlineAllocator<16>> HasEnd;
	Ends.SetNum(FoldedStarts.Num());
	HasEnd.SetNumZeroed(FoldedStarts.Num());
	TArray<TArray<uint8>, TInlineAllocator<16>> EndOpaques;
	TArray<bool, TInlineAllocator<16>> bReproducedForward;
	TArray<bool, TInlineAllocator<16>> bOpaqueUnchanged;
	EndOpaques.SetNum(FoldedStarts.Num());
	bReproducedForward.SetNumZeroed(FoldedStarts.Num());
	bOpaqueUnchanged.SetNumZeroed(FoldedStarts.Num());
	for (int32 Index = 0; Index < FoldedStarts.Num(); ++Index)
	{
		const FFoldedStart& Start = FoldedStarts[Index];
		const FRegisteredSource* Reg = Sources.Find(Start.SourceId);
		if (Reg != nullptr && Reg->bTracked && Reg->Source.IsValid() && Reg->Source->IsValid_GameThread())
		{
			const TSharedPtr<ICadenceStateSource> Source = Reg->Source;
			HasEnd[Index] = Source->ReadState_GameThread(Ends[Index]);
			if (KeepsAgreedForwardOpaque() && HasEnd[Index])
			{
				TArray<uint8>& EndOpaque = EndOpaques[Index];
				Source->SaveOpaqueState_GameThread(EndOpaque);
				/** The forward pass's opaque state stands in between only for a source that entered the step on the forward pass's own state and left it on the state the forward pass had there; a step that changed nothing opaque gives every capture that one state. */
				const bool bEndsOnForwardPass = Start.ForwardEndOpaque.IsSet() && Source->OpaqueStatesMatch_GameThread(*Start.ForwardEndOpaque, EndOpaque);
				bReproducedForward[Index] = bEndsOnForwardPass && !SourcesOffForwardPass.Contains(Start.SourceId);
				bOpaqueUnchanged[Index] = Source->OpaqueStatesMatch_GameThread(Start.Opaque, EndOpaque);
				/** Where this step ended is where the resim's next one starts. */
				if (bEndsOnForwardPass)
				{
					SourcesOffForwardPass.Remove(Start.SourceId);
				}
				else
				{
					SourcesOffForwardPass.Add(Start.SourceId);
				}
			}
		}
	}

	/** Sources the step recomputed without an interpolation for them: one that could not be read at its start, and one that was played back then and has taken a predicted write since. A predicted slot of theirs leaves its capture stale. */
	TArray<int32, TInlineAllocator<8>> Unsettled(FoldedUnread);
	const uint64 OldestRestorable = OldestRestorableFrameHeld();
	for (const int32 SourceId : FoldedPlayedBack)
	{
		const FRegisteredSource* Reg = Sources.Find(SourceId);
		if (Reg != nullptr && Reg->Source.IsValid() && Reg->Source->HasPredictedWriteSince_GameThread(OldestRestorable))
		{
			Unsettled.Add(SourceId);
		}
	}

	/** Tracked sources the step neither interpolates nor plays back, looked for only in the captures that were stale before it. */
	TArray<int32, TInlineAllocator<8>> LeftOut;
	if (!FoldedStaleBefore.IsEmpty())
	{
		TSet<int32, DefaultKeyFuncs<int32>, TInlineSetAllocator<64>> Accounted;
		for (const FFoldedStart& Start : FoldedStarts)
		{
			Accounted.Add(Start.SourceId);
		}
		for (const int32 SourceId : FoldedPlayedBack)
		{
			Accounted.Add(SourceId);
		}
		for (const TPair<int32, FRegisteredSource>& Pair : Sources)
		{
			if (Pair.Value.bTracked && !Accounted.Contains(Pair.Key))
			{
				LeftOut.Add(Pair.Key);
			}
		}
	}

	double TotalSeconds = 0.0;
	for (uint64 Frame = FirstFrame; Frame <= LastFrame; ++Frame)
	{
		TotalSeconds += FMath::Max(FrameDtOf(Frame), 0.0);
	}

	TArray<uint8> InterpolatedOpaque;
	/** A capture at frame K holds the state entering K: the recorded time from the group's start up to K places it between the ends. */
	double ElapsedSeconds = 0.0;
	uint64 ElapsedThroughFrame = FirstFrame;
	for (int64 Ordinal = CapturePoints.FindOrdinalAtOrPast(FirstFrame + 1); Ordinal != INDEX_NONE && Ordinal <= CapturePoints.Newest(); ++Ordinal)
	{
		const uint64 Frame = CapturePoints.PointAt(Ordinal)->Frame;
		if (Frame > LastFrame)
		{
			break;
		}
		for (; ElapsedThroughFrame < Frame; ++ElapsedThroughFrame)
		{
			ElapsedSeconds += FMath::Max(FrameDtOf(ElapsedThroughFrame), 0.0);
		}
		const double Alpha = (TotalSeconds > 0.0) ? ElapsedSeconds / TotalSeconds : 1.0;

		bool bEverySlotSettled = true;
		for (int32 Index = 0; Index < FoldedStarts.Num(); ++Index)
		{
			const FFoldedStart& Start = FoldedStarts[Index];
			FRegisteredSource* Reg = Sources.Find(Start.SourceId);
			if (Reg == nullptr)
			{
				continue;
			}
			FStateFrameEntry* Slot = SlotAtOrdinal(Reg->Ring, Ordinal, Frame);
			if (Slot == nullptr)
			{
				continue;
			}
			/** A channel that holds a landed state stands as the server's; a channel that holds a prediction is the step's to rewrite, whatever the other holds. */
			const bool bSummaryPredicted = Slot->SummaryProvenance == ECadenceProvenance::Predicted;
			const bool bOpaquePredicted = Slot->OpaqueProvenance == ECadenceProvenance::Predicted;
			if (!bSummaryPredicted && !bOpaquePredicted)
			{
				continue;
			}
			if (!HasEnd[Index])
			{
				bEverySlotSettled = false;
				continue;
			}
			bool bTakeStartOpaque = bOpaquePredicted && GCadenceResimCoalescingInterpolatedOpaque == 1;
			if (bOpaquePredicted && KeepsAgreedForwardOpaque() && !bReproducedForward[Index] && Reg->Source.IsValid())
			{
				/** The step did not run on the forward pass's own states: the capture keeps its opaque state only if that is already the step's start or end state while the step changed it. */
				const bool bHoldsAnEnd = Reg->Source->OpaqueStatesMatch_GameThread(Slot->State.Opaque, Start.Opaque) || Reg->Source->OpaqueStatesMatch_GameThread(Slot->State.Opaque, EndOpaques[Index]);
				bTakeStartOpaque = bOpaqueUnchanged[Index] || !bHoldsAnEnd;
			}
			/** Whether the capture took the start or already held the start or end, it is not the prediction at its instant unless the forward pass's state stands; what it holds keeps its discrete values. */
			const TArray<uint8>& KeptOpaque = bTakeStartOpaque ? Start.Opaque : Slot->State.Opaque;
			const bool bBlendsForJudge = bOpaquePredicted && GCadenceResimCoalescingInterpolatedOpaque == 3 && !bReproducedForward[Index] && !bOpaqueUnchanged[Index] && Reg->Source.IsValid() && Reg->Source->InterpolateOpaqueState_GameThread(KeptOpaque, Start.Opaque, EndOpaques[Index], Alpha, InterpolatedOpaque);
			if (bSummaryPredicted && bTakeStartOpaque)
			{
				WriteSlotAtOrdinal(Reg->Ring, Ordinal, Frame, InterpolateBodyState(Start.Summary, Ends[Index], Alpha), Start.Opaque);
			}
			else if (bSummaryPredicted)
			{
				/** The summary alone: the opaque state beside it stays, the forward pass's or the server's. */
				WriteSlotSummaryOnlyAtOrdinal(Reg->Ring, Ordinal, Frame, InterpolateBodyState(Start.Summary, Ends[Index], Alpha), ECadenceProvenance::Predicted);
			}
			else if (bTakeStartOpaque)
			{
				/** The opaque state alone, beside a summary the server landed. */
				Slot->State.Opaque = Start.Opaque;
			}
			if (bOpaquePredicted)
			{
				if (FStateFrameEntry* Written = SlotAtOrdinal(Reg->Ring, Ordinal, Frame))
				{
					if (!bBlendsForJudge)
					{
						Written->FoldedJudgeOpaque.Reset();
					}
					else if (Written->FoldedJudgeOpaque.IsSet())
					{
						Written->FoldedJudgeOpaque.GetValue() = InterpolatedOpaque;
					}
					else
					{
						Written->FoldedJudgeOpaque.Emplace(InterpolatedOpaque);
					}
				}
			}
			Counters.NumSlotsInterpolated += bSummaryPredicted ? 1 : 0;
		}
		for (int32 Index = 0; bEverySlotSettled && Index < Unsettled.Num(); ++Index)
		{
			FRegisteredSource* Reg = Sources.Find(Unsettled[Index]);
			const FStateFrameEntry* Slot = (Reg != nullptr && Reg->bTracked) ? SlotAtOrdinal(Reg->Ring, Ordinal, Frame) : nullptr;
			bEverySlotSettled = Slot == nullptr || (Slot->SummaryProvenance != ECadenceProvenance::Predicted && Slot->OpaqueProvenance != ECadenceProvenance::Predicted);
		}
		/** A capture that was stale before the step stays so while a tracked source the step left out has a slot in it: nothing recomputed that one, as RecaptureFrame judges. */
		if (bEverySlotSettled && FoldedStaleBefore.Contains(Ordinal))
		{
			for (const int32 SourceId : LeftOut)
			{
				FRegisteredSource* Reg = Sources.Find(SourceId);
				if (Reg != nullptr && Reg->bTracked && SlotAtOrdinal(Reg->Ring, Ordinal, Frame) != nullptr)
				{
					bEverySlotSettled = false;
					break;
				}
			}
		}
		/** Usable again only when every slot the step answers for was rewritten or stands as the server's: one that could not be read leaves the capture stale. */
		if (bEverySlotSettled)
		{
			CapturePoints.MarkStaleAt(Ordinal, false);
			++Counters.NumCapturesInterpolated;
		}
	}
	FoldedStarts.Reset();
	FoldedPlayedBack.Reset();
	FoldedUnread.Reset();
	FoldedStaleBefore.Reset();
}

void UCadenceStateCacheSubsystem::BeginCoalescedResim(TConstArrayView<FCadenceGTResimTarget> Targets, uint64 RewindFrame, uint64 HeadFrame, TArray<uint64, TInlineAllocator<8>>& OutNewestLandedFrames)
{
	check(IsInGameThread());
	OutNewestLandedFrames.Reset();
	/** The objects the resim corrects enter it off the forward pass's states: no folded capture keeps their forward opaque state on the strength of where a step ended alone. */
	SourcesOffForwardPass.Reset();
	for (const FCadenceGTResimTarget& Target : Targets)
	{
		if (const int32 SourceId = FindSourceIdForObject(Target.Object.Get()); SourceId != INDEX_NONE)
		{
			SourcesOffForwardPass.Add(SourceId);
		}
	}
	/** The captures past the rewind slot that anything landed in, newest first: a target's newest state can be in no other. */
	TArray<int64, TInlineAllocator<16>> LandedOrdinals;
	for (int64 Ordinal = CapturePoints.FindOrdinalAtOrBefore(HeadFrame); Ordinal != INDEX_NONE && Ordinal >= CapturePoints.Oldest(); --Ordinal)
	{
		const UE::Cadence::FCadenceCaptureRing::FPoint* Point = CapturePoints.PointAt(Ordinal);
		if (Point == nullptr || Point->Frame <= RewindFrame)
		{
			break;
		}
		if (Point->bResimBoundary)
		{
			LandedOrdinals.Add(Ordinal);
		}
	}
	for (const FCadenceGTResimTarget& Target : Targets)
	{
		/** Every landed capture is a cut already: no further target can add one. */
		if (OutNewestLandedFrames.Num() == LandedOrdinals.Num())
		{
			break;
		}
		/** A target queued for a corrected input is left out, though it may stand for landed states of its object too: ending a group before a re-fired object's newest state measured a deeper pull-back for a remote pawn at its release and no gain anywhere, so its states reach it at the rewind slot and at its next landing. */
		FRegisteredSource* Reg = Target.bReplaysInput ? nullptr : FindSource(Target.Object.Get());
		if (Reg == nullptr)
		{
			continue;
		}
		bool bSummaryFound = false;
		bool bOpaqueFound = false;
		for (const int64 Ordinal : LandedOrdinals)
		{
			const uint64 Frame = CapturePoints.PointAt(Ordinal)->Frame;
			const FStateFrameEntry* Slot = SlotAtOrdinal(Reg->Ring, Ordinal, Frame);
			if (Slot == nullptr)
			{
				continue;
			}
			const bool bSummary = Slot->SummaryProvenance != ECadenceProvenance::Predicted;
			const bool bOpaque = Slot->OpaqueProvenance != ECadenceProvenance::Predicted;
			if ((bSummary && !bSummaryFound) || (bOpaque && !bOpaqueFound))
			{
				OutNewestLandedFrames.AddUnique(Frame);
			}
			bSummaryFound |= bSummary;
			bOpaqueFound |= bOpaque;
			if (bSummaryFound && bOpaqueFound)
			{
				break;
			}
		}
	}
	OutNewestLandedFrames.Sort();
}

int32 UCadenceStateCacheSubsystem::FindSourceIdForObject(const UObject* Object) const
{
	if (Object == nullptr)
	{
		return INDEX_NONE;
	}
	const int32* SourceId = ObjectToSourceId.Find(TObjectKey<const UObject>(Object));
	return SourceId ? *SourceId : INDEX_NONE;
}

UCadenceStateCacheSubsystem::FRegisteredSource* UCadenceStateCacheSubsystem::FindSource(const UObject* Object)
{
	const int32 SourceId = FindSourceIdForObject(Object);
	if (SourceId == INDEX_NONE || !TrackedObjectsById.Contains(SourceId))
	{
		return nullptr;
	}
	FRegisteredSource* Reg = Sources.Find(SourceId);
	return (Reg != nullptr && Reg->Source.IsValid() && Reg->Source->IsValid_GameThread()) ? Reg : nullptr;
}

const TArray<UCadenceStateCacheSubsystem::FOrderedSource>& UCadenceStateCacheSubsystem::GetOrderedSources()
{
	/** The depths are read again every time, a source can be re-parented at runtime; the sort runs only when the registry changed or two neighbours swapped. */
	bool bOrdered = !bOrderedSourcesDirty;
	int32 PreviousDepth = TNumericLimits<int32>::Min();
	for (int32 Index = 0; bOrdered && Index < OrderedSources.Num(); ++Index)
	{
		FOrderedSource& Entry = OrderedSources[Index];
		const FRegisteredSource* Reg = Sources.Find(Entry.SourceId);
		if (Reg == nullptr || !Reg->Source.IsValid())
		{
			bOrdered = false;
			break;
		}
		Entry.Depth = Reg->Source->GetAttachmentDepth_GameThread();
		bOrdered = Entry.Depth >= PreviousDepth;
		PreviousDepth = Entry.Depth;
	}
	if (bOrdered)
	{
		return OrderedSources;
	}

	OrderedSources.Reset(TrackedObjectsById.Num());
	for (const TPair<int32, TWeakObjectPtr<UObject>>& Pair : TrackedObjectsById)
	{
		const FRegisteredSource* Reg = Sources.Find(Pair.Key);
		if (Pair.Value.IsValid() && Reg != nullptr && Reg->Source.IsValid())
		{
			FOrderedSource& Entry = OrderedSources.AddDefaulted_GetRef();
			Entry.Object = Pair.Value;
			Entry.SourceId = Pair.Key;
			Entry.Depth = Reg->Source->GetAttachmentDepth_GameThread();
		}
	}
	/** Parents before children: a child restores against a parent state about to change otherwise; registration order keeps it stable. */
	Algo::Sort(OrderedSources, [](const FOrderedSource& A, const FOrderedSource& B)
	{
		if (A.Depth != B.Depth)
		{
			return A.Depth < B.Depth;
		}
		return A.SourceId < B.SourceId;
	});
	bOrderedSourcesDirty = false;
	return OrderedSources;
}

void UCadenceStateCacheSubsystem::QueueGTResim(UObject* Object, uint64 LocalFrame, bool bReplaysInput, bool bLandsLater)
{
	FCadenceGTResimTarget Target;
	Target.Object = Object;
	Target.LocalFrame = LocalFrame;
	Target.bReplaysInput = bReplaysInput;
	Target.bLandsLater = bLandsLater;
	QueueGTResim(Target);
}

void UCadenceStateCacheSubsystem::QueueGTResim(const FCadenceGTResimTarget& Target)
{
	/** Coalesce per object onto EARLIEST diverged frame: ONE replay from oldest divergence; later server states are not lost, they already sit in their slots. */
	const UObject* Object = Target.Object.Get();
	const TObjectKey<const UObject> Key(Object);
	const int32* Index = PendingGTResimIndex.Find(Key);
	if (Index != nullptr && PendingGTResims.IsValidIndex(*Index) && PendingGTResims[*Index].Object.Get() == Object)
	{
		FCadenceGTResimTarget& Existing = PendingGTResims[*Index];
		/** A second landing at another frame merges onto the earliest and stays judgeable by the aligned skip: forcing a full resim across a hitch frame instead measured worse than the skip (note 55 section 9); a per-landing threshold flag for the skip judge is the follow-up. */
		Existing.LocalFrame = FMath::Min(Existing.LocalFrame, Target.LocalFrame);
		Existing.bReplaysInput |= Target.bReplaysInput;
		Existing.bLandsLater |= Target.bLandsLater;
		/** A request with a state behind it makes the merged one correct at the head when it ages out. */
		Existing.bRecordsCaptures &= Target.bRecordsCaptures;
		return;
	}

	LLM_SCOPE_BYTAG(Cadence_StateCache);
	PendingGTResimIndex.Add(Key, PendingGTResims.Num());
	PendingGTResims.Add(Target);
}

void UCadenceStateCacheSubsystem::RebuildPendingGTResimIndex()
{
	PendingGTResimIndex.Reset();
	for (int32 Index = 0; Index < PendingGTResims.Num(); ++Index)
	{
		if (const UObject* Object = PendingGTResims[Index].Object.Get())
		{
			PendingGTResimIndex.Add(TObjectKey<const UObject>(Object), Index);
		}
	}
}

void UCadenceStateCacheSubsystem::CaptureFrame(uint64 CadenceFrame, double SlotInstantSeconds)
{
	LLM_SCOPE_BYTAG(Cadence_StateCache);
	check(IsInGameThread());
	/** Before the capture opens, as a state received between two frames lands. */
	LandStatesThePayloadLeftOut();
	UE::Cadence::FCadencePerfScope CaptureScope(PerfCounters, UE::Cadence::EPerfPhase::Capture);

	/** The capture point first: the provisional one while the spacing since the last committed capture has not passed, a new one after; every source then writes its slot at that ordinal. */
	if (CapturePoints.Capacity() != GetRingCapacity())
	{
		CapturePoints.Reset(GetRingCapacity(), CachedCaptureSpacingSeconds);
	}
	const int64 CaptureOrdinal = CapturePoints.Open(CadenceFrame, SlotInstantSeconds);
	/** The landing lag windows turn over every 64 frames, the estimate the larger of the two; a frame number going back starts them over. */
	if (CadenceFrame >= LandingLagWindowStartFrame + 64 || CadenceFrame < LandingLagWindowStartFrame)
	{
		LandingLagMaxPrevious = (CadenceFrame < LandingLagWindowStartFrame) ? 0 : LandingLagMaxCurrent;
		LandingLagMaxCurrent = 0;
		LandingLagWindowStartFrame = CadenceFrame;
	}

	/** The record of the newest frames received outlives tracking, so dead objects leave it on a slow cadence. */
	if ((CadenceFrame % 512) == 0)
	{
		for (TMap<TObjectKey<const UObject>, FCadenceReceivedFrame>::TIterator It(NewestReceivedServerFrame); It; ++It)
		{
			if (It.Key().ResolveObjectPtr() == nullptr)
			{
				It.RemoveCurrent();
			}
		}
	}

	const bool bLog = GCadenceStateCacheDebugLog != 0;
	int32 NumCaptured = 0;

	/** Ids snapshotted and each slot looked up again after the callouts: a source callout may register or unregister sources, which moves or frees the slot. */
	TArray<int32>& SourceIds = SourceIdsScratch;
	Sources.GenerateKeyArray(SourceIds);
	for (const int32 SourceId : SourceIds)
	{
		FRegisteredSource* Reg = Sources.Find(SourceId);
		if (Reg == nullptr || !Reg->Source.IsValid())
		{
			continue;
		}

		const TSharedPtr<ICadenceStateSource> Source = Reg->Source;
		if (!Source->IsValid_GameThread())
		{
			continue;
		}

		/** Sources attach at runtime, so check per-capture: attached frames corrupt rewind by conflating parent and source motion. */
		if (Reg->bTracked)
		{
			const bool bAttached = Source->IsAttached_GameThread();
			/** The callout may have edited the registry. */
			Reg = Sources.Find(SourceId);
			if (Reg == nullptr)
			{
				continue;
			}
			if (bAttached != Reg->bSkippedForAttachment)
			{
				Reg->bSkippedForAttachment = bAttached;
				UE_CADENCE_LOG(Warning, "[statecache] '%ls' %ls tracking: it %ls attached to a parent it is not rewound with.",
					*Source->GetDebugName(),
					bAttached ? TEXT("DROPPED OUT OF") : TEXT("RESUMED"),
					bAttached ? TEXT("became") : TEXT("is no longer"));
			}
			if (bAttached)
			{
				continue;
			}
		}

		/** A fresh state for each read: a source that writes no scale or velocity must not keep the previous source's. */
		ScratchSummary = FCadenceBodyState();
		if (!Source->ReadState_GameThread(ScratchSummary))
		{
			continue;
		}

		/** Source's own state alongside summary; empty for transform-only sources (default, no allocation). */
		ScratchOpaque.Reset();
		Source->SaveOpaqueState_GameThread(ScratchOpaque);

		/** What the state is relative to, for a source that names it: a replay hands it back with this capture. */
		FCadenceDependentTransform Dependent;
		const bool bNamesDependent = Source->ReadDependentTransform_GameThread(Dependent);

		/** Looked up again: the source's callouts may have registered or unregistered sources, which moves or frees the slot. */
		if (FRegisteredSource* Current = Sources.Find(SourceId))
		{
			WriteSlotAtOrdinal(Current->Ring, CaptureOrdinal, CadenceFrame, ScratchSummary, ScratchOpaque);
			WriteDependentTransform(Current->Ring, CaptureOrdinal, CadenceFrame, bNamesDependent ? &Dependent : nullptr);
			++NumCaptured;
		}
	}

	if (bLog && NumCaptured > 0)
	{
		UE_CADENCE_LOG(Verbose, "[statecache] captured %d source(s) @ frame %llu", NumCaptured, CadenceFrame);
	}
}

namespace
{
	/** The steps from stamp From to stamp To on the server's clock, fractions included. */
	double StampStepsFromTo(int64 From, int64 To)
	{
		int64 FromStep = 0;
		double FromFraction = 0.0;
		int64 ToStep = 0;
		double ToFraction = 0.0;
		UCadenceSubsystem::DecodeStamp(From, FromStep, FromFraction);
		UCadenceSubsystem::DecodeStamp(To, ToStep, ToFraction);
		return static_cast<double>(ToStep - FromStep) + ToFraction - FromFraction;
	}

	/** The server steps between two landings' stamps, one at least, and one where either is unstamped: the scale of a per-step move. */
	double StepsBetweenLandings(int64 StampA, int64 StampB)
	{
		return (StampA == INDEX_NONE || StampB == INDEX_NONE) ? 1.0 : FMath::Max(1.0, FMath::Abs(StampStepsFromTo(StampA, StampB)));
	}

	/** The distances between a held state and an arriving one, each in the unit its threshold is in. */
	struct FStateDivergence
	{
		double PosErrCm = 0.0;
		double RotErrDeg = 0.0;
		double ScaleErr = 0.0;
		double LinVelErr = 0.0;
		double AngVelErrDeg = 0.0;
	};

	/**
	 * Whether Arrived differs from Held past the state cache's thresholds,
	 * on the fields the source is judged on (ComparedFields) that the channel carried:
	 * a source is not judged on data nobody sent.
	 * The distances measured come back in OutDivergence either way.
	 */
	bool DivergesPastThresholds(const FCadenceBodyState& Held, const FCadenceBodyState& Arrived, bool bScaleCarried, bool bLinearVelocityCarried, bool bAngularVelocityCarried, ECadenceStateFields ComparedFields, FStateDivergence& OutDivergence)
	{
		OutDivergence.PosErrCm = FVector::Dist(Held.X, Arrived.X);
		OutDivergence.RotErrDeg = FMath::RadiansToDegrees(Held.R.AngularDistance(Arrived.R));
		OutDivergence.ScaleErr = (Held.S - Arrived.S).GetAbsMax();
		OutDivergence.LinVelErr = FVector::Dist(Held.V, Arrived.V);
		OutDivergence.AngVelErrDeg = FVector::Dist(Held.W, Arrived.W) * RadToDeg;
		return (EnumHasAnyFlags(ComparedFields, ECadenceStateFields::Position) && OutDivergence.PosErrCm > GCadenceStatePosThreshold)
			|| (EnumHasAnyFlags(ComparedFields, ECadenceStateFields::Rotation) && OutDivergence.RotErrDeg > GCadenceStateRotThreshold)
			|| (bScaleCarried && EnumHasAnyFlags(ComparedFields, ECadenceStateFields::Scale) && OutDivergence.ScaleErr > GCadenceStateScaleThreshold)
			|| (bLinearVelocityCarried && EnumHasAnyFlags(ComparedFields, ECadenceStateFields::LinearVelocity) && OutDivergence.LinVelErr > GCadenceStateLinVelThreshold)
			|| (bAngularVelocityCarried && EnumHasAnyFlags(ComparedFields, ECadenceStateFields::AngularVelocity) && OutDivergence.AngVelErrDeg > GCadenceStateAngVelThreshold);
	}
}

bool UCadenceStateCacheSubsystem::TryConsumeAuthoritativeState(const UObject* Object, int32 ServerFrame, const FVector& Location, const FQuat& Rotation,
	const FVector* Scale, const FVector* LinearVelocity, const FVector* AngularVelocity, const bool* bSleeping, IReplicatedMovementHandler::EChannel Channel)
{
	const ECadenceProvenance Provenance = (Channel == IReplicatedMovementHandler::EChannel::Payload) ? ECadenceProvenance::Payload : ECadenceProvenance::Replication;
	return ConsumeAuthoritativeState(Object, ServerFrame, Location, Rotation, Scale, LinearVelocity, AngularVelocity, bSleeping, Provenance);
}

bool UCadenceStateCacheSubsystem::ConsumeAuthoritativeState(const UObject* Object, int32 ServerFrame, const FVector& Location, const FQuat& Rotation,
	const FVector* Scale, const FVector* LinearVelocity, const FVector* AngularVelocity, const bool* bSleeping, ECadenceProvenance Provenance)
{
	check(IsInGameThread());
	UE::Cadence::FCadencePerfScope ReceiveScope(PerfCounters, UE::Cadence::EPerfPhase::Receive);

	if (Object == nullptr)
	{
		return false;
	}

	/** Unstamped packets (ServerFrame <= 0) cannot be mapped to history; stock path must handle them. */
	if (ServerFrame <= 0)
	{
		UE_CLOGF(GCadenceStateCacheDebugLog != 0, LogCadence, Log, "[statecache] recv %ls unstamped: the stock path applies it", *GetNameSafe(Object));
		return false;
	}

	/** A payload copy marks the payload stream's position, whichever object it is for. */
	if (Provenance == ECadenceProvenance::Payload)
	{
		NotePayloadServerFrame(ServerFrame);
	}

	const bool bLog = GCadenceStateCacheDebugLog != 0;

	/**
	 * A payload copy or a push older than a frame the object already holds arrived late,
	 * as a stalled <predicts> payload delivers one behind the Iris update of a later write.
	 * Where a slot judges the arrival, an earlier slot takes it as history and a slot holding a newer write drops it.
	 * Where none can, it is dropped, so it never moves the object past the newer value.
	 * Replication is never such a copy: it sends the newest state and its packets apply in order,
	 * so a lower stamp than a payload's is the same write, the payload's stamp being the frame of its pass.
	 * A frame counts once the object holds its state, landed here or applied by the caller of a declined one.
	 * A declined state the caller drops leaves no mark.
	 * Recorded whatever the replication switch says: an ordering fact, not a history one.
	 */
	const TObjectKey<const UObject> Key(Object);
	/** A replicated state kept for the payload's copy is done once that copy, or any newer state, arrives; a newer replicated write arriving first lands the kept one now, one frame late rather than lost, and takes its place in the wait. */
	if (!bLandingLeftToPayloadState)
	{
		if (const FLeftToPayloadState* Kept = LeftToPayloadStates.Find(Key))
		{
			if (Provenance == ECadenceProvenance::Replication && ServerFrame > Kept->ServerFrame)
			{
				const FLeftToPayloadState Landing = *Kept;
				LeftToPayloadStates.Remove(Key);
				LandKeptState(Object, Landing);
			}
			else if (ServerFrame > Kept->ServerFrame || (ServerFrame == Kept->ServerFrame && Provenance != ECadenceProvenance::Replication))
			{
				LeftToPayloadStates.Remove(Key);
			}
		}
	}
	const FCadenceReceivedFrame* NewestReceived = NewestReceivedServerFrame.Find(Key);
	const FCadenceReceivedFrame HeldReceived = NewestReceived ? *NewestReceived : FCadenceReceivedFrame();
	const int32 NewestReceivedFrame = HeldReceived.ServerFrame;
	/**
	 * A payload copy of the frame replication already delivered is behind it.
	 * Replication reads a frame's last state and sends again when that changes.
	 */
	const bool bBehindReplication = Provenance == ECadenceProvenance::Payload && HeldReceived.Provenance == ECadenceProvenance::Replication
		&& ServerFrame == NewestReceivedFrame;
	const bool bOlderThanReceived = Provenance != ECadenceProvenance::Replication && NewestReceivedFrame != INDEX_NONE
		&& (ServerFrame < NewestReceivedFrame || bBehindReplication);
	auto NoteReceived = [this, Key, ServerFrame, Provenance]()
	{
		FCadenceReceivedFrame& Newest = NewestReceivedServerFrame.FindOrAdd(Key);
		/** At an equal frame replication's copy is the one the object ends on, so the record takes its name. */
		if (ServerFrame > Newest.ServerFrame || (ServerFrame == Newest.ServerFrame && Provenance == ECadenceProvenance::Replication))
		{
			Newest.ServerFrame = ServerFrame;
			Newest.Provenance = Provenance;
		}
	};
	auto Decline = [&NoteReceived, Provenance]()
	{
		if (Provenance != ECadenceProvenance::StatePush)
		{
			NoteReceived();
		}
		return false;
	};
	auto DropOlder = [this, Object, ServerFrame, bLog](const TCHAR* Where, int32 NewerFrame)
	{
		UE_CLOGF(bLog, LogCadence, Log, "[statecache] recv %ls sf=%d: behind frame %d, dropped: %ls", *GetNameSafe(Object), ServerFrame, NewerFrame, Where);
		if (UE::Cadence::Reports::IsEnabled())
		{
			FCadenceCorrectionReport Older;
			Older.World = GetWorld();
			Older.Object = Object;
			Older.ServerFrame = ServerFrame;
			Older.Dropped = ECadenceDroppedArrival::Older;
			UE::Cadence::Reports::BroadcastCorrection(Older);
		}
		return true;
	};

	if (GCadenceStateReplicationEnable == 0)
	{
		return bOlderThanReceived ? DropOlder(TEXT("state replication off"), NewestReceivedFrame) : Decline();
	}

	const int32 SourceId = FindSourceIdForObject(Object);
	FRegisteredSource* Reg = (SourceId != INDEX_NONE) ? Sources.Find(SourceId) : nullptr;
	if (Reg == nullptr || !Reg->Source.IsValid())
	{
		return bOlderThanReceived ? DropOlder(TEXT("untracked"), NewestReceivedFrame) : Decline();
	}

	/** An invalid or attached source is never rewound, so claiming its state would swallow the correction. */
	if (!Reg->Source->IsValid_GameThread() || Reg->Source->IsAttached_GameThread())
	{
		UE_CLOGF(bLog, LogCadence, Log, "[statecache] recv %ls sf=%d: source invalid or attached, the stock path applies it", *GetNameSafe(Object), ServerFrame);
		return bOlderThanReceived ? DropOlder(TEXT("source invalid or attached"), NewestReceivedFrame) : Decline();
	}

	/** Suppression requires a correction: the GT resim that would apply it must be running. */
	const TWeakObjectPtr<UObject>* TrackedObject = TrackedObjectsById.Find(SourceId);
	if (TrackedObject == nullptr || !UCadenceSubsystem::IsGameThreadResimEnabled())
	{
		UE_CLOGF(bLog, LogCadence, Log, "[statecache] recv %ls sf=%d: not tracked or GT resim disabled, the stock path applies it", *GetNameSafe(Object), ServerFrame);
		return bOlderThanReceived ? DropOlder(TEXT("not tracked or GT resim off"), NewestReceivedFrame) : Decline();
	}


	/** No mapping yet (offset unassigned, or a frame before this client's history): stock handles it. */
	uint64 LocalFrame = 0;
	if (!MapServerFrameToLocal(ServerFrame, LocalFrame))
	{
		UE_CLOGF(bLog, LogCadence, Log, "[statecache] recv %ls sf=%d: no frame mapping yet, deferring to the stock path", *GetNameSafe(Object), ServerFrame);
		return bOlderThanReceived ? DropOlder(TEXT("no frame mapping"), NewestReceivedFrame) : Decline();
	}

	/** A replicated transform of a predicted object whose summary also travels along the <predicts> payload is left to the payload's copy of the write while the payload stream is a few steps short of its frame at most: that copy lands with the vars the transform was written from, so one slot holds the whole state and the alignment step integrates it once. */
	if (Provenance == ECadenceProvenance::Replication && GCadenceTransformWaitsForPayloadSteps > 0.0f && Reg->bArrivesAlongPayload && !bLandingLeftToPayloadState
		&& NewestPayloadServerFrame != INDEX_NONE && ServerFrame > NewestPayloadServerFrame && UCadenceSubsystem::IsVariableFrame(GetWorld()) && !IsPlayedBack(*Reg))
	{
		if (StampStepsFromTo(NewestPayloadServerFrame, ServerFrame) <= static_cast<double>(GCadenceTransformWaitsForPayloadSteps))
		{
			UE_CLOGF(bLog, LogCadence, Log, "[statecache] recv %ls sf=%d: left to the payload copy, the payload stream is at sf=%d", *GetNameSafe(Object), ServerFrame, NewestPayloadServerFrame);
			++Counters.NumReplicationLeftToPayload;
			/** Kept, not dropped: a write the payload never carries, a move made outside <predicts> code, lands after all once the payload has passed its frame. */
			LLM_SCOPE_BYTAG(Cadence_StateCache);
			FLeftToPayloadState& Kept = LeftToPayloadStates.FindOrAdd(Key);
			Kept.ServerFrame = ServerFrame;
			Kept.Location = Location;
			Kept.Rotation = Rotation;
			Kept.Scale = (Scale != nullptr) ? TOptional<FVector>(*Scale) : TOptional<FVector>();
			Kept.LinearVelocity = (LinearVelocity != nullptr) ? TOptional<FVector>(*LinearVelocity) : TOptional<FVector>();
			Kept.AngularVelocity = (AngularVelocity != nullptr) ? TOptional<FVector>(*AngularVelocity) : TOptional<FVector>();
			Kept.bSleeping = (bSleeping != nullptr) ? TOptional<bool>(*bSleeping) : TOptional<bool>();
			const UWorld* KeptWorld = GetWorld();
			Kept.KeptAtSeconds = (KeptWorld != nullptr) ? KeptWorld->GetTimeSeconds() : 0.0;
			if (UE::Cadence::Reports::IsEnabled())
			{
				FCadenceCorrectionReport Left;
				Left.World = GetWorld();
				Left.Object = Object;
				Left.ServerFrame = ServerFrame;
				Left.Dropped = ECadenceDroppedArrival::LeftToPayload;
				UE::Cadence::Reports::BroadcastCorrection(Left);
			}
			return true;
		}
	}

	/**
	 * The fields the source is judged on, and the state the channel carried,
	 * the fields it left out taken from the state it is held against.
	 */
	const ECadenceStateFields ComparedFields = Reg->Source->GetComparedFields();
	auto ArrivedOver = [&Location, &Rotation, Scale, LinearVelocity, AngularVelocity, bSleeping](const FCadenceBodyState& Held)
	{
		FCadenceBodyState Arrived = Held;
		Arrived.X = Location;
		Arrived.R = Rotation;
		Arrived.S = Scale ? *Scale : Held.S;
		Arrived.V = LinearVelocity ? *LinearVelocity : Held.V;
		Arrived.W = AngularVelocity ? *AngularVelocity : Held.W;
		Arrived.bSleeping = bSleeping ? *bSleeping : Held.bSleeping;
		return Arrived;
	};

	/** A frame between two captures lands in the capture after it; the alignment step bridges the rest. */
	const int64 Ordinal = CapturePoints.FindLandingOrdinal(LocalFrame);
	if (Ordinal != INDEX_NONE)
	{
		LocalFrame = CapturePoints.PointAt(Ordinal)->Frame;
	}
	else if (IsOlderThanHistory(LocalFrame))
	{
		if (bOlderThanReceived)
		{
			return DropOlder(TEXT("older than the history"), NewestReceivedFrame);
		}
		/** Older than every held capture: nothing to compare with or rewind to, so the head takes it as the newest real state, as an aged-out correction does; what the server left out keeps the last real value, or the head's own prediction before any real state. */
		const FStateFrameEntry* HeadSlot = FindSlot(Reg->Ring, CapturePoints.NewestFrame());
		const FCadenceBodyState Real = ArrivedOver(Reg->LastRealSummary.IsSet() ? Reg->LastRealSummary.GetValue() : ((HeadSlot != nullptr) ? HeadSlot->State.Summary : FCadenceBodyState()));
		if (!CorrectPastHistory(SourceId, *Reg, LocalFrame, ServerFrame, &Real, TConstArrayView<uint8>()))
		{
			return Decline();
		}
		NoteReceived();
		return true;
	}
	/**
	 * A source nothing in the replay writes: the stock path applies what lands,
	 * so a repeat the head never saw is declined, not claimed.
	 */
	const bool bPlayedBack = IsPlayedBack(*Reg);
	/**
	 * The slot already holds a real state of this instant.
	 * From a newer write: this arrival is an older write of the same instant,
	 * dropped whatever it says, the slot keeping the later one.
	 * From the same write's frame, one the compare cannot tell from this:
	 * the same server write arriving a second time, as a transform a <predicts> handler wrote does
	 * once through the Verse payload and once through Iris
	 * when the write was made in the last step before the replication pass.
	 * A write from an earlier catch-up step, or a pass delayed by Verse.Predicts.ReplicationDelaySeconds,
	 * gives the payload a later frame than Iris's stamp, and that copy lands in its own slot and is judged there.
	 * The stamp alone is not the write: two writes in one frame reach a client under one stamp
	 * when the server runs more engine frames than Cadence frames,
	 * and a second the compare tells from the first must land,
	 * unless it is a payload copy of a frame replication already holds.
	 * Nothing new here for the history or the head, and no arrival to count:
	 * claimed on a predicted source, so the stock path leaves the object where it is.
	 * The reports channel names the repeat.
	 */
	FStateFrameEntry* LandedSlot = SlotAtOrdinal(Reg->Ring, Ordinal, LocalFrame);
	const bool bSlotHoldsReal = LandedSlot != nullptr && IsLandedSlot(*LandedSlot) && LandedSlot->SummaryServerFrame != INDEX_NONE;
	if (bSlotHoldsReal && LandedSlot->SummaryServerFrame > ServerFrame)
	{
		/** On a source nothing predicts the slot's state may be a keyframe's the head never saw: the record decides there. */
		if (!bPlayedBack || bOlderThanReceived)
		{
			return DropOlder(TEXT("a newer write holds the slot"), LandedSlot->SummaryServerFrame);
		}
	}
	FStateDivergence RepeatDivergence;
	if (bSlotHoldsReal && LandedSlot->SummaryServerFrame == ServerFrame
		&& !DivergesPastThresholds(LandedSlot->State.Summary, ArrivedOver(LandedSlot->State.Summary), Scale != nullptr, LinearVelocity != nullptr, AngularVelocity != nullptr, ComparedFields, RepeatDivergence))
	{
		/**
		 * Replication repeating a landed state takes the frame over, in the slot and in the record,
		 * so a later payload copy is behind.
		 */
		if (Provenance == ECadenceProvenance::Replication)
		{
			LandedSlot->SummaryProvenance = ECadenceProvenance::Replication;
			FCadenceReceivedFrame* Received = NewestReceivedServerFrame.Find(Key);
			if (Received != nullptr && Received->ServerFrame == ServerFrame)
			{
				Received->Provenance = ECadenceProvenance::Replication;
			}
		}
		/** The payload carries this source's summary: from here its replicated copies may wait for the payload's. */
		if (Provenance == ECadenceProvenance::Payload)
		{
			Reg->bArrivesAlongPayload = true;
		}
		UE_CLOGF(bLog, LogCadence, Log, "[statecache] recv %ls sf=%d lf=%llu: a real state of frame %d already holds the slot: a repeat", *GetNameSafe(Object), ServerFrame, (unsigned long long)LocalFrame, LandedSlot->SummaryServerFrame);
		if (UE::Cadence::Reports::IsEnabled())
		{
			FCadenceCorrectionReport Repeat;
			Repeat.World = GetWorld();
			Repeat.Object = Object;
			Repeat.LocalFrame = LocalFrame;
			Repeat.ServerFrame = ServerFrame;
			Repeat.Dropped = ECadenceDroppedArrival::Repeat;
			UE::Cadence::Reports::BroadcastCorrection(Repeat);
		}
		/**
		 * On a source nothing predicts the head may not hold it yet,
		 * a keyframe having landed it without applying anything.
		 * Declined, so the stock path applies it, unless it is older than a frame the object holds.
		 */
		if (bPlayedBack)
		{
			return bOlderThanReceived ? true : Decline();
		}
		return true;
	}
	/**
	 * A payload copy of the frame replication delivered is behind it,
	 * whatever it says: dropped before it can replace that state.
	 * The record knows the copy the stock path applied, the slot the one that landed here.
	 */
	const bool bSlotHoldsReplication = bSlotHoldsReal && LandedSlot->SummaryServerFrame == ServerFrame
		&& LandedSlot->SummaryProvenance == ECadenceProvenance::Replication;
	if (bBehindReplication || (Provenance == ECadenceProvenance::Payload && bSlotHoldsReplication))
	{
		return DropOlder(TEXT("replication holds the frame"), ServerFrame);
	}
	/**
	 * No slot of this instant to judge it against:
	 * an arrival older than the newest frame received is dropped before anything notes it.
	 */
	if (bOlderThanReceived && LandedSlot == nullptr)
	{
		return DropOlder(TEXT("no cached prediction"), NewestReceivedFrame);
	}
	/** The payload carries this source's summary: from here its replicated copies may wait for the payload's, whichever copy of a write came first. */
	if (Provenance == ECadenceProvenance::Payload)
	{
		Reg->bArrivesAlongPayload = true;
	}
	NoteAuthoritativeStamp(LocalFrame, ServerFrame);
	const uint64 OldestClearedTimeoutCorrection = NoteRealArrival(*Reg, LocalFrame, /*bOpaque*/ false);
	const bool bClearedTimeoutCorrection = OldestClearedTimeoutCorrection != TNumericLimits<uint64>::Max();

	const FStateFrameEntry* PredictedSlot = SlotAtOrdinal(Reg->Ring, Ordinal, LocalFrame);
	const FCadenceSourceState* PredictedEntry = PredictedSlot ? &PredictedSlot->State : nullptr;
	if (PredictedEntry == nullptr)
	{
		/** No cached prediction (warm-up or evicted): do not suppress; stock path snaps (visible correction, not drift). The state is still the newest real one a later silence is judged against. */
		if (Reg->LastRealSummaryFrame == TNumericLimits<uint64>::Max() || LocalFrame >= Reg->LastRealSummaryFrame)
		{
			Reg->LastRealSummary = ArrivedOver(Reg->LastRealSummary.Get(FCadenceBodyState()));
			Reg->LastRealSummaryFrame = LocalFrame;
		}
		/** A timeout correction this state cleared had moved the object onto the baseline; with no slot of this frame to resim from, the resim starts at the oldest restored prediction. */
		if (bClearedTimeoutCorrection)
		{
			if (UObject* Tracked = TrackedObject->Get())
			{
				QueueGTResim(Tracked, OldestClearedTimeoutCorrection);
			}
		}
		if (bLog)
		{
			UE_CADENCE_LOG(Log, "[statecache] recv %ls sf=%d lf=%llu: no cached prediction, deferring to the stock path", *GetNameSafe(Object), ServerFrame, LocalFrame);
		}
		return Decline();
	}
	/**
	 * The state lands in its slot below, so the frame counts from here.
	 * On a source nothing predicts only once the caller applies it, the head being the stock path's alone:
	 * a keyframe lands and applies nothing.
	 */
	if (!bPlayedBack || Provenance != ECadenceProvenance::StatePush)
	{
		NoteReceived();
	}

	/** Copied: the stomp below overwrites the slot this was read from. */
	const FCadenceBodyState Predicted = PredictedEntry->Summary;

	/** Fields the channel did not carry keep the prediction's value, since this state is written into the slot; in a capture a coalesced resim stepped over that prediction is the forward pass's, so they come from the recomputed capture before it. */
	const int64 MergeOrdinal = CapturePoints.IsStaleAt(Ordinal) ? FreshOrdinalAtOrBefore(Ordinal) : Ordinal;
	const FStateFrameEntry* MergeSlot = (MergeOrdinal != INDEX_NONE && MergeOrdinal != Ordinal) ? SlotAtOrdinal(Reg->Ring, MergeOrdinal, CapturePoints.PointAt(MergeOrdinal)->Frame) : PredictedSlot;
	const FCadenceBodyState Merge = (MergeSlot != nullptr) ? MergeSlot->State.Summary : Predicted;
	const FCadenceBodyState Target = ArrivedOver(Merge);

	/** The baseline a later silence is judged against: the newest real state, whatever slot it landed in. */
	if (Reg->LastRealSummaryFrame == TNumericLimits<uint64>::Max() || LocalFrame >= Reg->LastRealSummaryFrame)
	{
		Reg->LastRealSummary = Target;
		Reg->LastRealSummaryFrame = LocalFrame;
	}

	/** Thresholded only on fields the source declares meaningful AND the channel carried: a source is not judged on data nobody sent. */
	FStateDivergence Divergence;
	bool bDiverged = DivergesPastThresholds(Predicted, Target, Scale != nullptr, LinearVelocity != nullptr, AngularVelocity != nullptr, ComparedFields, Divergence);

	const bool bPastThreshold = bDiverged;
	/** A timeout correction this state clears had moved the object onto the baseline; the resim from here puts it back on the restored prediction. */
	bDiverged |= bClearedTimeoutCorrection;
	/** A prediction a coalesced resim stepped over is the forward pass's, not the resim's: the state is applied as diverged and not counted as a compare. */
	const bool bStale = CapturePoints.IsStaleAt(Ordinal);
	bDiverged |= bStale;

	/** A slot already holding real state compares the server with itself, not with a prediction. */
	if (!bPlayedBack && PredictedSlot->SummaryProvenance == ECadenceProvenance::Predicted && !bStale)
	{
		++Counters.NumCompares;
		Counters.NumAboveThreshold += bPastThreshold ? 1 : 0;
		if (EnumHasAnyFlags(ComparedFields, ECadenceStateFields::Position))
		{
			++Counters.NumPositionCompares;
			Counters.SumPosErrCm += Divergence.PosErrCm;
			Counters.MaxPosErrCm = FMath::Max(Counters.MaxPosErrCm, Divergence.PosErrCm);
		}
	}

	/**
	 * Broadcast once this function is done with Reg and TrackedObject, so a listener may change the registry.
	 * A played-back source reports no correction: there was no prediction to judge.
	 */
	TOptional<FCadenceCorrectionReport> Report;
	if (UE::Cadence::Reports::IsEnabled() && !bPlayedBack)
	{
		Report.Emplace();
		Report->World = GetWorld();
		Report->Object = Object;
		Report->LocalFrame = LocalFrame;
		Report->ServerFrame = ServerFrame;
		Report->PosErrCm = Divergence.PosErrCm;
		Report->RotErrDeg = Divergence.RotErrDeg;
		Report->ScaleErr = Divergence.ScaleErr;
		Report->bAboveThreshold = bDiverged;
	}
	ON_SCOPE_EXIT
	{
		if (Report.IsSet())
		{
			UE::Cadence::Reports::BroadcastCorrection(*Report);
		}
	};

	if (GCadenceStateForceMispredict != 0)
	{
		bDiverged = true;
	}

	/** Per-frame prediction compares a slot up to a frame away from the server's instant, so the variable frame replays every state rather than trusting the thresholds. */
	if (UCadenceSubsystem::IsVariableFrame(GetWorld()) && UCadenceSubsystem::IsVariableFrameResimAlways(GetWorld()))
	{
		bDiverged = true;
	}

	/**
	 * A replicated state that lands under another dependent than its capture recorded is relative to the dependent in place,
	 * and so is every capture taken since.
	 * Replication alone: it is what tells a client what a state follows, and a payload copy of the frame knows nothing of it.
	 * Not a state kept for the payload's copy: it lands after its batch, and the dependent in place may be a later frame's.
	 */
	if (Provenance == ECadenceProvenance::Replication && !bLandingLeftToPayloadState && Ordinal != INDEX_NONE)
	{
		MoveDependentTransforms(SourceId, Ordinal);
		/** Looked up again: the source read its dependent, a callout that can register or unregister sources. */
		Reg = Sources.Find(SourceId);
		TrackedObject = TrackedObjectsById.Find(SourceId);
		if (Reg == nullptr || !Reg->Source.IsValid() || TrackedObject == nullptr)
		{
			return bOlderThanReceived ? DropOlder(TEXT("untracked"), NewestReceivedFrame) : Decline();
		}
	}

	/** Every server state lands in its slot, diverged or not, so any later rewind that reads this frame starts from server state. */
	if (FStateFrameEntry* Written = WriteSlotSummaryOnlyAtOrdinal(Reg->Ring, Ordinal, LocalFrame, Target, Provenance))
	{
		Written->AuthoritativeStamp = ServerFrame;
		Written->SummaryServerFrame = ServerFrame;
		Written->bSummaryDiverged |= bDiverged;
	}
	/** A landed summary is a resim boundary: only the recapture after the frame before it restores the server's state, so a coalesced group ends before it unless it folds over landed states; its lag sizes the landing window. */
	if (Ordinal != INDEX_NONE)
	{
		CapturePoints.CommitBoundaryAt(Ordinal);
		NoteLandingLag(CapturePoints.PointAt(Ordinal)->Frame);
	}

	/**
	 * A source nothing in the replay writes, server driven
	 * or driven by local code outside the replay, is no prediction to judge:
	 * its slot keeps the server's state for the frames a replay plays back, and the stock path applies it at head.
	 * Returning false leaves the received value in the object.
	 * A Cadence state push, the owner's per-frame state or an entity keyframe, anchors the ring here
	 * and applies nothing: it exists for a client-only mispredict, which a source nothing predicted wrote cannot hold.
	 * Older than a frame the object already holds, it is history alone: claimed, so the head keeps the newer value.
	 */
	if (bPlayedBack)
	{
		return bOlderThanReceived;
	}

	/** Below the thresholds the prediction stands and the slot keeps the server state for a later resim to start from, as under ResimAlways 0 and the fixed model; the compare is raw, so an error the alignment gap hides waits for the next state. */
	if (!bDiverged)
	{
		return true;
	}

	if (UObject* Tracked = TrackedObject->Get())
	{
		/** A state in a capture a coalesced resim stepped over rewinds from the recomputed capture before it, where the other objects' slots are the resim's; with none held, or none this source has a slot at, it waits in its slot for the next state. */
		uint64 RewindFrame = LocalFrame;
		if (bStale)
		{
			const int64 FreshOrdinal = FreshOrdinalAtOrBefore(Ordinal);
			if (FreshOrdinal == INDEX_NONE || SlotAtOrdinal(Reg->Ring, FreshOrdinal, CapturePoints.PointAt(FreshOrdinal)->Frame) == nullptr)
			{
				/** Nothing to resim from: declined, so the stock write applies the state at the head now, while the slot keeps it for the next state. */
				++Counters.NumRewindsSkippedStaleHistory;
				return false;
			}
			RewindFrame = CapturePoints.PointAt(FreshOrdinal)->Frame;
		}
		QueueGTResim(Tracked, RewindFrame, /*bReplaysInput*/ false, /*bLandsLater*/ bStale);
		if (bLog)
		{
			UE_CADENCE_LOG(Log, "[statecache] MISPREDICT %ls sf=%d lf=%llu pos=%.2f rotDeg=%.2f scale=%.3f linV=%.2f angVdeg=%.2f -> GT resim queued",
				*Reg->Source->GetDebugName(), ServerFrame, LocalFrame, Divergence.PosErrCm, Divergence.RotErrDeg, Divergence.ScaleErr, Divergence.LinVelErr, Divergence.AngVelErrDeg);
		}
	}
	return true;
}

bool UCadenceStateCacheSubsystem::ReceiveOwnerState(UObject* Object, const FVector& X, const FQuat& R, const FVector& S, int32 ServerFrame)
{
	/**
	 * A declined state is dropped, not snapped to: it is a round trip behind the predicted head, and for an owner stock behaviour is no correction at all.
	 * Dropped, its frame is not one the object holds.
	 */
	return ConsumeAuthoritativeState(Object, ServerFrame, X, R, &S, nullptr, nullptr, nullptr, ECadenceProvenance::StatePush);
}

void UCadenceStateCacheSubsystem::ReadTrackedStates(TArray<FCadenceTrackedState>& OutStates) const
{
	check(IsInGameThread());
	OutStates.Reset();

	for (const TPair<int32, TWeakObjectPtr<UObject>>& Pair : TrackedObjectsById)
	{
		UObject* Object = Pair.Value.Get();
		const FRegisteredSource* Reg = Sources.Find(Pair.Key);
		if (Object == nullptr || Reg == nullptr || !Reg->Source.IsValid() || !Reg->Source->IsValid_GameThread() || Reg->Source->IsAttached_GameThread())
		{
			continue;
		}

		FCadenceBodyState State;
		if (!Reg->Source->ReadState_GameThread(State))
		{
			continue;
		}

		FCadenceTrackedState& Tracked = OutStates.AddDefaulted_GetRef();
		Tracked.Object = Object;
		Tracked.State = State;
		Tracked.OwnerConnection = Reg->Source->GetOwnerStateConnection_GameThread();
	}
}

int32 UCadenceStateCacheSubsystem::PeekEarliestPendingGTResimFrame() const
{
	check(IsInGameThread());

	int32 Earliest = INDEX_NONE;
	for (const FCadenceGTResimTarget& Target : PendingGTResims)
	{
		if (!Target.Object.IsValid())
		{
			continue;
		}

		const int32 Frame = static_cast<int32>(Target.LocalFrame);
		if (Earliest == INDEX_NONE || Frame < Earliest)
		{
			Earliest = Frame;
		}
	}

	return Earliest;
}

void UCadenceStateCacheSubsystem::RequeuePendingGTResims(TConstArrayView<FCadenceGTResimTarget> Targets)
{
	check(IsInGameThread());

	/** Coalesce unhonorable targets per object onto earliest divergence frame. */
	for (const FCadenceGTResimTarget& Target : Targets)
	{
		if (Target.Object.IsValid())
		{
			QueueGTResim(Target);
		}
	}
}

bool UCadenceStateCacheSubsystem::IsOlderThanHistory(uint64 LocalFrame) const
{
	return CapturePoints.HasAny() && LocalFrame < CapturePoints.OldestFrame();
}

bool UCadenceStateCacheSubsystem::CorrectPastHistory(int32 SourceId, FRegisteredSource& Reg, uint64 LocalFrame, int64 ServerStamp, const FCadenceBodyState* Summary, TConstArrayView<uint8> Opaque)
{
	const bool bOpaque = (Summary == nullptr);
	NoteRealArrival(Reg, LocalFrame, bOpaque);
	if (!bOpaque && (Reg.LastRealSummaryFrame == TNumericLimits<uint64>::Max() || LocalFrame >= Reg.LastRealSummaryFrame))
	{
		Reg.LastRealSummary = *Summary;
		Reg.LastRealSummaryFrame = LocalFrame;
	}
	else if (bOpaque && (Reg.LastRealOpaqueFrame == TNumericLimits<uint64>::Max() || LocalFrame >= Reg.LastRealOpaqueFrame))
	{
		Reg.LastRealOpaque.Reset();
		Reg.LastRealOpaque.Append(Opaque.GetData(), Opaque.Num());
		Reg.LastRealOpaqueFrame = LocalFrame;
	}
	/** The newest capture is the head the drive restores at the frame's end: the frame's own while a state arrives during the tick, the next frame's once it was captured. */
	const uint64 HeadSlot = CapturePoints.NewestFrame();
	const bool bStomped = ApplyMispredictTimeoutCorrection(SourceId, HeadSlot, bOpaque ? TNumericLimits<uint64>::Max() : HeadSlot, bOpaque ? HeadSlot : TNumericLimits<uint64>::Max(), TEXT("older than the history"));
	/** A state from before the first capture the ring ever held lost nothing to the depth: an engagement's first server states name frames its captures start after. */
	if (CapturePoints.Oldest() == 0)
	{
		UE_CADENCE_LOG(Verbose, "[statecache] a %ls state for lf=%llu is from before the first capture (lf=%llu): %ls",
			bOpaque ? TEXT("opaque") : TEXT("summary"), (unsigned long long)LocalFrame, (unsigned long long)CapturePoints.OldestFrame(),
			bStomped ? TEXT("the head takes the newest real state and nothing replays.") : TEXT("the stock path applies it."));
		return bStomped;
	}
	NotePastHistoryArrival(LocalFrame, ServerStamp, bOpaque, bStomped);
	return bStomped;
}

void UCadenceStateCacheSubsystem::NotePastHistoryArrival(uint64 LocalFrame, int64 ServerStamp, bool bOpaque, bool bStomped)
{
	++Counters.NumPastHistoryArrivals;
	Counters.NumPastHistoryOpaqueArrivals += bOpaque ? 1 : 0;
	++PastHistoryArrivalsSinceWarn;
	const uint64 OldestFrame = CapturePoints.OldestFrame();
	const uint64 AgeFrames = (OldestFrame != TNumericLimits<uint64>::Max() && OldestFrame > LocalFrame) ? OldestFrame - LocalFrame : 0;
	PastHistoryMaxAgeFrames = FMath::Max(PastHistoryMaxAgeFrames, AgeFrames);
	/** The oldest capture's clock against the state's own stamp where the caller had one (its step under the variable frame, its frame under the fixed tick), else against its frame's meta while that is held: the age in the server's steps tells late data (the stamps are far apart) from a mapping that moved (they are not). */
	const FCadenceFrameMeta* OldestMeta = FrameMetas.Find(OldestFrame);
	const FCadenceFrameMeta* ArrivalMeta = FrameMetas.Find(LocalFrame);
	int64 ArrivalStep = INDEX_NONE;
	if (ServerStamp > 0)
	{
		ArrivalStep = ServerStamp;
		if (UCadenceSubsystem::IsVariableFrame(GetWorld()))
		{
			double ArrivalFraction = 0.0;
			UCadenceSubsystem::DecodeStamp(ServerStamp, ArrivalStep, ArrivalFraction);
		}
	}
	else if (ArrivalMeta != nullptr)
	{
		ArrivalStep = ArrivalMeta->ServerStamp;
	}
	if (OldestMeta != nullptr && OldestMeta->ServerStamp != INDEX_NONE && ArrivalStep != INDEX_NONE)
	{
		PastHistoryMaxAgeSteps = FMath::Max(PastHistoryMaxAgeSteps, OldestMeta->ServerStamp - ArrivalStep);
	}

	const UWorld* World = GetWorld();
	const double Now = World ? World->GetRealTimeSeconds() : 0.0;
	/** The first one at once (the aged-out warning's flag is not this one's); the rest summarised every interval while they keep coming, so a stream that stays past the history shows in the log without flooding it. */
	const bool bFirst = PastHistoryWarnedAtSeconds < 0.0;
	const bool bDue = GCadenceStatePastHistoryWarnSeconds > 0.0f && PastHistoryWarnedAtSeconds >= 0.0 && Now - PastHistoryWarnedAtSeconds >= GCadenceStatePastHistoryWarnSeconds;
	if (!bFirst && !bDue)
	{
		return;
	}
	if (bFirst)
	{
		UE_CADENCE_LOG(Warning, "[statecache] a %ls state for lf=%llu is older than lf=%llu, the oldest capture held: %ls",
			bOpaque ? TEXT("opaque") : TEXT("summary"), (unsigned long long)LocalFrame, (unsigned long long)OldestFrame,
			bStomped ? TEXT("the head takes the newest real state and nothing replays.") : TEXT("the stock path applies it."));
	}
	else
	{
		UE_CADENCE_LOG(Warning, "[statecache] %d more server states older than the history in the last %.0f s, up to %llu frames and %lld server steps past the oldest capture held (now lf=%llu, head lf=%llu): the head takes each and nothing resims; the server's data is arriving late, or this client's clocks moved past it.",
			PastHistoryArrivalsSinceWarn, Now - PastHistoryWarnedAtSeconds, (unsigned long long)PastHistoryMaxAgeFrames, (long long)PastHistoryMaxAgeSteps, (unsigned long long)OldestFrame, (unsigned long long)CapturePoints.NewestFrame());
	}
	PastHistoryWarnedAtSeconds = Now;
	PastHistoryArrivalsSinceWarn = 0;
	PastHistoryMaxAgeFrames = 0;
	PastHistoryMaxAgeSteps = 0;
}

int32 UCadenceStateCacheSubsystem::AgeOutPendingGTResims(uint64 OldestRestorableFrame, uint64 LiveFrame)
{
	check(IsInGameThread());

	const int32 NumDead = PendingGTResims.RemoveAll([](const FCadenceGTResimTarget& Target) { return !Target.Object.IsValid(); });
	TArray<FCadenceGTResimTarget, TInlineAllocator<4>> TooOld;
	for (int32 Index = PendingGTResims.Num() - 1; Index >= 0; --Index)
	{
		if (PendingGTResims[Index].LocalFrame < OldestRestorableFrame)
		{
			TooOld.Add(PendingGTResims[Index]);
			PendingGTResims.RemoveAtSwap(Index, EAllowShrinking::No);
		}
	}
	if (NumDead > 0 || !TooOld.IsEmpty())
	{
		RebuildPendingGTResimIndex();
	}
	if (TooOld.IsEmpty())
	{
		return 0;
	}
	Counters.NumAgedOutCorrections += TooOld.Num();

	/** A state too old to rewind to still disagreed with the prediction: the source's last real state is a better head than that prediction. */
	int32 NumStomped = 0;
	for (const FCadenceGTResimTarget& Target : TooOld)
	{
		/** A resim queued to record captures has no state behind it that disagreed with the prediction: the source keeps its head. */
		if (Target.bRecordsCaptures)
		{
			continue;
		}
		const int32 SourceId = FindSourceIdForObject(Target.Object.Get());
		const FRegisteredSource* Reg = (SourceId != INDEX_NONE) ? Sources.Find(SourceId) : nullptr;
		if (Reg != nullptr && ApplyMispredictTimeoutCorrection(SourceId, LiveFrame, Reg->LastRealSummary.IsSet() ? LiveFrame : TNumericLimits<uint64>::Max(), Reg->LastRealOpaque.IsEmpty() ? TNumericLimits<uint64>::Max() : LiveFrame, TEXT("aged out of the history")))
		{
			++NumStomped;
		}
	}
	/** Warned once per engagement: corrections that keep arriving past the history would repeat it every frame. */
	if (bWarnedAgedOut)
	{
		return TooOld.Num();
	}
	bWarnedAgedOut = true;
	UE_CADENCE_LOG(Warning, "[statecache] %d queued resim(s) older than lf=%llu, the oldest the state rings can restore: %d corrected at the head from the last real state, %d dropped, keeping their state until the next server state for them.",
		TooOld.Num(), (unsigned long long)OldestRestorableFrame, NumStomped, TooOld.Num() - NumStomped);
	return TooOld.Num();
}

uint64 UCadenceStateCacheSubsystem::NoteRealArrival(FRegisteredSource& Reg, uint64 LocalFrame, bool bOpaque)
{
	/** A maximum that eases towards smaller samples by an eighth of the difference: a hitch widens the window, a run of regular arrivals narrows it back within a few. */
	auto EaseMaximum = [](uint64 Estimate, uint64 Sample) -> uint64
	{
		return (Sample >= Estimate) ? Sample : Estimate - FMath::Max<uint64>(1, (Estimate - Sample) / 8);
	};
	const uint64 Head = UCadenceSubsystem::GetCadenceFrameNumber(GetWorld());
	FRegisteredSource::FArrivalStats& Arrivals = bOpaque ? Reg.OpaqueArrivals : Reg.SummaryArrivals;
	(bOpaque ? Reg.OpaqueLeftSince : Reg.SummaryLeftSince) = TNumericLimits<uint64>::Max();
	Arrivals.LagFrames = EaseMaximum(Arrivals.LagFrames, (Head > LocalFrame) ? Head - LocalFrame : 0);
	if (Arrivals.LastHeadFrame != TNumericLimits<uint64>::Max() && Head > Arrivals.LastHeadFrame)
	{
		/** A gap past the cap is a silence the source came back from, not how often it sends. */
		const uint64 MaxGap = static_cast<uint64>(FMath::Max(GCadenceStateMispredictTimeoutMaxGapFrames, 1));
		Arrivals.GapFrames = EaseMaximum(Arrivals.GapFrames, FMath::Min(Head - Arrivals.LastHeadFrame, MaxGap));
	}
	Arrivals.LastHeadFrame = Head;
	++Arrivals.Count;
	Reg.TimeoutCorrections = 0;
	uint64& NewestReal = bOpaque ? NewestRealOpaqueFrame : NewestRealSummaryFrame;
	NewestReal = (NewestReal == TNumericLimits<uint64>::Max()) ? LocalFrame : FMath::Max(NewestReal, LocalFrame);

	/** Real data always wins: a timeout correction of this channel about a later slot is forgotten and the resim from this slot decides. */
	uint64& LastTimeoutCorrection = bOpaque ? Reg.LastTimeoutCorrectionOpaqueFrame : Reg.LastTimeoutCorrectionSummaryFrame;
	if (LastTimeoutCorrection != TNumericLimits<uint64>::Max() && LastTimeoutCorrection > LocalFrame)
	{
		LastTimeoutCorrection = TNumericLimits<uint64>::Max();
	}
	uint64 OldestCleared = TNumericLimits<uint64>::Max();
	if (!CapturePoints.HasAny())
	{
		return OldestCleared;
	}
	/** The captures after the arrival, oldest first; an arrival older than the ring starts at the oldest capture still held. */
	for (int64 Ordinal = CapturePoints.FindOrdinalAtOrPast(LocalFrame + 1); Ordinal != INDEX_NONE && Ordinal <= CapturePoints.Newest(); ++Ordinal)
	{
		const uint64 Frame = CapturePoints.PointAt(Ordinal)->Frame;
		FStateFrameEntry* Slot = SlotAtOrdinal(Reg.Ring, Ordinal, Frame);
		if (Slot == nullptr || (bOpaque ? Slot->OpaqueProvenance : Slot->SummaryProvenance) != ECadenceProvenance::TimeoutCorrected)
		{
			continue;
		}
		OldestCleared = FMath::Min(OldestCleared, Frame);
		/** The arriving channel's timeout correction alone is forgotten; the other channel keeps its own until its data arrives. */
		if (bOpaque)
		{
			if (Slot->PredictedOpaque.IsSet())
			{
				Slot->State.Opaque = MoveTemp(Slot->PredictedOpaque.GetValue());
				Slot->PredictedOpaque.Reset();
			}
			Slot->OpaqueProvenance = ECadenceProvenance::Predicted;
			Slot->bOpaqueMatched = true;
		}
		else
		{
			if (Slot->PredictedSummary.IsSet())
			{
				Slot->State.Summary = Slot->PredictedSummary.GetValue();
				Slot->PredictedSummary.Reset();
			}
			Slot->SummaryProvenance = ECadenceProvenance::Predicted;
			Slot->bSummaryDiverged = false;
			Slot->AuthoritativeStamp = INDEX_NONE;
			Slot->SummaryServerFrame = INDEX_NONE;
		}
	}
	return OldestCleared;
}

bool UCadenceStateCacheSubsystem::SummaryLeftBaseline(const ICadenceStateSource& Source, const FCadenceBodyState& Summary, const FCadenceBodyState& Baseline)
{
	const ECadenceStateFields ComparedFields = Source.GetComparedFields();
	/** Squared distances against squared thresholds, and the rotation through the quaternion dot (an angle past the threshold is a dot under the cosine of half of it): the same verdicts without square roots or arc cosines. */
	const bool bPosition = EnumHasAnyFlags(ComparedFields, ECadenceStateFields::Position) && FVector::DistSquared(Summary.X, Baseline.X) > FMath::Square(static_cast<double>(GCadenceStatePosThreshold));
	const bool bRotation = EnumHasAnyFlags(ComparedFields, ECadenceStateFields::Rotation) && FMath::Abs(Summary.R | Baseline.R) < FMath::Cos(0.5 * FMath::DegreesToRadians(static_cast<double>(GCadenceStateRotThreshold)));
	const bool bScale = EnumHasAnyFlags(ComparedFields, ECadenceStateFields::Scale) && (Summary.S - Baseline.S).GetAbsMax() > GCadenceStateScaleThreshold;
	const bool bLinVel = EnumHasAnyFlags(ComparedFields, ECadenceStateFields::LinearVelocity) && FVector::DistSquared(Summary.V, Baseline.V) > FMath::Square(static_cast<double>(GCadenceStateLinVelThreshold));
	const bool bAngVel = EnumHasAnyFlags(ComparedFields, ECadenceStateFields::AngularVelocity) && FVector::DistSquared(Summary.W, Baseline.W) > FMath::Square(FMath::DegreesToRadians(static_cast<double>(GCadenceStateAngVelThreshold)));
	return bPosition || bRotation || bScale || bLinVel || bAngVel;
}

bool UCadenceStateCacheSubsystem::ApplyMispredictTimeoutCorrection(int32 SourceId, uint64 LiveFrame, uint64 SummaryFrame, uint64 OpaqueFrame, const TCHAR* Why)
{
	FRegisteredSource* Reg = Sources.Find(SourceId);
	const TWeakObjectPtr<UObject>* Tracked = TrackedObjectsById.Find(SourceId);
	UObject* Object = Tracked ? Tracked->Get() : nullptr;
	if (Reg == nullptr || Object == nullptr || !Reg->Source.IsValid())
	{
		return false;
	}
	const bool bSummary = SummaryFrame != TNumericLimits<uint64>::Max() && Reg->LastRealSummary.IsSet();
	const bool bOpaque = OpaqueFrame != TNumericLimits<uint64>::Max() && !Reg->LastRealOpaque.IsEmpty();
	const FStateFrameEntry* Live = FindSlot(Reg->Ring, LiveFrame);
	if ((!bSummary && !bOpaque) || Live == nullptr)
	{
		return false;
	}

	/** Each channel's slot takes the baseline as its authoritative state over the prediction and the resim runs from the older one. The landing is the newest capture at or before the frame asked for (captures are spaced in time, so that frame may hold none) that lies past the channel's baseline, within the restorable history (a rewind below it would be aged out into a head stomp of both channels) and that this source captured (a source registered later has no entry there). Failing that, a landing asked for the live slot, or one whose newest capture at or before the frame asked for, stale or not, aged out of that history, takes the live slot, which the drive's head path restores with nothing to resim; any other waits for a later frame's capture (cadence.StateCache.MispredictTimeout.WaitForCapture), since a live-slot restore resimulates nothing and a handler that derives the state again every frame undoes it in the next forward frame, every frame. */
	const uint64 OldestRestorable = GetOldestRestorableFrame(LiveFrame - 1);
	auto LandingOrdinal = [this, Reg, LiveFrame, OldestRestorable](uint64& Frame, uint64 RealFrame, uint64 TimeoutCorrectionFrame, bool& bOutLands) -> int64
	{
		const uint64 Baseline = (TimeoutCorrectionFrame != TNumericLimits<uint64>::Max() && TimeoutCorrectionFrame > RealFrame) ? TimeoutCorrectionFrame : RealFrame;
		const bool bAskedForLive = Frame >= LiveFrame;
		int64 Ordinal = CapturePoints.FindOrdinalAtOrBefore(Frame);
		const bool bAgedOut = Ordinal == INDEX_NONE || CapturePoints.PointAt(Ordinal)->Frame < OldestRestorable;
		/** A capture a coalesced resim stepped over is no landing: the recomputed one before it, or none. */
		if (Ordinal != INDEX_NONE && CapturePoints.IsStaleAt(Ordinal))
		{
			Ordinal = FreshOrdinalAtOrBefore(Ordinal);
		}
		bOutLands = true;
		if (Ordinal != INDEX_NONE && CapturePoints.PointAt(Ordinal)->Frame > Baseline && CapturePoints.PointAt(Ordinal)->Frame >= OldestRestorable && FindSlot(Reg->Ring, CapturePoints.PointAt(Ordinal)->Frame) != nullptr)
		{
			Frame = CapturePoints.PointAt(Ordinal)->Frame;
			return Ordinal;
		}
		if (GCadenceStateMispredictTimeoutWaitForCapture != 0 && !bAskedForLive && !bAgedOut)
		{
			bOutLands = false;
			return INDEX_NONE;
		}
		Frame = LiveFrame;
		return CapturePoints.FindOrdinal(LiveFrame);
	};
	uint64 RewindFrame = TNumericLimits<uint64>::Max();
	bool bSummaryLands = false;
	const int64 SummaryOrdinal = bSummary ? LandingOrdinal(SummaryFrame, Reg->LastRealSummaryFrame, Reg->LastTimeoutCorrectionSummaryFrame, bSummaryLands) : INDEX_NONE;
	/** Read before the write below can take the live slot; a summary that waits reports no error. */
	const double PosErr = bSummaryLands ? FVector::Dist(Live->State.Summary.X, Reg->LastRealSummary->X) : 0.0;
	const double RotErrDeg = bSummaryLands ? FMath::RadiansToDegrees(Live->State.Summary.R.AngularDistance(Reg->LastRealSummary->R)) : 0.0;
	const double ScaleErr = bSummaryLands ? (Live->State.Summary.S - Reg->LastRealSummary->S).GetAbsMax() : 0.0;
	if (bSummaryLands)
	{
		FStateFrameEntry* Slot = (SummaryOrdinal != INDEX_NONE) ? WriteSlotSummaryOnlyAtOrdinal(Reg->Ring, SummaryOrdinal, SummaryFrame, Reg->LastRealSummary.GetValue(), ECadenceProvenance::TimeoutCorrected) : nullptr;
		if (Slot == nullptr)
		{
			return false;
		}
		/** The baseline replaced the prediction and the stomp queues a correction: a diverged landing to the deferred-target advance, as a received state that differed is. */
		Slot->bSummaryDiverged = true;
		/** Stamped at the slot's own instant: the state was never at another, so nothing aligns it and a resim's edges fire from the slot. */
		Slot->AuthoritativeStamp = SlotOwnStamp(SummaryFrame);
		/** A timeout-corrected state is a resim boundary a coalesced group never folds over, whatever FoldOverLandedStates says: only its recapture restores the correction. */
		CapturePoints.CommitTimeoutBoundaryAt(SummaryOrdinal);
		RewindFrame = FMath::Min(RewindFrame, SummaryFrame);
		Reg->LastTimeoutCorrectionSummaryFrame = SummaryFrame;
		/** Nothing is resimulated from the live slot, so the correction that restores it shows the state at once (EndVisualCorrection). */
		if (SummaryFrame == LiveFrame)
		{
			Reg->VisualLiveLandingFrame = LiveFrame;
		}
	}
	bool bOpaqueLands = false;
	if (bOpaque)
	{
		LandingOrdinal(OpaqueFrame, Reg->LastRealOpaqueFrame, Reg->LastTimeoutCorrectionOpaqueFrame, bOpaqueLands);
	}
	if (bOpaqueLands)
	{
		FStateFrameEntry* Slot = FindSlot(Reg->Ring, OpaqueFrame);
		if (Slot == nullptr)
		{
			OpaqueFrame = LiveFrame;
			Slot = FindSlot(Reg->Ring, LiveFrame);
		}
		if (Slot == nullptr)
		{
			return false;
		}
		/** The prediction's bytes are kept as the summary's are, so a real arrival that clears the timeout correction gives the slot its prediction back. */
		if (!Slot->PredictedOpaque.IsSet())
		{
			Slot->PredictedOpaque = Slot->State.Opaque;
		}
		Slot->State.Opaque = Reg->LastRealOpaque;
		Slot->OpaqueProvenance = ECadenceProvenance::TimeoutCorrected;
		Slot->bOpaqueMatched = false;
		/** Beside a predicted summary the slot's instant is the state's stamp, as for a timeout-corrected summary; a real summary keeps its own. */
		if (Slot->SummaryProvenance == ECadenceProvenance::Predicted)
		{
			Slot->AuthoritativeStamp = SlotOwnStamp(OpaqueFrame);
		}
		CapturePoints.CommitTimeoutBoundary(OpaqueFrame);
		RewindFrame = FMath::Min(RewindFrame, OpaqueFrame);
		Reg->LastTimeoutCorrectionOpaqueFrame = OpaqueFrame;
	}
	if (!bSummaryLands && !bOpaqueLands)
	{
		if (GCadenceStateCacheDebugLog != 0)
		{
			UE_CADENCE_LOG(Log, "[statecache] MISPREDICT TIMEOUT %ls waits with the live slot at lf=%llu (%ls): no capture at or before the frame asked for (summary lf=%lld, opaque lf=%lld) lies past its channel's baseline",
				*Reg->Source->GetDebugName(), (unsigned long long)LiveFrame, Why, bSummary ? (long long)SummaryFrame : -1ll, bOpaque ? (long long)OpaqueFrame : -1ll);
		}
		return false;
	}
	QueueGTResim(Object, RewindFrame);
	++Reg->TimeoutCorrections;

	/** Read before the report goes out: a listener runs gameplay code that can unregister the source. */
	const uint64 BaselineFrame = bSummaryLands ? Reg->LastRealSummaryFrame : Reg->LastRealOpaqueFrame;
	const int32 TimeoutCorrections = Reg->TimeoutCorrections;
	if (GCadenceStateCacheDebugLog != 0)
	{
		UE_CADENCE_LOG(Log, "[statecache] MISPREDICT TIMEOUT %ls lands at lf=%llu for the head at lf=%llu (%ls): the last real state (%ls lf=%llu) stands in for the prediction, pos=%.2f rotDeg=%.2f scale=%.3f, %d timed out since the last arrival",
			*Reg->Source->GetDebugName(), (unsigned long long)RewindFrame, (unsigned long long)LiveFrame, Why, bSummaryLands ? TEXT("summary") : TEXT("opaque"), (unsigned long long)BaselineFrame, PosErr, RotErrDeg, ScaleErr, TimeoutCorrections);
	}
	if (UE::Cadence::Reports::IsEnabled())
	{
		FCadenceCorrectionReport Report;
		Report.World = GetWorld();
		Report.Object = Object;
		Report.LocalFrame = RewindFrame;
		Report.ServerFrame = static_cast<int32>(BaselineFrame);
		Report.PosErrCm = PosErr;
		Report.RotErrDeg = RotErrDeg;
		Report.ScaleErr = ScaleErr;
		Report.bOpaque = bOpaqueLands && !bSummaryLands;
		Report.bOpaqueMatched = false;
		Report.bAboveThreshold = true;
		Report.bTimeoutCorrected = true;
		UE::Cadence::Reports::BroadcastCorrection(Report);
	}
	return true;
}

int64 UCadenceStateCacheSubsystem::SlotOwnStamp(uint64 Frame) const
{
	/** The variable frame's slot instant as a stamp, its step and carry; the fixed tick aligns nothing and notes none. */
	if (!UCadenceSubsystem::IsVariableFrame(GetWorld()))
	{
		return INDEX_NONE;
	}
	const FCadenceFrameMeta* Meta = FrameMetas.Find(Frame);
	const double StepSeconds = UCadenceSubsystem::GetPhysicsStepSeconds(GetWorld());
	if (Meta == nullptr || Meta->ServerStamp == INDEX_NONE || StepSeconds <= 0.0)
	{
		return INDEX_NONE;
	}
	return UCadenceSubsystem::EncodeStamp(Meta->ServerStamp, Meta->CarrySeconds / StepSeconds);
}

int32 UCadenceStateCacheSubsystem::CorrectTimedOutPredictions(uint64 HeadFrame)
{
	check(IsInGameThread());
	UE::Cadence::FCadencePerfScope JudgeScope(PerfCounters, UE::Cadence::EPerfPhase::Judge);
	const UWorld* World = GetWorld();
	if (GCadenceStateMispredictTimeoutEnable == 0 || World == nullptr || World->GetNetMode() != NM_Client
		|| (NewestRealSummaryFrame == TNumericLimits<uint64>::Max() && NewestRealOpaqueFrame == TNumericLimits<uint64>::Max()) || !UCadenceSubsystem::IsGameThreadResimEnabled())
	{
		return 0;
	}

	const uint64 LiveFrame = HeadFrame + 1;
	const int64 LiveOrdinal = CapturePoints.FindOrdinal(LiveFrame);
	const uint64 Margin = static_cast<uint64>(FMath::Max(GCadenceStateMispredictTimeoutMarginFrames, 0));
	const uint64 MinGap = static_cast<uint64>(FMath::Max(GCadenceStateMispredictTimeoutMinGapFrames, 0));
	int32 NumStomped = 0;

	/** The server's own progress as a slot, the newest frame it reported run (input heartbeats, tick offset acks): a change at an instant before it would have been sent, so a silence is dated with no other source's state; mapped once, when a source first needs it. */
	const UCadenceSubsystem* Cadence = World->GetSubsystem<UCadenceSubsystem>();
	const bool bVariableFrame = UCadenceSubsystem::IsVariableFrame(World);
	TOptional<uint64> HeardLocal;
	auto Coverage = [this, Cadence, bVariableFrame, &HeardLocal](uint64 NewestReal) -> uint64
	{
		if (!HeardLocal.IsSet())
		{
			const uint64 Heard = (Cadence != nullptr && GCadenceStateMispredictTimeoutUseServerFrames != 0) ? Cadence->GetNewestServerFrameHeard() : TNumericLimits<uint64>::Max();
			/** Mapped once per heard frame under the variable frame while it lands inside the recorded clocks, which never move (older than the history it would otherwise drift forward with the oldest clock); at or past the newest clock it maps again each judge, since the clocks the client records next can still be at or before it; the fixed tick's mapping follows the tick offset and is redone every time. */
			if (Heard == TNumericLimits<uint64>::Max())
			{
				/** Nothing heard, or cadence.StateCache.MispredictTimeout.UseServerFrames turned off since: no slot, whatever was mapped before. */
				HeardFrameMapped = TNumericLimits<uint64>::Max();
				HeardLocalFrame = TNumericLimits<uint64>::Max();
			}
			else if (!bVariableFrame || Heard != HeardFrameMapped)
			{
				uint64 Mapped = TNumericLimits<uint64>::Max();
				/** The heard frame is a step, mapped to the newest capture at or before it (the server is known past that instant and no further): the variable frame maps stamps (a step and a fraction), the fixed tick maps the frame as is. */
				const int64 HeardStamp = bVariableFrame ? UCadenceSubsystem::EncodeStamp(static_cast<int64>(Heard), 0.0) : static_cast<int64>(Heard);
				if (!MapServerFrameToLocal(HeardStamp, Mapped, /*bAtOrBefore*/ true))
				{
					Mapped = TNumericLimits<uint64>::Max();
				}
				const bool bInsideClocks = Mapped != TNumericLimits<uint64>::Max() && FrameMetas.HasAny() && Mapped < FrameMetas.Newest();
				HeardFrameMapped = bInsideClocks ? Heard : TNumericLimits<uint64>::Max();
				HeardLocalFrame = Mapped;
			}
			HeardLocal = HeardLocalFrame;
		}
		/** A real state lands in the first capture at or past its instant, so the server is known past the capture before its landing; the landing itself stands only when it is the oldest held. */
		uint64 Proven = NewestReal;
		if (NewestReal != TNumericLimits<uint64>::Max())
		{
			const int64 LandingOrdinal = CapturePoints.FindOrdinal(NewestReal);
			if (LandingOrdinal != INDEX_NONE && LandingOrdinal > CapturePoints.Oldest())
			{
				Proven = CapturePoints.PointAt(LandingOrdinal - 1)->Frame;
			}
		}
		/** The newer of the two clocks; an unset one (Max) leaves the other. */
		if (Proven == TNumericLimits<uint64>::Max() || HeardLocal.GetValue() == TNumericLimits<uint64>::Max())
		{
			return FMath::Min(Proven, HeardLocal.GetValue());
		}
		return FMath::Max(Proven, HeardLocal.GetValue());
	};

	/** A channel is judged from its last real state, or from the last timeout correction that already stood in for it. */
	auto ChannelBaseline = [](uint64 RealFrame, uint64 TimeoutCorrectionFrame) { return (TimeoutCorrectionFrame != TNumericLimits<uint64>::Max() && TimeoutCorrectionFrame > RealFrame) ? TimeoutCorrectionFrame : RealFrame; };
	/** Silence means something only once the server is known past the instant by more than this one's interval for that channel, by another source's real state of that channel or by the frames the server reports run, and that channel's own delivery time has passed. */
	auto Judged = [&](uint64 Left, uint64 NewestReal, const FRegisteredSource::FArrivalStats& Arrivals)
	{
		const uint64 Gap = FMath::Max(Arrivals.GapFrames, MinGap);
		return HeadFrame > Left + Arrivals.LagFrames + Gap + Margin && NewestReal != TNumericLimits<uint64>::Max() && NewestReal > Left + Gap + Margin;
	};
	/** Whether a channel could be judged this frame at all: a run leaves its baseline at the earliest one frame after it, or at the departure remembered for a run still under way (a timeout correction's landing moves the baseline, not the departure), and a channel heard from once has shown no interval. */
	auto CouldJudge = [&](bool bHas, uint64 Baseline, uint64 LeftSince, uint64 NewestReal, const FRegisteredSource::FArrivalStats& Arrivals)
	{
		return bHas && Baseline != TNumericLimits<uint64>::Max() && Arrivals.Count >= 2 && Judged(FMath::Min(Baseline + 1, LeftSince), Coverage(NewestReal), Arrivals);
	};
	const uint64 OldestCapture = CapturePoints.OldestFrame();
	const uint64 OldestRestorable = OldestRestorableFrameHeld();

	/** Ids snapshotted: a stomp's report may run code that edits the registry. */
	TArray<int32>& SourceIds = SourceIdsScratch;
	TrackedObjectsById.GenerateKeyArray(SourceIds);
	for (const int32 SourceId : SourceIds)
	{
		FRegisteredSource* Reg = Sources.Find(SourceId);
		if (Reg == nullptr || !Reg->Source.IsValid() || Reg->Source->IsServerStateInFlight_GameThread())
		{
			continue;
		}
		const bool bHasSummary = Reg->LastRealSummary.IsSet();
		const bool bHasOpaque = !Reg->LastRealOpaque.IsEmpty();
		if (!bHasSummary && !bHasOpaque)
		{
			continue;
		}
		/** Neither channel could be judged this frame however early its run left, and each baseline's capture is still held, so a later walk finds whatever a run did meanwhile: the compare and the walk wait; a run that ended in these frames is forgotten here as they would forget it. */
		const uint64 SummaryBase = bHasSummary ? ChannelBaseline(Reg->LastRealSummaryFrame, Reg->LastTimeoutCorrectionSummaryFrame) : TNumericLimits<uint64>::Max();
		const uint64 OpaqueBase = bHasOpaque ? ChannelBaseline(Reg->LastRealOpaqueFrame, Reg->LastTimeoutCorrectionOpaqueFrame) : TNumericLimits<uint64>::Max();
		if (GCadenceStateMispredictTimeoutSkipUntilDue != 0 && !CouldJudge(bHasSummary, SummaryBase, Reg->SummaryLeftSince, NewestRealSummaryFrame, Reg->SummaryArrivals) && !CouldJudge(bHasOpaque, OpaqueBase, Reg->OpaqueLeftSince, NewestRealOpaqueFrame, Reg->OpaqueArrivals)
			&& (!bHasSummary || OldestCapture <= SummaryBase) && (!bHasOpaque || OldestCapture <= OpaqueBase))
		{
			/** A departure past the baseline is found again by the walk from the held slots; one before it (the baseline moved to a timeout correction's landing) is not, and stays remembered. */
			if (Reg->SummaryLeftSince > SummaryBase)
			{
				Reg->SummaryLeftSince = TNumericLimits<uint64>::Max();
			}
			if (Reg->OpaqueLeftSince > OpaqueBase)
			{
				Reg->OpaqueLeftSince = TNumericLimits<uint64>::Max();
			}
			continue;
		}
		if (!Reg->Source->IsValid_GameThread() || Reg->Source->IsAttached_GameThread())
		{
			continue;
		}
		const FStateFrameEntry* Live = SlotAtOrdinal(Reg->Ring, LiveOrdinal, LiveFrame);
		if (Live == nullptr)
		{
			continue;
		}
		/** A source nothing wrote within the history is played back from its landed states and moved by the stock apply at head: there is no prediction to judge, except a run remembered from while its write was still held, whose correction is still owed. */
		const bool bWriteHeld = Reg->Source->HasPredictedWriteSince_GameThread(OldestRestorable);
		if (!bWriteHeld && Reg->SummaryLeftSince == TNumericLimits<uint64>::Max() && Reg->OpaqueLeftSince == TNumericLimits<uint64>::Max())
		{
			continue;
		}
		/** The live prediction against the baseline, per channel: a source holding its last real state has nothing to confirm, a channel the live slot already holds real state for is not judged, a summary no predicted code wrote since its baseline is not a client-only change, and a channel heard from once (its spawn) has shown no interval silence could break, which is also what a transform whose replication the server turned off looks like. */
		const bool bSummaryLeft = bHasSummary && Reg->SummaryArrivals.Count >= 2 && Live->SummaryProvenance == ECadenceProvenance::Predicted && Reg->Source->HasPredictedWriteSince_GameThread(ChannelBaseline(Reg->LastRealSummaryFrame, Reg->LastTimeoutCorrectionSummaryFrame)) && SummaryLeftBaseline(*Reg->Source, Live->State.Summary, Reg->LastRealSummary.GetValue());
		const bool bOpaqueLeft = bHasOpaque && Reg->OpaqueArrivals.Count >= 2 && Live->OpaqueProvenance == ECadenceProvenance::Predicted && !Reg->Source->OpaqueStatesMatch_GameThread(Live->State.Opaque, Reg->LastRealOpaque);
		/** A channel seen back at its baseline ends its run, whatever the committed captures kept of the return. */
		if (!bSummaryLeft)
		{
			Reg->SummaryLeftSince = TNumericLimits<uint64>::Max();
		}
		if (!bOpaqueLeft)
		{
			Reg->OpaqueLeftSince = TNumericLimits<uint64>::Max();
		}
		if (!bSummaryLeft && !bOpaqueLeft)
		{
			continue;
		}

		/** Per channel, the first slot after its baseline where the prediction left it: the instant whose server state is missing. A change the last timeout correction already stood in for is judged from that correction on. */
		const uint64 SummaryBaseline = bSummaryLeft ? ChannelBaseline(Reg->LastRealSummaryFrame, Reg->LastTimeoutCorrectionSummaryFrame) : TNumericLimits<uint64>::Max();
		const uint64 OpaqueBaseline = bOpaqueLeft ? ChannelBaseline(Reg->LastRealOpaqueFrame, Reg->LastTimeoutCorrectionOpaqueFrame) : TNumericLimits<uint64>::Max();
		const uint64 Baseline = FMath::Min(SummaryBaseline, OpaqueBaseline);
		/** The captures after the baseline, oldest first and short of the live one; a baseline older than the ring starts at the oldest capture still held. */
		const int64 FirstOrdinal = CapturePoints.FindOrdinalAtOrPast(Baseline + 1);
		const uint64 WalkStart = (FirstOrdinal != INDEX_NONE) ? CapturePoints.PointAt(FirstOrdinal)->Frame : LiveFrame;
		uint64 LeftSummary = LiveFrame;
		uint64 LeftOpaque = LiveFrame;
		/** The run of slots that still differs at the live frame: a slot back within the baseline ends a run, so an earlier excursion the prediction returned from is not this one's instant. */
		for (int64 Ordinal = FirstOrdinal; Ordinal != INDEX_NONE && Ordinal <= CapturePoints.Newest(); ++Ordinal)
		{
			const uint64 Frame = CapturePoints.PointAt(Ordinal)->Frame;
			if (Frame >= LiveFrame)
			{
				break;
			}
			/** A stale slot holds a prediction a coalesced resim never recomputed: it says nothing about the run. */
			const FStateFrameEntry* Slot = SlotAtOrdinal(Reg->Ring, Ordinal, Frame);
			if (Slot == nullptr || CapturePoints.IsStaleAt(Ordinal))
			{
				continue;
			}
			if (bSummaryLeft && Frame > SummaryBaseline && Slot->SummaryProvenance == ECadenceProvenance::Predicted)
			{
				const bool bLeft = SummaryLeftBaseline(*Reg->Source, Slot->State.Summary, Reg->LastRealSummary.GetValue());
				LeftSummary = bLeft ? FMath::Min(LeftSummary, Frame) : LiveFrame;
			}
			if (bOpaqueLeft && Frame > OpaqueBaseline && Slot->OpaqueProvenance == ECadenceProvenance::Predicted)
			{
				const bool bLeft = !Reg->Source->OpaqueStatesMatch_GameThread(Slot->State.Opaque, Reg->LastRealOpaque);
				LeftOpaque = bLeft ? FMath::Min(LeftOpaque, Frame) : LiveFrame;
			}
		}
		/** A run older than the ring shows its oldest held slot already away from the baseline: the frame it left at is the one remembered while that slot was still held, and a run that ended is forgotten. */
		auto RememberLeft = [&](bool bChannelLeft, uint64& Left, uint64& LeftSince)
		{
			if (!bChannelLeft)
			{
				LeftSince = TNumericLimits<uint64>::Max();
				return;
			}
			if (Left == WalkStart && LeftSince < Left)
			{
				Left = LeftSince;
			}
			LeftSince = (Left < LiveFrame) ? Left : TNumericLimits<uint64>::Max();
		};
		RememberLeft(bSummaryLeft, LeftSummary, Reg->SummaryLeftSince);
		RememberLeft(bOpaqueLeft, LeftOpaque, Reg->OpaqueLeftSince);
		const uint64 SummaryCoverage = Coverage(NewestRealSummaryFrame);
		const uint64 OpaqueCoverage = Coverage(NewestRealOpaqueFrame);
		const bool bSummaryCovered = bSummaryLeft && Judged(LeftSummary, SummaryCoverage, Reg->SummaryArrivals);
		const bool bOpaqueCovered = bOpaqueLeft && Judged(LeftOpaque, OpaqueCoverage, Reg->OpaqueArrivals);
		if (!bSummaryCovered && !bOpaqueCovered)
		{
			if (GCadenceStateCacheDebugLog != 0)
			{
				UE_CADENCE_LOG(Log, "[statecache] unconfirmed %ls: left at summary lf=%llu opaque lf=%llu (baseline lf=%llu), head lf=%llu, lag %llu/%llu gap %llu/%llu margin %llu, newest real summary lf=%lld opaque lf=%lld, server heard lf=%lld, %ls%ls: waiting",
					*Reg->Source->GetDebugName(), (unsigned long long)LeftSummary, (unsigned long long)LeftOpaque, (unsigned long long)Baseline, (unsigned long long)HeadFrame,
					(unsigned long long)Reg->SummaryArrivals.LagFrames, (unsigned long long)Reg->OpaqueArrivals.LagFrames, (unsigned long long)Reg->SummaryArrivals.GapFrames, (unsigned long long)Reg->OpaqueArrivals.GapFrames, (unsigned long long)Margin,
					(long long)NewestRealSummaryFrame, (long long)NewestRealOpaqueFrame, (long long)HeardLocal.Get(TNumericLimits<uint64>::Max()), bSummaryLeft ? TEXT("summary left ") : TEXT(""), bOpaqueLeft ? TEXT("opaque left") : TEXT(""));
			}
			continue;
		}
		/** Each covered channel's last real state lands at the newest capture the server is known past, the head frame's at the latest (the live slot's under cadence.StateCache.MispredictTimeout.WaitForCapture 0), and the resim runs from the older landing, so the frames that produced the change stay as predicted; in the live slot, with nothing to resim, under cadence.StateCache.MispredictTimeout.Resim 0 and for a run whose last predicted write left the history: no resim runs that write again, and a resim plays such a source back to what the head frame left on it. */
		const uint64 NewestLanding = (GCadenceStateMispredictTimeoutWaitForCapture != 0) ? HeadFrame : LiveFrame;
		auto Landing = [LiveFrame, NewestLanding, bWriteHeld](bool bCovered, uint64 CoverageFrame) { return bCovered ? ((GCadenceStateMispredictTimeoutResim != 0 && bWriteHeld) ? FMath::Min(CoverageFrame, NewestLanding) : LiveFrame) : TNumericLimits<uint64>::Max(); };
		if (ApplyMispredictTimeoutCorrection(SourceId, LiveFrame, Landing(bSummaryCovered, SummaryCoverage), Landing(bOpaqueCovered, OpaqueCoverage), TEXT("unconfirmed change")))
		{
			++NumStomped;
		}
	}
	return NumStomped;
}

void UCadenceStateCacheSubsystem::TakePendingGTResims(TArray<FCadenceGTResimTarget>& OutTargets)
{
	check(IsInGameThread());
	OutTargets = MoveTemp(PendingGTResims);
	PendingGTResims.Reset();
	PendingGTResimIndex.Reset();
}

void UCadenceStateCacheSubsystem::GetTrackedObjects(TArray<UObject*>& OutObjects) const
{
	OutObjects.Reset();
	for (const TPair<int32, TWeakObjectPtr<UObject>>& Pair : TrackedObjectsById)
	{
		if (UObject* Object = Pair.Value.Get())
		{
			OutObjects.Add(Object);
		}
	}
}

#if WITH_CHAOS_VISUAL_DEBUGGER
void UCadenceStateCacheSubsystem::ForEachTrackedSourceForVD(TFunctionRef<void(const ICadenceStateSource& Source, const UObject& Object)> Visit) const
{
	check(IsInGameThread());
	for (const TPair<int32, TWeakObjectPtr<UObject>>& Pair : TrackedObjectsById)
	{
		const UObject* Object = Pair.Value.Get();
		const FRegisteredSource* Reg = Sources.Find(Pair.Key);
		if (Object == nullptr || Reg == nullptr || !Reg->Source.IsValid() || !Reg->Source->IsValid_GameThread() || Reg->Source->IsAttached_GameThread())
		{
			continue;
		}
		Visit(*Reg->Source, *Object);
	}
}
#endif

void UCadenceStateCacheSubsystem::DiscardPendingGTResims()
{
	check(IsInGameThread());
	PendingGTResims.Reset();
	PendingGTResimIndex.Reset();
}

uint64 UCadenceStateCacheSubsystem::GetOldestRestorableFrame(uint64 HeadFrame) const
{
	/** The oldest capture still held, and under the variable frame no older than the oldest clock still held; before any capture, the ring's depth back from the head. */
	uint64 Oldest = CapturePoints.OldestFrame();
	if (Oldest == TNumericLimits<uint64>::Max())
	{
		const uint64 Depth = static_cast<uint64>(GetRingCapacity()) - 1;
		Oldest = (HeadFrame > Depth) ? (HeadFrame - Depth) : 0;
	}
	if (FrameMetas.HasAny())
	{
		Oldest = FMath::Max(Oldest, FrameMetas.OldestHeld() + 1);
	}
	return Oldest;
}

void UCadenceStateCacheSubsystem::RewindAllToFrame(uint64 RewindFrame, TArray<UObject*>& OutRestored, TArray<UObject*>& OutSkipped, uint64 LiveSlotFrame)
{
	check(IsInGameThread());
	UE::Cadence::FCadencePerfScope RewindScope(PerfCounters, UE::Cadence::EPerfPhase::Rewind);
	OutRestored.Reset();
	OutSkipped.Reset();

	/** Snapshotted: a restore can run gameplay that edits the registry and so the order. */
	RewindScratch = GetOrderedSources();
	const int64 RewindOrdinal = CapturePoints.FindOrdinal(RewindFrame);
	const uint64 OldestRestorable = OldestRestorableFrameHeld();

	for (const FOrderedSource& Entry : RewindScratch)
	{
		UObject* Object = Entry.Object.Get();
		FRegisteredSource* Reg = (Object != nullptr) ? Sources.Find(Entry.SourceId) : nullptr;
		if (Reg == nullptr || !Reg->bTracked || !Reg->Source.IsValid() || !Reg->Source->IsValid_GameThread())
		{
			continue;
		}
		const TSharedPtr<ICadenceStateSource> Source = Reg->Source;

		/** Skip attached sources: attached-since-recorded state cannot restore coherently, and the ring stopped being written. */
		if (Source->IsAttached_GameThread())
		{
			OutSkipped.Add(Object);
			continue;
		}

		/**
		 * The slot is the server's state where one landed, else the object's own prediction.
		 * A source nothing in the replay writes starts from the latest landed state at or before the rewind frame
		 * and is played forward from it.
		 * Any of them keeps the world coherent.
		 */
		const bool bPlayedBack = !Source->HasPredictedWriteSince_GameThread(OldestRestorable);
		/** The live slot is the stock path's: a played-back source keeps what the head frame left on it. */
		const FStateFrameEntry* StoredEntry = (bPlayedBack && RewindFrame != LiveSlotFrame) ? FindPlaybackSlot(Reg->Ring, RewindFrame) : SlotAtOrdinal(Reg->Ring, RewindOrdinal, RewindFrame);
		Reg->PlaybackLandedFrame = (bPlayedBack && StoredEntry != nullptr && IsLandedSlot(*StoredEntry)) ? StoredEntry->Frame : TNumericLimits<uint64>::Max();
		if (StoredEntry == nullptr)
		{
			OutSkipped.Add(Object);
			continue;
		}
		/** Copied before the callouts: a restore can run gameplay that edits the registry and moves the slot. */
		ScratchSummary = StoredEntry->State.Summary;
		ScratchOpaque = StoredEntry->State.Opaque;

		/** The dependent of the rewind frame's own capture first: the state is relative to it. */
		RestoreDependentTransform(Entry.SourceId, RewindOrdinal, RewindFrame, LiveSlotFrame);

		if (!Source->RestoreState_GameThread(ScratchSummary))
		{
			OutSkipped.Add(Object);
			continue;
		}

		/** Opaque after the transform: a correction carries position, not model state. */
		Source->LoadOpaqueState_GameThread(ScratchOpaque);
		Source->OnRewound_GameThread();
		OutRestored.Add(Object);
	}
}

bool UCadenceStateCacheSubsystem::TryConsumeAuthoritativeOpaqueState(const UObject* Object, uint64 LocalFrame, TConstArrayView<uint8> Bytes, int64 ServerStamp)
{
	LLM_SCOPE_BYTAG(Cadence_StateCache);
	check(IsInGameThread());
	UE::Cadence::FCadencePerfScope ReceiveScope(PerfCounters, UE::Cadence::EPerfPhase::Receive);

	if (GCadenceStateReplicationEnable == 0)
	{
		return false;
	}

	/** Suppression requires a correction: the GT resim that would apply a claimed state must be running. */
	if (!UCadenceSubsystem::IsGameThreadResimEnabled())
	{
		return false;
	}

	const int32 SourceId = FindSourceIdForObject(Object);
	FRegisteredSource* Reg = FindSource(Object);
	if (Reg == nullptr)
	{
		return false;
	}
	const int64 Ordinal = CapturePoints.FindLandingOrdinal(LocalFrame);
	if (Ordinal != INDEX_NONE)
	{
		LocalFrame = CapturePoints.PointAt(Ordinal)->Frame;
	}
	else if (IsOlderThanHistory(LocalFrame))
	{
		return CorrectPastHistory(SourceId, *Reg, LocalFrame, ServerStamp, nullptr, Bytes);
	}
	FStateFrameEntry* Slot = SlotAtOrdinal(Reg->Ring, Ordinal, LocalFrame);
	if (Slot == nullptr)
	{
		/** No cached prediction (warm-up or evicted): the stock path applies it, and it is still the newest real state a later silence is judged against. */
		const uint64 OldestClearedTimeoutCorrection = NoteRealArrival(*Reg, LocalFrame, /*bOpaque*/ true);
		if (Reg->LastRealOpaqueFrame == TNumericLimits<uint64>::Max() || LocalFrame >= Reg->LastRealOpaqueFrame)
		{
			Reg->LastRealOpaque.Reset();
			Reg->LastRealOpaque.Append(Bytes.GetData(), Bytes.Num());
			Reg->LastRealOpaqueFrame = LocalFrame;
		}
		/** A timeout correction this state cleared had moved the object onto the baseline; with no slot of this frame to resim from, the resim starts at the oldest restored prediction. */
		if (OldestClearedTimeoutCorrection != TNumericLimits<uint64>::Max())
		{
			if (UObject* Tracked = TrackedObjectsById.FindRef(SourceId).Get())
			{
				QueueGTResim(Tracked, OldestClearedTimeoutCorrection);
			}
		}
		return false;
	}

	/** A prediction a coalesced resim stepped over is the forward pass's, not the resim's: the state is applied as a mismatch and not counted as a compare. */
	const bool bStale = CapturePoints.IsStaleAt(Ordinal);
	const bool bJudgesBlend = Slot->OpaqueProvenance == ECadenceProvenance::Predicted && GCadenceResimCoalescingInterpolatedOpaque == 3 && Slot->FoldedJudgeOpaque.IsSet();
	const bool bMatches = !bStale && Reg->Source->OpaqueStatesMatch_GameThread(bJudgesBlend ? Slot->FoldedJudgeOpaque.GetValue() : Slot->State.Opaque, Bytes);
	/** A repeat of real bytes compares the server with itself, not with the prediction they replaced. */
	if (Slot->OpaqueProvenance == ECadenceProvenance::Predicted && !bStale)
	{
		++Counters.NumOpaqueCompares;
		Counters.NumOpaqueMismatches += bMatches ? 0 : 1;
	}
	const bool bClearedTimeoutCorrection = NoteRealArrival(*Reg, LocalFrame, /*bOpaque*/ true) != TNumericLimits<uint64>::Max();
	if (Reg->LastRealOpaqueFrame == TNumericLimits<uint64>::Max() || LocalFrame >= Reg->LastRealOpaqueFrame)
	{
		Reg->LastRealOpaque.Reset();
		Reg->LastRealOpaque.Append(Bytes.GetData(), Bytes.Num());
		Reg->LastRealOpaqueFrame = LocalFrame;
	}
	/** Broadcast once this function is done with Reg and Slot, so a listener may change the registry. */
	TOptional<FCadenceCorrectionReport> Report;
	if (UE::Cadence::Reports::IsEnabled())
	{
		Report.Emplace();
		Report->World = GetWorld();
		Report->Object = Object;
		Report->LocalFrame = LocalFrame;
		Report->bOpaque = true;
		Report->bOpaqueMatched = bMatches;
		Report->bAboveThreshold = !bMatches;
	}
	ON_SCOPE_EXIT
	{
		if (Report.IsSet())
		{
			UE::Cadence::Reports::BroadcastCorrection(*Report);
		}
	};
	/** A mismatch already recorded for the slot stands until a resim consumes it: a repeat of the same server state compares equal to itself, not to the prediction it replaced. */
	const bool bMismatchStands = Slot->OpaqueProvenance != ECadenceProvenance::Predicted && !Slot->bOpaqueMatched;
	LLM_SCOPE_BYTAG(Cadence_StateCache);
	/** The prediction the server's bytes replace is kept for the judge after alignment and the restore on a skip; a later landing on the slot keeps the first. A timeout correction's kept prediction goes: the head was rebuilt from the baseline since, so a match with it would skip the resim that puts the head on the real state. */
	if (Slot->OpaqueProvenance == ECadenceProvenance::Predicted && !Slot->PredictedOpaque.IsSet())
	{
		Slot->PredictedOpaque = Slot->State.Opaque;
	}
	else if (Slot->OpaqueProvenance == ECadenceProvenance::TimeoutCorrected)
	{
		Slot->PredictedOpaque.Reset();
		Slot->FoldedJudgeOpaque.Reset();
	}
	Slot->State.Opaque.Reset();
	Slot->State.Opaque.Append(Bytes.GetData(), Bytes.Num());
	/** The opaque state reaches a client with the <predicts> payload alone. */
	Slot->OpaqueProvenance = ECadenceProvenance::Payload;
	Slot->bOpaqueMatched = bMatches && !bMismatchStands;
	/** The payload stream's position, for a replicated transform waiting on the payload's copy of its write. */
	NotePayloadServerFrame(ServerStamp);
	CapturePoints.CommitBoundaryAt(Ordinal);
	NoteLandingLag(CapturePoints.PointAt(Ordinal)->Frame);

	if (GCadenceStateCacheDebugLog != 0)
	{
		UE_CADENCE_LOG(Log, "[statecache] %ls opaque state for '%ls' at lf=%llu", bMatches ? TEXT("CONFIRMED") : TEXT("MISPREDICT"), *Reg->Source->GetDebugName(), LocalFrame);
	}

	const bool bResimAlways = UCadenceSubsystem::IsVariableFrame(GetWorld()) && UCadenceSubsystem::IsVariableFrameResimAlways(GetWorld());
	/** A timeout correction this state clears had moved the object onto the baseline; the resim from here puts it back on the restored prediction. */
	if (!bMatches || bResimAlways || GCadenceStateForceMispredict != 0 || bClearedTimeoutCorrection)
	{
		if (UObject* Tracked = TrackedObjectsById.FindRef(SourceId).Get())
		{
			/** A payload in a capture a coalesced resim stepped over rewinds from the recomputed capture before it; with none held, or none this source has a slot at, it waits in its slot for the next. */
			uint64 RewindFrame = LocalFrame;
			if (bStale)
			{
				const int64 FreshOrdinal = FreshOrdinalAtOrBefore(Ordinal);
				if (FreshOrdinal == INDEX_NONE || SlotAtOrdinal(Reg->Ring, FreshOrdinal, CapturePoints.PointAt(FreshOrdinal)->Frame) == nullptr)
				{
					/** Nothing to resim from: declined, so the stock write applies the bytes at the head now, while the slot keeps them for the next state. */
					++Counters.NumRewindsSkippedStaleHistory;
					return false;
				}
				RewindFrame = CapturePoints.PointAt(FreshOrdinal)->Frame;
			}
			QueueGTResim(Tracked, RewindFrame, /*bReplaysInput*/ false, /*bLandsLater*/ bStale);
		}
	}
	return true;
}

void UCadenceStateCacheSubsystem::NotePayloadServerFrame(int64 ServerFrame)
{
	check(IsInGameThread());
	if (ServerFrame > 0 && ServerFrame > static_cast<int64>(NewestPayloadServerFrame))
	{
		NewestPayloadServerFrame = static_cast<int32>(ServerFrame);
	}
}

void UCadenceStateCacheSubsystem::LandStatesThePayloadLeftOut()
{
	check(IsInGameThread());
	const UWorld* World = GetWorld();
	if (LeftToPayloadStates.IsEmpty() || World == nullptr)
	{
		return;
	}
	const double WaitSeconds = (static_cast<double>(GCadenceTransformWaitsForPayloadSteps) + 1.0) * UCadenceSubsystem::GetPhysicsStepSeconds(World);
	const double NowSeconds = World->GetTimeSeconds();
	TArray<TPair<TWeakObjectPtr<const UObject>, FLeftToPayloadState>, TInlineAllocator<4>> ToLand;
	for (TMap<TObjectKey<const UObject>, FLeftToPayloadState>::TIterator It(LeftToPayloadStates); It; ++It)
	{
		const UObject* Object = It.Key().ResolveObjectPtr();
		if (Object == nullptr)
		{
			It.RemoveCurrent();
			continue;
		}
		/** The payload's copy would have come with the payload of that frame or the next: the stream a step past it, or the wait run out with no payload at all, the write was not the payload's to carry. */
		const bool bPayloadPassed = NewestPayloadServerFrame == INDEX_NONE || StampStepsFromTo(It.Value().ServerFrame, NewestPayloadServerFrame) >= 1.0;
		if (bPayloadPassed || NowSeconds - It.Value().KeptAtSeconds > WaitSeconds)
		{
			ToLand.Emplace(Object, It.Value());
			It.RemoveCurrent();
		}
	}

	for (const TPair<TWeakObjectPtr<const UObject>, FLeftToPayloadState>& Pair : ToLand)
	{
		if (const UObject* Object = Pair.Key.Get())
		{
			LandKeptState(Object, Pair.Value);
		}
	}
}

void UCadenceStateCacheSubsystem::LandKeptState(const UObject* Object, const FLeftToPayloadState& Kept)
{
	TGuardValue<bool> LandingGuard(bLandingLeftToPayloadState, true);
	UE_CLOGF(GCadenceStateCacheDebugLog != 0, LogCadence, Log, "[statecache] recv %ls sf=%d: landing the replicated state kept for the payload's copy", *GetNameSafe(Object), Kept.ServerFrame);
	++Counters.NumReplicationLandedAfterPayloadWait;
	if (!ConsumeAuthoritativeState(Object, Kept.ServerFrame, Kept.Location, Kept.Rotation, Kept.Scale.GetPtrOrNull(), Kept.LinearVelocity.GetPtrOrNull(), Kept.AngularVelocity.GetPtrOrNull(), Kept.bSleeping.GetPtrOrNull(), ECadenceProvenance::Replication))
	{
		/** Declined: the stock path that applies a declined state ran when this one was kept, so the source takes it here. */
		ApplyKeptStateThroughSource(Object, Kept);
	}
}

void UCadenceStateCacheSubsystem::ApplyKeptStateThroughSource(const UObject* Object, const FLeftToPayloadState& Kept)
{
	/** An attached or invalid source is the stock path's alone and keeps what it has. */
	const FRegisteredSource* Reg = FindSource(Object);
	const TSharedPtr<ICadenceStateSource> Source = (Reg != nullptr) ? Reg->Source : nullptr;
	FCadenceBodyState State;
	if (!Source.IsValid() || !Source->IsValid_GameThread() || Source->IsAttached_GameThread() || !Source->ReadState_GameThread(State))
	{
		return;
	}
	State.X = Kept.Location;
	State.R = Kept.Rotation;
	State.S = Kept.Scale.Get(State.S);
	State.V = Kept.LinearVelocity.Get(State.V);
	State.W = Kept.AngularVelocity.Get(State.W);
	State.bSleeping = Kept.bSleeping.Get(State.bSleeping);
	if (Source->RestoreState_GameThread(State))
	{
		Source->OnRewound_GameThread();
	}
}

bool UCadenceStateCacheSubsystem::MapServerFrameToLocal(int64 ServerFrame, uint64& OutLocalFrame, bool bAtOrBefore) const
{
	check(IsInGameThread());

	if (ServerFrame <= 0)
	{
		return false;
	}

	if (UCadenceSubsystem::IsVariableFrame(GetWorld()))
	{
		if (!FrameMetas.HasAny())
		{
			return false;
		}
		/** The same frame mapped again under the same clocks, as a batch of states from one server frame is: the last answer stands; the at-or-before mapping, asked once per judge, is not kept. */
		if (!bAtOrBefore && ServerFrame == MappedServerFrame && FrameMetas.Newest() == MappedNewestClock)
		{
			OutLocalFrame = MappedLocalFrame;
			return true;
		}

		/** The server's instant in steps: its step plus the fraction of the next step its game thread had run. */
		int64 ServerStep = 0;
		double ServerFraction = 0.0;
		UCadenceSubsystem::DecodeStamp(ServerFrame, ServerStep, ServerFraction);
		if (ServerStep <= 0)
		{
			return false;
		}
		const double StepSeconds = UCadenceSubsystem::GetPhysicsStepSeconds(GetWorld());
		const double ServerInstant = static_cast<double>(ServerStep) + ServerFraction;

		/** The earliest slot at or past the server's instant, found by bisection since slot instants grow with the frame; a slot without a stamp counts as before the instant. */
		const uint64 Newest = FrameMetas.Newest();
		auto Answer = [this, ServerFrame, bAtOrBefore](uint64 LocalFrame, uint64& Out)
		{
			if (bAtOrBefore)
			{
				Out = LocalFrame;
				return true;
			}
			return RememberMapping(ServerFrame, LocalFrame, Out);
		};
		auto InstantOf = [this, StepSeconds](uint64 Frame, double& OutInstant)
		{
			const FCadenceFrameMeta* Meta = FrameMetas.Find(Frame);
			if (Meta == nullptr || Meta->ServerStamp == INDEX_NONE)
			{
				return false;
			}
			OutInstant = static_cast<double>(Meta->ServerStamp) + ((StepSeconds <= 0.0) ? 0.0 : Meta->CarrySeconds / StepSeconds);
			return true;
		};
		uint64 Low = FrameMetas.OldestHeld();
		uint64 High = Newest + 1;
		while (Low < High)
		{
			const uint64 Mid = Low + (High - Low) / 2;
			double MidInstant = 0.0;
			if (InstantOf(Mid, MidInstant) && MidInstant >= ServerInstant)
			{
				High = Mid;
			}
			else
			{
				Low = Mid + 1;
			}
		}
		double FoundInstant = 0.0;
		if (Low <= Newest && InstantOf(Low, FoundInstant) && FoundInstant >= ServerInstant)
		{
			/** At or before: the newest clock not past the instant, the frame before the one found when a clock is held for it, the one found when it sits at the instant itself. */
			if (bAtOrBefore && FoundInstant > ServerInstant)
			{
				double HeldInstant = 0.0;
				if (Low == 0 || !InstantOf(Low - 1, HeldInstant))
				{
					return false;
				}
				OutLocalFrame = Low - 1;
				return true;
			}
			/** The oldest stamped clock answers for the frame before it alone: an instant further back than that frame's length belongs to a frame no longer held, which lands nowhere and corrects the head. */
			double BeforeInstant = 0.0;
			const bool bFirstStamped = (Low == 0) || !InstantOf(Low - 1, BeforeInstant);
			const FCadenceFrameMeta* FirstMeta = bFirstStamped ? FrameMetas.Find(Low) : nullptr;
			const double FrameSteps = (FirstMeta != nullptr && StepSeconds > 0.0) ? FirstMeta->FrameDt / StepSeconds : 0.0;
			if (bFirstStamped && FoundInstant - ServerInstant > FrameSteps)
			{
				/** No clock places it: the frame before the oldest clock, which lands in the first capture the alignment step has a clock for, or corrects the head below every capture. */
				if (Low == 0)
				{
					return false;
				}
				return Answer(Low - 1, OutLocalFrame);
			}
			/** Frames that share the instant (a dispatch cap left them no time) hold the same state: the oldest of them, the first whose clock reached the instant, answers, so the later ones stay inside the resim rather than at the head slot. */
			return Answer(Low, OutLocalFrame);
		}
		/** Past every recorded slot: the live one is the first that can hold it, once the clocks carry stamps at all. */
		double NewestInstant = 0.0;
		if (InstantOf(Newest, NewestInstant))
		{
			return Answer(bAtOrBefore ? Newest : Newest + 1, OutLocalFrame);
		}
		return false;
	}

	/** Unset offset != offset of 0: pre-handshake has no server-to-local mapping. */
	const TOptional<int32> Offset = UE::Cadence::GetTickOffset(GetWorld());
	if (!Offset.IsSet())
	{
		return false;
	}

	const int64 LocalFrame64 = ServerFrame - static_cast<int64>(Offset.GetValue());
	if (LocalFrame64 < 0)
	{
		return false;
	}
	OutLocalFrame = static_cast<uint64>(LocalFrame64);
	return true;
}

bool UCadenceStateCacheSubsystem::RememberMapping(int64 ServerFrame, uint64 LocalFrame, uint64& OutLocalFrame) const
{
	MappedServerFrame = ServerFrame;
	MappedLocalFrame = LocalFrame;
	MappedNewestClock = FrameMetas.Newest();
	OutLocalFrame = LocalFrame;
	return true;
}

const FCadenceFrameMeta* UCadenceStateCacheSubsystem::FindFrameMeta(uint64 Frame) const
{
	return FrameMetas.Find(Frame);
}

void UCadenceStateCacheSubsystem::SetFrameMeta(uint64 Frame, const FCadenceFrameMeta& InMeta)
{
	check(IsInGameThread());

	{
		LLM_SCOPE_BYTAG(Cadence_StateCache);
		FrameMetas.SetCapacity(GetFrameRecordCapacity());
	}

	/** A state consumed, or an input edge noted, before the frame's clock was written stays noted. */
	const FCadenceFrameMeta* Held = FrameMetas.Find(Frame);
	const int64 KeptAuthoritativeStamp = Held ? Held->AuthoritativeStamp : static_cast<int64>(INDEX_NONE);
	const FCadenceInputEdgeMarks KeptInputEdges = Held != nullptr ? Held->InputEdges : FCadenceInputEdgeMarks();
	FCadenceFrameMeta& Meta = FrameMetas.Claim(Frame);
	Meta = InMeta;
	Meta.Frame = Frame;
	Meta.AuthoritativeStamp = KeptAuthoritativeStamp;
	Meta.InputEdges = KeptInputEdges;
	if (const FCadenceInputEdgeMarks* Pending = PendingInputEdges.Find(Frame))
	{
		Meta.InputEdges.Merge(*Pending);
		PendingInputEdges.Remove(Frame);
	}
}

void UCadenceStateCacheSubsystem::ShiftFrameStamps(int64 Delta)
{
	check(IsInGameThread());
	if (Delta == 0)
	{
		return;
	}
	MappedServerFrame = INDEX_NONE;
	/** The heard frame's slot was mapped under the clocks before the shift: it maps again under the new ones. */
	HeardFrameMapped = TNumericLimits<uint64>::Max();
	HeardLocalFrame = TNumericLimits<uint64>::Max();
	/** The offset re-labels the local timeline: the clocks and the stamps noted on it move together, so what was recorded keeps its relations and only a new arrival maps by the new offset. */
	auto Shifted = [Delta](int64 Encoded)
	{
		int64 Step = 0;
		double Fraction = 0.0;
		UCadenceSubsystem::DecodeStamp(Encoded, Step, Fraction);
		return UCadenceSubsystem::EncodeStamp(Step + Delta, Fraction);
	};
	for (FCadenceFrameMeta& Meta : FrameMetas.GetSlots())
	{
		if (Meta.Frame == TNumericLimits<uint64>::Max())
		{
			continue;
		}
		if (Meta.ServerStamp != INDEX_NONE)
		{
			Meta.ServerStamp += Delta;
		}
		if (Meta.AuthoritativeStamp != INDEX_NONE)
		{
			Meta.AuthoritativeStamp = Shifted(Meta.AuthoritativeStamp);
		}
	}
	for (TPair<int32, FRegisteredSource>& Pair : Sources)
	{
		for (FStateFrameEntry& Slot : Pair.Value.Ring.Slots)
		{
			if (Slot.AuthoritativeStamp != INDEX_NONE)
			{
				Slot.AuthoritativeStamp = Shifted(Slot.AuthoritativeStamp);
			}
		}
	}
}

void UCadenceStateCacheSubsystem::NoteAuthoritativeStamp(uint64 LocalFrame, int64 ServerFrame)
{
	check(IsInGameThread());

	{
		LLM_SCOPE_BYTAG(Cadence_StateCache);
		FrameMetas.SetCapacity(GetFrameRecordCapacity());
	}

	/** A slot ahead of the recorded clocks (the live one) gets an entry holding only the stamp, not counted as the newest clock; SetFrameMeta fills the rest when its frame ends. */
	FCadenceFrameMeta& Meta = FrameMetas.SlotFor(LocalFrame);
	if (Meta.Frame != LocalFrame)
	{
		if (Meta.Frame != TNumericLimits<uint64>::Max() && Meta.Frame > LocalFrame)
		{
			return;
		}
		Meta = FCadenceFrameMeta();
		Meta.Frame = LocalFrame;
	}
	Meta.AuthoritativeStamp = ServerFrame;
}

void UCadenceStateCacheSubsystem::NoteAuthoritativeStamp(const UObject* Object, uint64 LocalFrame, int64 ServerFrame)
{
	check(IsInGameThread());
	/** The stamp belongs to the capture the frame lands in, where its state is compared and aligned. */
	const int64 Ordinal = CapturePoints.FindLandingOrdinal(LocalFrame);
	const uint64 CaptureFrame = (Ordinal != INDEX_NONE) ? CapturePoints.PointAt(Ordinal)->Frame : LocalFrame;
	NoteAuthoritativeStamp(CaptureFrame, ServerFrame);
	FRegisteredSource* Reg = FindSource(Object);
	if (FStateFrameEntry* Slot = Reg ? SlotAtOrdinal(Reg->Ring, Ordinal, CaptureFrame) : nullptr)
	{
		Slot->AuthoritativeStamp = ServerFrame;
	}
}

void UCadenceStateCacheSubsystem::GetAuthoritativeObjectsAtFrame(uint64 Frame, TArray<UObject*>& OutObjects, TArray<int64>* OutStamps, TArray<bool>* OutAlignsNothing) const
{
	check(IsInGameThread());
	OutObjects.Reset();
	if (OutStamps != nullptr)
	{
		OutStamps->Reset();
	}
	if (OutAlignsNothing != nullptr)
	{
		OutAlignsNothing->Reset();
	}
	const int64 Ordinal = CapturePoints.FindOrdinal(Frame);
	if (Ordinal == INDEX_NONE)
	{
		return;
	}

	for (const TPair<int32, TWeakObjectPtr<UObject>>& Pair : TrackedObjectsById)
	{
		UObject* Object = Pair.Value.Get();
		const FRegisteredSource* Reg = Sources.Find(Pair.Key);
		if (Object == nullptr || Reg == nullptr)
		{
			continue;
		}

		const FStateFrameEntry* Slot = SlotAtOrdinal(const_cast<FSourceRing&>(Reg->Ring), Ordinal, Frame);
		if (Slot != nullptr && (Slot->SummaryProvenance != ECadenceProvenance::Predicted || Slot->OpaqueProvenance != ECadenceProvenance::Predicted))
		{
			OutObjects.Add(Object);
			if (OutStamps != nullptr)
			{
				OutStamps->Add(Slot->AuthoritativeStamp);
			}
			if (OutAlignsNothing != nullptr)
			{
				/** A timeout-corrected summary, or a timeout-corrected opaque state beside a predicted summary, was written at the slot's instant: no server instant to align from; a source of flags and counts alone beside a predicted summary has nothing the step integrates. */
				OutAlignsNothing->Add(Slot->SummaryProvenance == ECadenceProvenance::TimeoutCorrected || (Slot->SummaryProvenance == ECadenceProvenance::Predicted && Slot->OpaqueProvenance == ECadenceProvenance::TimeoutCorrected)
					|| (Slot->SummaryProvenance == ECadenceProvenance::Predicted && Reg->Source.IsValid() && !Reg->Source->HasStateToAlign_GameThread()));
			}
		}
	}
}

void UCadenceStateCacheSubsystem::SavePredictedOpaqueForAlignment(uint64 Frame, TConstArrayView<UObject*> MovedObjects)
{
	LLM_SCOPE_BYTAG(Cadence_StateCache);
	check(IsInGameThread());
	AlignedOpaques.Reset();
	const int64 Ordinal = CapturePoints.FindOrdinal(Frame);
	if (Ordinal == INDEX_NONE)
	{
		return;
	}
	const uint64 OldestRestorable = OldestRestorableFrameHeld();
	for (UObject* Object : MovedObjects)
	{
		const int32 SourceId = FindSourceIdForObject(Object);
		const FRegisteredSource* Reg = (SourceId != INDEX_NONE) ? Sources.Find(SourceId) : nullptr;
		if (Reg == nullptr || !Reg->bTracked)
		{
			continue;
		}
		const FStateFrameEntry* SlotPtr = SlotAtOrdinal(const_cast<FSourceRing&>(Reg->Ring), Ordinal, Frame);
		if (SlotPtr == nullptr)
		{
			continue;
		}
		const FStateFrameEntry& Slot = *SlotPtr;
		/** The rewind left an attached source where it was, so nothing of the slot goes back onto it. */
		if (Reg->Source.IsValid() && Reg->Source->IsAttached_GameThread())
		{
			continue;
		}
		/**
		 * A played-back source holds its landed history, which the step never writes:
		 * the slot's own capture stays off it.
		 */
		if (Reg->Source.IsValid() && !Reg->Source->HasPredictedWriteSince_GameThread(OldestRestorable))
		{
			continue;
		}
		/** After the rewind the object holds the slot, which is the client's prediction wherever the server sent nothing; a timeout-corrected state stands at the slot's instant as the prediction does, so both go back after the step and only a received state is moved by it. */
		FAlignedOpaque Kept;
		Kept.Object = Object;
		if (!IsLandedSlot(Slot))
		{
			Kept.Summary = Slot.State.Summary;
		}
		if ((Slot.OpaqueProvenance == ECadenceProvenance::Predicted || Slot.OpaqueProvenance == ECadenceProvenance::TimeoutCorrected) && !Slot.State.Opaque.IsEmpty())
		{
			Kept.Opaque = Slot.State.Opaque;
		}
		if (Kept.Summary.IsSet() || Kept.Opaque.IsSet())
		{
			AlignedOpaques.Add(MoveTemp(Kept));
		}
	}
}

void UCadenceStateCacheSubsystem::RestorePredictedOpaqueAfterAlignment()
{
	check(IsInGameThread());
	for (const FAlignedOpaque& Aligned : AlignedOpaques)
	{
		/** Copied before the callouts: a restore can run gameplay that edits the registry. */
		const FRegisteredSource* Reg = FindSource(Aligned.Object.Get());
		const TSharedPtr<ICadenceStateSource> Source = Reg ? Reg->Source : nullptr;
		if (!Source.IsValid())
		{
			continue;
		}
		if (Aligned.Summary.IsSet())
		{
			Source->RestoreState_GameThread(Aligned.Summary.GetValue());
		}
		if (Aligned.Opaque.IsSet())
		{
			Source->LoadOpaqueState_GameThread(Aligned.Opaque.GetValue());
		}
	}
	AlignedOpaques.Reset();
}

void UCadenceStateCacheSubsystem::SaveLiveStates(TConstArrayView<UObject*> Objects, TArray<FCadenceLiveState>& OutStates) const
{
	check(IsInGameThread());
	OutStates.Reset();
	for (UObject* Object : Objects)
	{
		const FRegisteredSource* Reg = Sources.Find(FindSourceIdForObject(Object));
		if (Reg == nullptr || !Reg->Source.IsValid() || !Reg->Source->IsValid_GameThread())
		{
			continue;
		}
		FCadenceLiveState& State = OutStates.AddDefaulted_GetRef();
		State.Object = Object;
		FCadenceBodyState Summary;
		if (Reg->Source->ReadState_GameThread(Summary))
		{
			State.Summary = Summary;
		}
		Reg->Source->SaveOpaqueState_GameThread(State.Opaque);
	}
}

void UCadenceStateCacheSubsystem::RestoreLiveStates(TConstArrayView<FCadenceLiveState> States)
{
	check(IsInGameThread());
	for (const FCadenceLiveState& State : States)
	{
		/** Copied before the callouts: a restore can run gameplay that edits the registry. */
		const FRegisteredSource* Reg = FindSource(State.Object.Get());
		const TSharedPtr<ICadenceStateSource> Source = (Reg != nullptr) ? Reg->Source : nullptr;
		if (!Source.IsValid())
		{
			continue;
		}
		if (State.Summary.IsSet())
		{
			Source->RestoreState_GameThread(State.Summary.GetValue());
		}
		if (!State.Opaque.IsEmpty())
		{
			Source->LoadOpaqueState_GameThread(State.Opaque);
		}
	}
}

bool UCadenceStateCacheSubsystem::ReadAuthoritativeSlot(const UObject* Object, uint64 Frame, FCadenceAuthoritativeSlot& OutSlot) const
{
	check(IsInGameThread());
	const int32 SourceId = FindSourceIdForObject(Object);
	const FRegisteredSource* Reg = (SourceId != INDEX_NONE) ? Sources.Find(SourceId) : nullptr;
	const FStateFrameEntry* SlotPtr = Reg ? FindLandingSlot(Reg->Ring, Frame) : nullptr;
	if (SlotPtr == nullptr)
	{
		return false;
	}
	const FStateFrameEntry& Slot = *SlotPtr;
	OutSlot.bSummaryAuthoritative = Slot.SummaryProvenance != ECadenceProvenance::Predicted;
	OutSlot.bSummaryDiverged = Slot.bSummaryDiverged;
	OutSlot.bOpaqueAuthoritative = Slot.OpaqueProvenance != ECadenceProvenance::Predicted;
	OutSlot.bOpaqueMatched = Slot.bOpaqueMatched;
	OutSlot.PredictedSummary = Slot.PredictedSummary;
	OutSlot.AuthoritativeStamp = Slot.AuthoritativeStamp;
	OutSlot.bTimeoutCorrected = Slot.SummaryProvenance == ECadenceProvenance::TimeoutCorrected || Slot.OpaqueProvenance == ECadenceProvenance::TimeoutCorrected;
	OutSlot.ComparedFields = Reg->Source.IsValid() ? Reg->Source->GetComparedFields() : ECadenceStateFields::None;
	/** The server's move per step since its previous landing, whatever lies between the two: a state that stopped moving gets no later landing to correct what a skip leaves. */
	OutSlot.ServerMovedCm = -1.0;
	if (OutSlot.bSummaryAuthoritative)
	{
		for (int64 Earlier = CapturePoints.FindLandingOrdinal(Frame) - 1; Earlier != INDEX_NONE && Earlier >= CapturePoints.Oldest(); --Earlier)
		{
			const FStateFrameEntry* EarlierSlot = SlotAtOrdinal(const_cast<FSourceRing&>(Reg->Ring), Earlier, CapturePoints.PointAt(Earlier)->Frame);
			if (EarlierSlot != nullptr && EarlierSlot->SummaryProvenance != ECadenceProvenance::Predicted)
			{
				OutSlot.ServerMovedCm = FVector::Dist(Slot.State.Summary.X, EarlierSlot->State.Summary.X) / StepsBetweenLandings(Slot.SummaryServerFrame, EarlierSlot->SummaryServerFrame);
				break;
			}
		}
	}
	return true;
}

bool UCadenceStateCacheSubsystem::ForcesMispredicts()
{
	return GCadenceStateForceMispredict != 0;
}

TOptional<bool> UCadenceStateCacheSubsystem::JudgeAlignedOpaqueState(const UObject* Object, uint64 Frame, double FractionTolerance, FString* OutDifferences)
{
	check(IsInGameThread());
	FRegisteredSource* Reg = FindSource(Object);
	const int64 Ordinal = CapturePoints.FindLandingOrdinal(Frame);
	FStateFrameEntry* Slot = (Reg != nullptr && Ordinal != INDEX_NONE) ? SlotAtOrdinal(Reg->Ring, Ordinal, CapturePoints.PointAt(Ordinal)->Frame) : nullptr;
	if (Slot == nullptr || Slot->OpaqueProvenance != ECadenceProvenance::Payload || !Slot->PredictedOpaque.IsSet() || !Reg->Source.IsValid() || !Reg->Source->CanJudgeAlignedOpaqueState_GameThread())
	{
		return TOptional<bool>();
	}
	/** Copied before the callouts: a source may edit the registry. */
	const TSharedPtr<ICadenceStateSource> Source = Reg->Source;
	TArray<uint8> Aligned;
	Source->SaveOpaqueState_GameThread(Aligned);
	if (Aligned.IsEmpty())
	{
		return TOptional<bool>();
	}
	/** The server's previous landing for the object: what its state moved by per step since then is the scale a difference is judged against. */
	TConstArrayView<uint8> PreviousLanded;
	double StepsSincePreviousLanded = 1.0;
	for (int64 Earlier = Ordinal - 1; Earlier != INDEX_NONE && Earlier >= CapturePoints.Oldest(); --Earlier)
	{
		const FStateFrameEntry* EarlierSlot = SlotAtOrdinal(Reg->Ring, Earlier, CapturePoints.PointAt(Earlier)->Frame);
		if (EarlierSlot != nullptr && EarlierSlot->OpaqueProvenance == ECadenceProvenance::Payload)
		{
			PreviousLanded = EarlierSlot->State.Opaque;
			StepsSincePreviousLanded = StepsBetweenLandings(Slot->AuthoritativeStamp, EarlierSlot->AuthoritativeStamp);
			break;
		}
	}
	const bool bJudgesBlend = GCadenceResimCoalescingInterpolatedOpaque == 3 && Slot->FoldedJudgeOpaque.IsSet();
	if (bJudgesBlend)
	{
		++Counters.NumOpaqueJudgedAgainstBlend;
	}
	const TArray<uint8>& Predicted = bJudgesBlend ? Slot->FoldedJudgeOpaque.GetValue() : Slot->PredictedOpaque.GetValue();
	const bool bMatches = Source->JudgeAlignedOpaqueState_GameThread(Predicted, Aligned, Slot->State.Opaque, PreviousLanded, StepsSincePreviousLanded, FractionTolerance, OutDifferences);
	Reg = FindSource(Object);
	Slot = (Reg != nullptr) ? SlotAtOrdinal(Reg->Ring, Ordinal, CapturePoints.PointAt(Ordinal)->Frame) : nullptr;
	if (Slot != nullptr)
	{
		Slot->bOpaqueMatched = bMatches;
	}
	return bMatches;
}

bool UCadenceStateCacheSubsystem::ReadCachedState(const UObject* Object, uint64 Frame, FCadenceBodyState& OutState) const
{
	check(IsInGameThread());
	const int32 SourceId = FindSourceIdForObject(Object);
	const FRegisteredSource* Reg = (SourceId != INDEX_NONE) ? Sources.Find(SourceId) : nullptr;
	const FStateFrameEntry* SlotPtr = Reg ? FindLandingSlot(Reg->Ring, Frame) : nullptr;
	if (SlotPtr == nullptr)
	{
		return false;
	}
	const FStateFrameEntry& Slot = *SlotPtr;
	OutState = Slot.State.Summary;
	return true;
}

void UCadenceStateCacheSubsystem::GetMemoryFootprint(UE::Cadence::FCadenceMemoryFootprint& OutFootprint) const
{
	uint64 SlotBytes = 0;
	uint64 OpaqueBytes = 0;
	uint64 NumSlots = 0;
	uint64 NumOpaque = 0;
	uint64 RegistryBytes = Sources.GetAllocatedSize() + ObjectToSourceId.GetAllocatedSize() + TrackedObjectsById.GetAllocatedSize()
		+ ProviderTrackedObjects.GetAllocatedSize() + PredictedWritesBeforeRegistration.GetAllocatedSize() + TrackingProviders.GetAllocatedSize();
	for (const TPair<int32, FRegisteredSource>& Pair : Sources)
	{
		const FRegisteredSource& Reg = Pair.Value;
		SlotBytes += Reg.Ring.Slots.GetAllocatedSize() + Reg.Ring.DependentTransforms.GetAllocatedSize();
		NumSlots += Reg.Ring.Slots.Num();
		for (const FStateFrameEntry& Slot : Reg.Ring.Slots)
		{
			const uint64 Bytes = Slot.State.Opaque.GetAllocatedSize() + (Slot.PredictedOpaque.IsSet() ? Slot.PredictedOpaque->GetAllocatedSize() : 0) + (Slot.FoldedJudgeOpaque.IsSet() ? Slot.FoldedJudgeOpaque->GetAllocatedSize() : 0);
			OpaqueBytes += Bytes;
			NumOpaque += (Bytes > 0) ? 1 : 0;
		}
		RegistryBytes += Reg.LastRealOpaque.GetAllocatedSize();
	}
	OutFootprint.Add(TEXT("StateCache.Slots"), SlotBytes, NumSlots);
	OutFootprint.Add(TEXT("StateCache.Opaque"), OpaqueBytes, NumOpaque);
	OutFootprint.Add(TEXT("StateCache.FrameMetas"), FrameMetas.GetAllocatedSize(), FrameMetas.Capacity());
	OutFootprint.Add(TEXT("StateCache.CapturePoints"), static_cast<uint64>(CapturePoints.Capacity()) * sizeof(UE::Cadence::FCadenceCaptureRing::FPoint), CapturePoints.Capacity());
	uint64 PendingBytes = PendingGTResims.GetAllocatedSize() + PendingRegistrations.GetAllocatedSize() + PendingUnregistrations.GetAllocatedSize() + AlignedOpaques.GetAllocatedSize();
	for (const FAlignedOpaque& Aligned : AlignedOpaques)
	{
		PendingBytes += Aligned.Opaque.IsSet() ? Aligned.Opaque->GetAllocatedSize() : 0;
	}
	OutFootprint.Add(TEXT("StateCache.Pending"), PendingBytes, PendingGTResims.Num());
	OutFootprint.Add(TEXT("StateCache.Registry"), RegistryBytes, Sources.Num());
}

bool UCadenceStateCacheSubsystem::ReadCurrentState(const UObject* Object, FCadenceBodyState& OutState) const
{
	check(IsInGameThread());
	const int32 SourceId = FindSourceIdForObject(Object);
	const FRegisteredSource* Reg = (SourceId != INDEX_NONE) ? Sources.Find(SourceId) : nullptr;
	if (Reg == nullptr || !Reg->Source.IsValid() || !Reg->Source->IsValid_GameThread())
	{
		return false;
	}
	return Reg->Source->ReadState_GameThread(OutState);
}

void UCadenceStateCacheSubsystem::RestorePredictedAtFrame(uint64 Frame, TConstArrayView<UObject*> Objects)
{
	check(IsInGameThread());
	/** The newest capture is the live slot: the head frame's end opened it before the replay was driven. */
	const uint64 LiveSlotFrame = CapturePoints.NewestFrame();
	const int64 Ordinal = CapturePoints.FindOrdinal(Frame);
	for (UObject* Object : Objects)
	{
		/** The dependent of that frame first, the present's at the live slot: the prediction is relative to it. */
		RestoreDependentTransform(FindSourceIdForObject(Object), Ordinal, Frame, LiveSlotFrame);
		/** Copied before the callouts: a restore can run gameplay that edits the registry. */
		const FRegisteredSource* Reg = FindSource(Object);
		const FStateFrameEntry* Slot = Reg ? FindLandingSlot(Reg->Ring, Frame) : nullptr;
		if (Slot == nullptr)
		{
			continue;
		}
		const TSharedPtr<ICadenceStateSource> Source = Reg->Source;
		const FCadenceBodyState Summary = (Slot->SummaryProvenance != ECadenceProvenance::Predicted && Slot->PredictedSummary.IsSet())
			? Slot->PredictedSummary.GetValue() : Slot->State.Summary;
		/** A landed slot's opaque state goes back through the source: the server's bytes stand at the server's instant, so what the step integrates keeps the prediction and the rest re-syncs. */
		const bool bOpaqueLanded = Slot->OpaqueProvenance != ECadenceProvenance::Predicted && Slot->PredictedOpaque.IsSet();
		const TArray<uint8> Opaque = Slot->State.Opaque;
		const TArray<uint8> PredictedOpaque = bOpaqueLanded ? Slot->PredictedOpaque.GetValue() : TArray<uint8>();
		if (Source->RestoreState_GameThread(Summary))
		{
			if (bOpaqueLanded)
			{
				Source->LoadOpaqueStateAfterSkip_GameThread(PredictedOpaque, Opaque);
			}
			else
			{
				Source->LoadOpaqueState_GameThread(Opaque);
			}
			Source->OnRewound_GameThread();
		}
	}
}

bool UCadenceStateCacheSubsystem::ReadOpaqueState(const UObject* Object, uint64 LocalFrame, TArray<uint8>& OutBytes) const
{
	check(IsInGameThread());

	const FRegisteredSource* Reg = Sources.Find(FindSourceIdForObject(Object));
	/** A capture a coalesced resim stepped over holds the forward pass's bytes: the recomputed capture before it is the prediction to merge with. */
	uint64 ReadFrame = LocalFrame;
	const int64 Ordinal = CapturePoints.FindLandingOrdinal(LocalFrame);
	if (Ordinal != INDEX_NONE && CapturePoints.IsStaleAt(Ordinal))
	{
		const int64 FreshOrdinal = FreshOrdinalAtOrBefore(Ordinal);
		ReadFrame = (FreshOrdinal != INDEX_NONE) ? CapturePoints.PointAt(FreshOrdinal)->Frame : LocalFrame;
	}
	const FCadenceSourceState* Entry = Reg ? ReadEntry(Reg->Ring, ReadFrame) : nullptr;
	if (Entry == nullptr)
	{
		return false;
	}
	OutBytes = Entry->Opaque;
	return true;
}

bool UCadenceStateCacheSubsystem::ReadRecordedOpaqueState(const UObject* Object, uint64 LocalFrame, TArray<uint8>& OutBytes) const
{
	check(IsInGameThread());

	const FRegisteredSource* Reg = Sources.Find(FindSourceIdForObject(Object));
	const FCadenceSourceState* Entry = Reg ? ReadEntry(Reg->Ring, LocalFrame) : nullptr;
	if (Entry == nullptr)
	{
		return false;
	}
	OutBytes = Entry->Opaque;
	return true;
}

bool UCadenceStateCacheSubsystem::ReadCapturedState(const UObject* Object, uint64 LocalFrame, FCadenceSourceState& OutState) const
{
	check(IsInGameThread());

	const FRegisteredSource* Reg = Sources.Find(FindSourceIdForObject(Object));
	const FCadenceSourceState* Entry = Reg ? ReadEntry(Reg->Ring, LocalFrame) : nullptr;
	if (Entry == nullptr)
	{
		return false;
	}
	OutState = *Entry;
	return true;
}

void UCadenceStateCacheSubsystem::ReviseCapturedStates(const UObject* Object, TFunctionRef<bool(uint64 Frame, FCadenceSourceState& State)> Revise)
{
	check(IsInGameThread());

	const int32 SourceId = FindSourceIdForObject(Object);
	if (!Sources.Contains(SourceId) || !CapturePoints.HasAny())
	{
		return;
	}

	/** Capture by capture from the newest, the slot looked up again after the callout, which can register or drop a source and move it. */
	for (int64 Ordinal = CapturePoints.Newest(); Ordinal != INDEX_NONE && Ordinal >= CapturePoints.Oldest(); --Ordinal)
	{
		const uint64 Frame = CapturePoints.PointAt(Ordinal)->Frame;
		FSourceRing* Ring = FindRing(SourceId);
		FStateFrameEntry* Slot = Ring ? SlotAtOrdinal(*Ring, Ordinal, Frame) : nullptr;
		if (Slot == nullptr)
		{
			continue;
		}

		FCadenceSourceState Revised = Slot->State;
		const bool bContinue = Revise(Frame, Revised);

		Ring = FindRing(SourceId);
		Slot = Ring ? SlotAtOrdinal(*Ring, Ordinal, Frame) : nullptr;
		if (Slot == nullptr)
		{
			return;
		}
		if (Slot->SummaryProvenance == ECadenceProvenance::Predicted)
		{
			Slot->State.Summary = Revised.Summary;
		}
		if (Slot->OpaqueProvenance == ECadenceProvenance::Predicted)
		{
			Slot->State.Opaque = MoveTemp(Revised.Opaque);
			Slot->FoldedJudgeOpaque.Reset();
		}
		if (!bContinue)
		{
			return;
		}
	}
}

void UCadenceStateCacheSubsystem::BeginVisualCorrection()
{
	check(IsInGameThread());

	for (TPair<int32, FRegisteredSource>& Pair : Sources)
	{
		FRegisteredSource& Reg = Pair.Value;
		Reg.VisualBeforeCorrection.Reset();
		Reg.VisualSimBeforeCorrection.Reset();
		FTransform Simulated;
		const UObject* Followed = nullptr;
		if (GCadenceRenderSmoothingEnable == 0 || !Reg.Source.IsValid() || !Reg.Source->IsValid_GameThread() || !Reg.Source->GetVisualLocalTransform_GameThread(Simulated, Followed))
		{
			continue;
		}
		Reg.VisualFollowedBeforeCorrection = TObjectKey<const UObject>(Followed);

		/** What is on screen is the simulated pose plus the remainder of the previous correction. */
		FTransform Shown = Simulated;
		if (Reg.bVisualErrorActive)
		{
			Shown.SetLocation(Simulated.GetLocation() + Reg.VisualErrorTranslation * VisualErrorRemaining(Reg.VisualErrorAge, /*bAngular*/ false));
			Shown.SetRotation((FQuat::Slerp(FQuat::Identity, Reg.VisualErrorRotation, VisualErrorRemaining(Reg.VisualErrorAge, /*bAngular*/ true)) * Simulated.GetRotation()).GetNormalized());
			Shown.SetScale3D(Simulated.GetScale3D() + Reg.VisualErrorScale * VisualErrorRemaining(Reg.VisualErrorAge, /*bAngular*/ false));
		}
		Reg.VisualBeforeCorrection = Shown;
		Reg.VisualSimBeforeCorrection = Simulated;
	}
}

void UCadenceStateCacheSubsystem::EndVisualCorrection()
{
	check(IsInGameThread());

	const double MinErrorCm = GCadenceRenderSmoothingMinErrorCm;
	const double MinErrorDeg = GCadenceRenderSmoothingMinErrorDeg;
	const double MaxErrorCm = GCadenceRenderSmoothingMaxErrorCm;
	const double MinErrorScale = GCadenceRenderSmoothingMinErrorScale;
	const bool bSmoothScale = GCadenceRenderSmoothingScale != 0;
	const bool bLog = GCadenceRenderSmoothingDebugLog != 0;
	const bool bDraw = GCadenceRenderSmoothingDebugDraw != 0;
	const double FadeSeconds = (GCadenceRenderSmoothingMode == 1)
		? 3.0 * FMath::Max(GCadenceRenderSmoothingHalfLife, GCadenceRenderSmoothingAngularHalfLife)
		: FMath::Max(GCadenceRenderSmoothingDuration, GCadenceRenderSmoothingAngularDuration);
	/** The newest capture is the live slot, which the head frame's end opened before this correction was driven. */
	const uint64 LiveFrame = CapturePoints.NewestFrame();

	for (TPair<int32, FRegisteredSource>& Pair : Sources)
	{
		FRegisteredSource& Reg = Pair.Value;
		/** A correction that landed in this live slot resimulated nothing: there is no post-resim error to fade, and a handler that derives the state again the next frame would add the same jump to the offset every frame. */
		const bool bLiveLanding = Reg.VisualLiveLandingFrame != TNumericLimits<uint64>::Max() && Reg.VisualLiveLandingFrame == LiveFrame;
		Reg.VisualLiveLandingFrame = TNumericLimits<uint64>::Max();
		if (!Reg.VisualBeforeCorrection.IsSet() || !Reg.VisualSimBeforeCorrection.IsSet())
		{
			Reg.VisualBeforeCorrection.Reset();
			Reg.VisualSimBeforeCorrection.Reset();
			continue;
		}
		const FTransform Shown = Reg.VisualBeforeCorrection.GetValue();
		const FTransform SimulatedBefore = Reg.VisualSimBeforeCorrection.GetValue();
		Reg.VisualBeforeCorrection.Reset();
		Reg.VisualSimBeforeCorrection.Reset();

		FTransform SimulatedNow;
		const UObject* Followed = nullptr;
		if (!Reg.Source.IsValid() || !Reg.Source->IsValid_GameThread() || !Reg.Source->GetVisualLocalTransform_GameThread(SimulatedNow, Followed))
		{
			continue;
		}

		/**
		 * A correction that changed what the source follows left the poses on either side of it in two spaces: there is no jump to measure.
		 * What was still fading was relative to what it followed before.
		 */
		if (Reg.VisualFollowedBeforeCorrection != TObjectKey<const UObject>(Followed))
		{
			if (Reg.bVisualErrorActive)
			{
				SetVisualErrorActive(Reg, false);
				Reg.Source->SetVisualOffset_GameThread(nullptr, nullptr, nullptr);
			}
			continue;
		}

		/** The jump is what the correction moved the simulation by; the offset to show is that jump plus whatever of the previous correction was still showing. */
		const FVector Jump = SimulatedBefore.GetLocation() - SimulatedNow.GetLocation();
		const double JumpCm = Jump.Size();
		const double JumpDeg = QuatAngleDegrees((SimulatedBefore.GetRotation() * SimulatedNow.GetRotation().Inverse()).GetNormalized());
		const FVector Translation = Shown.GetLocation() - SimulatedNow.GetLocation();
		const FQuat Rotation = (Shown.GetRotation() * SimulatedNow.GetRotation().Inverse()).GetNormalized();
		const double Distance = Translation.Size();
		const double AngleDeg = QuatAngleDegrees(Rotation);
		const double PriorCm = (Shown.GetLocation() - SimulatedBefore.GetLocation()).Size();
		const double JumpScale = bSmoothScale ? (SimulatedBefore.GetScale3D() - SimulatedNow.GetScale3D()).GetAbsMax() : 0.0;
		const FVector Scale = bSmoothScale ? Shown.GetScale3D() - SimulatedNow.GetScale3D() : FVector::ZeroVector;
		const double ScaleDistance = Scale.GetAbsMax();
#if ENABLE_DRAW_DEBUG
		/** The draws below are in the world, where the poses measured above are relative to what the source follows. */
		FTransform Now = SimulatedNow;
		if (bDraw)
		{
			Reg.Source->GetVisualTransform_GameThread(Now);
		}
#endif

		/** A bracket that moved nothing, such as a declined replay, keeps the fade it found rather than restarting it. */
		if (Reg.bVisualErrorActive && JumpCm < MinErrorCm && JumpDeg < MinErrorDeg && JumpScale <= MinErrorScale)
		{
			continue;
		}

		const bool bNegligible = Distance < MinErrorCm && AngleDeg < MinErrorDeg && ScaleDistance <= MinErrorScale;
		const bool bSnap = MaxErrorCm > 0.0 && Distance > MaxErrorCm;
		const bool bShownAtOnce = bLiveLanding && !bNegligible && !bSnap;
		Counters.NumVisualSnaps += bSnap ? 1 : 0;
		Counters.NumVisualLiveLandings += bShownAtOnce ? 1 : 0;
		if (bNegligible || bSnap || bShownAtOnce)
		{
			if (Reg.bVisualErrorActive)
			{
				SetVisualErrorActive(Reg, false);
				Reg.Source->SetVisualOffset_GameThread(nullptr, nullptr, nullptr);
			}
			UE_CLOGF(bLog && bSnap, LogCadence, Log, "[%ls] RenderSmoothing '%ls': SNAP, a jump of %.1f cm %.1f deg (with %.1f cm still fading) exceeds MaxErrorCm %.0f",
				*GetNameSafe(GetWorld()), *Reg.Source->GetDebugName(), JumpCm, JumpDeg, PriorCm, MaxErrorCm);
			UE_CLOGF(bLog && bShownAtOnce, LogCadence, Log, "[%ls] RenderSmoothing '%ls': LIVE, a jump of %.1f cm %.1f deg (with %.1f cm still fading) landed in the live slot with nothing resimulated and shows at once",
				*GetNameSafe(GetWorld()), *Reg.Source->GetDebugName(), JumpCm, JumpDeg, PriorCm);
#if ENABLE_DRAW_DEBUG
			if (bDraw && bSnap)
			{
				const FVector ZOffset(0.0, 0.0, GCadenceRenderSmoothingDebugDrawZOffset);
				DrawDebugBox(GetWorld(), ZOffset + Now.GetLocation(), FVector(4.0, 2.0, 2.0), Now.GetRotation(), FColor::Red, false, GCadenceRenderSmoothingDebugDrawSeconds, 0, 0.5f);
			}
#endif
			continue;
		}

		Reg.VisualErrorTranslation = Translation;
		Reg.VisualErrorRotation = Rotation;
		Reg.VisualErrorScale = Scale;
		Reg.VisualErrorAge = 0.0;
		SetVisualErrorActive(Reg, true);
		Reg.Source->SetVisualOffset_GameThread(&Translation, &Rotation, &Scale);
		UE_CLOGF(bLog, LogCadence, Log, "[%ls] RenderSmoothing '%ls': correction jump %.1f cm %.1f deg scale %.3f, added to %.1f cm still fading, now showing an offset of %.1f cm %.1f deg scale %.3f that fades over %.2f s",
			*GetNameSafe(GetWorld()), *Reg.Source->GetDebugName(), JumpCm, JumpDeg, JumpScale, PriorCm, Distance, AngleDeg, ScaleDistance, FadeSeconds);

#if ENABLE_DRAW_DEBUG
		/** Red, as Chaos marks a resimulated state: the simulated pose the correction landed on, with an arrow to where the mesh is still shown, standing for the length of the fade. */
		if (bDraw)
		{
			const FVector ZOffset(0.0, 0.0, GCadenceRenderSmoothingDebugDrawZOffset);
			/**
			 * Where the source is still drawn, the offsets of what it follows included.
			 * One no provider draws follows nothing, and its offset is a world one.
			 */
			FTransform Drawn((Rotation * Now.GetRotation()).GetNormalized(), Now.GetLocation() + Translation);
			GetRenderTransform(TrackedObjectsById.FindRef(Pair.Key).Get(), Drawn);
			DrawDebugBox(GetWorld(), ZOffset + Now.GetLocation(), FVector(4.0, 2.0, 2.0), Now.GetRotation(), FColor::Red, false, GCadenceRenderSmoothingDebugDrawSeconds, 0, 0.5f);
			DrawDebugDirectionalArrow(GetWorld(), ZOffset + Now.GetLocation(), ZOffset + Drawn.GetLocation(), 1.0f, FColor::Red, false, GCadenceRenderSmoothingDebugDrawSeconds, 0, 0.5f);
		}
#endif
	}
}

void UCadenceStateCacheSubsystem::DecayVisualOffsets(float DeltaSeconds)
{
	check(IsInGameThread());

	const bool bEnabled = GCadenceRenderSmoothingEnable != 0;
	const double MinErrorCm = GCadenceRenderSmoothingMinErrorCm;
	const double MinErrorDeg = GCadenceRenderSmoothingMinErrorDeg;
	const double MinErrorScale = GCadenceRenderSmoothingMinErrorScale;
	const bool bLogEveryFrame = GCadenceRenderSmoothingDebugLog >= 2;
	const bool bDraw = GCadenceRenderSmoothingDebugDraw != 0;
	if (NumVisualOffsetsActive <= 0)
	{
		return;
	}

	for (TPair<int32, FRegisteredSource>& Pair : Sources)
	{
		FRegisteredSource& Reg = Pair.Value;
		if (!Reg.bVisualErrorActive)
		{
			continue;
		}
		const bool bSourceValid = Reg.Source.IsValid() && Reg.Source->IsValid_GameThread();

		Reg.VisualErrorAge += FMath::Max(DeltaSeconds, 0.f);
		const double Remaining = VisualErrorRemaining(Reg.VisualErrorAge, /*bAngular*/ false);
		const double RemainingAngular = VisualErrorRemaining(Reg.VisualErrorAge, /*bAngular*/ true);
		const FVector Translation = Reg.VisualErrorTranslation * Remaining;
		const FQuat Rotation = FQuat::Slerp(FQuat::Identity, Reg.VisualErrorRotation, RemainingAngular).GetNormalized();
		const FVector Scale = Reg.VisualErrorScale * Remaining;
		if (!bEnabled || !bSourceValid || (Remaining <= 0.0 && RemainingAngular <= 0.0) || (Translation.Size() < MinErrorCm && QuatAngleDegrees(Rotation) < MinErrorDeg && Scale.GetAbsMax() <= MinErrorScale))
		{
			SetVisualErrorActive(Reg, false);
			if (bSourceValid)
			{
				Reg.Source->SetVisualOffset_GameThread(nullptr, nullptr, nullptr);
			}
			UE_CLOGF(bLogEveryFrame && bSourceValid, LogCadence, Log, "[%ls] RenderSmoothing '%ls': faded out at age %.3f s", *GetNameSafe(GetWorld()), *Reg.Source->GetDebugName(), Reg.VisualErrorAge);
			continue;
		}
		Reg.Source->SetVisualOffset_GameThread(&Translation, &Rotation, &Scale);
		UE_CLOGF(bLogEveryFrame, LogCadence, Log, "[%ls] RenderSmoothing '%ls': age %.3f s remaining %.0f%% (angular %.0f%%) offset %.2f cm %.2f deg scale %.3f",
			*GetNameSafe(GetWorld()), *Reg.Source->GetDebugName(), Reg.VisualErrorAge, Remaining * 100.0, RemainingAngular * 100.0, Translation.Size(), QuatAngleDegrees(Rotation), Scale.GetAbsMax());

#if ENABLE_DRAW_DEBUG
		/** Yellow: the simulated pose. Green: the rendered pose. Blue arrow: the offset between them. The colours of p.RenderInterp.DebugDraw for Chaos bodies. */
		FTransform Simulated;
		if (bDraw && Reg.Source->GetVisualTransform_GameThread(Simulated))
		{
			const FVector ZOffset(0.0, 0.0, GCadenceRenderSmoothingDebugDrawZOffset);
			/**
			 * Where the source is drawn, the offsets of what it follows included.
			 * One no provider draws follows nothing, and its offset is a world one.
			 */
			FTransform Rendered((Rotation * Simulated.GetRotation()).GetNormalized(), Simulated.GetLocation() + Translation);
			GetRenderTransform(TrackedObjectsById.FindRef(Pair.Key).Get(), Rendered);
			DrawDebugBox(GetWorld(), ZOffset + Simulated.GetLocation(), FVector(2.0, 1.0, 1.0), Simulated.GetRotation(), FColor::Yellow, false, GCadenceRenderSmoothingDebugDrawSeconds, 0, 0.5f);
			DrawDebugBox(GetWorld(), ZOffset + Rendered.GetLocation(), FVector(2.0, 1.0, 1.0), Rendered.GetRotation(), FColor::Green, false, GCadenceRenderSmoothingDebugDrawSeconds, 0, 0.5f);
			DrawDebugDirectionalArrow(GetWorld(), ZOffset + Simulated.GetLocation(), ZOffset + Rendered.GetLocation(), 1.0f, FColor::Blue, false, GCadenceRenderSmoothingDebugDrawSeconds, 0, 0.5f);
		}
#endif
	}
}

bool UCadenceStateCacheSubsystem::GetVisualOffset(const UObject* Object, FVector& OutTranslation, FQuat& OutRotation, FVector& OutScale) const
{
	check(IsInGameThread());

	const int32 SourceId = (NumVisualOffsetsActive > 0) ? FindSourceIdForObject(Object) : INDEX_NONE;
	const FRegisteredSource* Reg = (SourceId != INDEX_NONE) ? Sources.Find(SourceId) : nullptr;
	if (Reg == nullptr || !Reg->bVisualErrorActive)
	{
		return false;
	}
	OutTranslation = Reg->VisualErrorTranslation * VisualErrorRemaining(Reg->VisualErrorAge, /*bAngular*/ false);
	OutRotation = FQuat::Slerp(FQuat::Identity, Reg->VisualErrorRotation, VisualErrorRemaining(Reg->VisualErrorAge, /*bAngular*/ true)).GetNormalized();
	OutScale = Reg->VisualErrorScale * VisualErrorRemaining(Reg->VisualErrorAge, /*bAngular*/ false);
	return true;
}

bool UCadenceStateCacheSubsystem::GetRenderTransform(const UObject* Object, FTransform& OutWorld) const
{
	check(IsInGameThread());

	/** Whatever draws asks on every frame it does, and most frames nothing fades. */
	if (NumVisualOffsetsActive <= 0 || Object == nullptr)
	{
		return false;
	}
	for (const ICadenceTrackingProvider* Provider : TrackingProviders)
	{
		if (Provider->GetRenderTransform_GameThread(*Object, OutWorld))
		{
			return true;
		}
	}
	return false;
}

void UCadenceStateCacheSubsystem::RecaptureFrame(uint64 Frame, const TArray<UObject*>& Objects, uint64 LiveSlotFrame)
{
	LLM_SCOPE_BYTAG(Cadence_StateCache);
	check(IsInGameThread());
	UE::Cadence::FCadencePerfScope RecaptureScope(PerfCounters, UE::Cadence::EPerfPhase::Recapture);

	/** The forward pass alone opens captures: a replayed frame between two of them has nothing to recapture into. */
	const int64 Ordinal = CapturePoints.FindOrdinal(Frame);
	if (Ordinal == INDEX_NONE)
	{
		return;
	}
	/** The sources whose slot here the pass below settles: written from the resim's state, kept as the server's, or played back. */
	TSet<int32, DefaultKeyFuncs<int32>, TInlineSetAllocator<64>> SettledSources;
	const uint64 OldestRestorable = OldestRestorableFrameHeld();

	/** Driven by caller's replay set (rewind-restored objects), not every tracked source. */
	for (UObject* Object : Objects)
	{
		const int32 SourceId = FindSourceIdForObject(Object);
		FRegisteredSource* Reg = (SourceId != INDEX_NONE) ? Sources.Find(SourceId) : nullptr;
		if (Reg == nullptr || !Reg->bTracked || !Reg->Source.IsValid() || !Reg->Source->IsValid_GameThread())
		{
			continue;
		}

		/** The dependent of the frame's own capture before its state is restored or read, the present's at the live slot. */
		RestoreDependentTransform(SourceId, Ordinal, Frame, LiveSlotFrame);
		/** Looked up again: the callout may have edited the registry. */
		Reg = Sources.Find(SourceId);
		if (Reg == nullptr || !Reg->Source.IsValid())
		{
			continue;
		}

		/** Held by value and the slot re-found after each callout: the source's code can edit the registry. */
		const TSharedPtr<ICadenceStateSource> Source = Reg->Source;
		FStateFrameEntry* Slot = SlotAtOrdinal(Reg->Ring, Ordinal, Frame);

		/**
		 * A source nothing in the replay writes, server driven or driven by local code outside the replay:
		 * play its landed history back and keep the ring as it is.
		 * The replay visits frames in order, so the latest landed frame it passed stands until a later one lands.
		 */
		if (!Source->HasPredictedWriteSince_GameThread(OldestRestorable))
		{
			/** The live slot is the stock path's: a played-back source keeps what the head frame left on it. */
			const FStateFrameEntry* Landed = (Frame == LiveSlotFrame || (Slot != nullptr && IsLandedSlot(*Slot))) ? Slot
				: ((Reg->PlaybackLandedFrame != TNumericLimits<uint64>::Max()) ? FindSlot(Reg->Ring, Reg->PlaybackLandedFrame) : nullptr);
			if (Landed != nullptr && IsLandedSlot(*Landed))
			{
				Reg->PlaybackLandedFrame = Landed->Frame;
			}
			else
			{
				Landed = Slot;
			}
			if (Landed == nullptr)
			{
				continue;
			}
			ScratchSummary = Landed->State.Summary;
			ScratchOpaque = Landed->State.Opaque;
			Source->LoadOpaqueState_GameThread(ScratchOpaque);
			if (Source->RestoreState_GameThread(ScratchSummary))
			{
				Source->OnRewound_GameThread();
				SettledSources.Add(SourceId);
			}
			continue;
		}

		if (Slot != nullptr && Slot->OpaqueProvenance != ECadenceProvenance::Predicted)
		{
			/** The server's opaque state replaces what the replay derived, so later frames continue from it. A summary the server did not correct is the replay's. */
			const bool bSummaryAuthoritative = Slot->SummaryProvenance != ECadenceProvenance::Predicted;
			const FCadenceBodyState AuthoritativeSummary = Slot->State.Summary;
			ScratchOpaque = Slot->State.Opaque;
			FCadenceBodyState ReplayedSummary;
			const bool bReadReplayedSummary = !bSummaryAuthoritative && Source->ReadState_GameThread(ReplayedSummary);
			if (FRegisteredSource* Current = Sources.Find(SourceId))
			{
				if (FStateFrameEntry* CurrentSlot = SlotAtOrdinal(Current->Ring, Ordinal, Frame); CurrentSlot != nullptr && bReadReplayedSummary)
				{
					CurrentSlot->State.Summary = ReplayedSummary;
				}
			}

			Source->LoadOpaqueState_GameThread(ScratchOpaque);
			const bool bRestoredSummary = bSummaryAuthoritative && Source->RestoreState_GameThread(AuthoritativeSummary);
			Source->OnRewound_GameThread();
			/** Settled only by a restore that took: a source that could not take the slot's state leaves the point stale, so a landing there rewinds from a fresh capture. */
			if (bRestoredSummary || bReadReplayedSummary)
			{
				SettledSources.Add(SourceId);
			}
			continue;
		}

		if (Slot != nullptr && Slot->SummaryProvenance != ECadenceProvenance::Predicted)
		{
			/** The server's summary stays; the replay's own opaque state is kept, as a transform correction knows nothing of it. */
			const FCadenceBodyState Authoritative = Slot->State.Summary;
			ScratchOpaque.Reset();
			Source->SaveOpaqueState_GameThread(ScratchOpaque);
			if (FRegisteredSource* Current = Sources.Find(SourceId))
			{
				if (FStateFrameEntry* CurrentSlot = SlotAtOrdinal(Current->Ring, Ordinal, Frame))
				{
					CurrentSlot->State.Opaque = ScratchOpaque;
					CurrentSlot->FoldedJudgeOpaque.Reset();
				}
			}

			if (Source->RestoreState_GameThread(Authoritative))
			{
				Source->OnRewound_GameThread();
				SettledSources.Add(SourceId);
			}
			continue;
		}

		/** Full state (opaque blob): deeper resim must rewind internal state, not original forward-pass state. */
		ScratchSummary = FCadenceBodyState();
		if (Source->ReadState_GameThread(ScratchSummary))
		{
			ScratchOpaque.Reset();
			Source->SaveOpaqueState_GameThread(ScratchOpaque);
			if (FRegisteredSource* Current = Sources.Find(SourceId))
			{
				WriteSlotAtOrdinal(Current->Ring, Ordinal, Frame, ScratchSummary, ScratchOpaque);
				SettledSources.Add(SourceId);
			}
		}
	}

	/** Fresh again only when every tracked source with a slot here was settled: a source the resim set left out, or whose state could not be read, leaves the point stale, so a landing there still rewinds from a fresh capture rather than trusting what no resim recomputed. */
	bool bAllSettled = true;
	for (TPair<int32, FRegisteredSource>& Pair : Sources)
	{
		if (Pair.Value.bTracked && SlotAtOrdinal(Pair.Value.Ring, Ordinal, Frame) != nullptr && !SettledSources.Contains(Pair.Key))
		{
			bAllSettled = false;
			break;
		}
	}
	if (bAllSettled)
	{
		CapturePoints.MarkStaleAt(Ordinal, false);
	}
}

void UCadenceStateCacheSubsystem::RefreshOverlaps(TConstArrayView<UObject*> Objects)
{
	check(IsInGameThread());

	for (const UObject* Object : Objects)
	{
		if (const FRegisteredSource* Reg = FindSource(Object))
		{
			const TSharedPtr<ICadenceStateSource> Source = Reg->Source;
			Source->RefreshOverlaps_GameThread();
		}
	}
}

void UCadenceStateCacheSubsystem::GetDrivingPlayers(TConstArrayView<UObject*> Objects, TArray<const APlayerState*>& OutPlayers) const
{
	OutPlayers.Reset();
	for (const UObject* Object : Objects)
	{
		const int32 SourceId = FindSourceIdForObject(Object);
		const FRegisteredSource* Reg = (SourceId != INDEX_NONE) ? Sources.Find(SourceId) : nullptr;
		if (Reg != nullptr && Reg->Source.IsValid())
		{
			Reg->Source->GetDrivingPlayers_GameThread(OutPlayers);
		}
	}
}

void UCadenceStateCacheSubsystem::GetPhysicsBodies(TConstArrayView<UObject*> Objects, TArray<FBodyInstance*>& OutBodies) const
{
	OutBodies.Reset();
	TArray<FBodyInstance*> SourceBodies;
	TSet<FBodyInstance*, DefaultKeyFuncs<FBodyInstance*>, TInlineSetAllocator<64>> Seen;
	for (const UObject* Object : Objects)
	{
		const int32 SourceId = FindSourceIdForObject(Object);
		const FRegisteredSource* Reg = (SourceId != INDEX_NONE) ? Sources.Find(SourceId) : nullptr;
		if (Reg == nullptr || !Reg->bTracked || !Reg->Source.IsValid() || !Reg->Source->IsValid_GameThread())
		{
			continue;
		}

		SourceBodies.Reset();
		Reg->Source->GetPhysicsBodies_GameThread(SourceBodies);
		for (FBodyInstance* Body : SourceBodies)
		{
			bool bAlreadySeen = false;
			if (Body != nullptr)
			{
				Seen.Add(Body, &bAlreadySeen);
			}
			if (Body != nullptr && !bAlreadySeen)
			{
				OutBodies.Add(Body);
			}
		}
	}
}

int32 UCadenceStateCacheSubsystem::PushPhysicsBodies(TConstArrayView<UObject*> Objects)
{
	check(IsInGameThread());

	int32 NumPushed = 0;
	for (const UObject* Object : Objects)
	{
		if (FRegisteredSource* Reg = FindSource(Object))
		{
			const int32 Pushed = Reg->Source->PushPhysicsBodies_GameThread();
			NumPushed += Pushed;
		}
	}
	return NumPushed;
}

int32 UCadenceStateCacheSubsystem::QueueResimForDriver(const APlayerState* Driver, uint64 LocalFrame)
{
	check(IsInGameThread());

	int32 NumQueued = 0;
	if (Driver == nullptr)
	{
		return NumQueued;
	}

	/** The capture at or before the input's frame: the replay from it re-runs that frame with the real input, so a frame between two captures replays from the one before. */
	int64 Ordinal = CapturePoints.FindOrdinalAtOrBefore(LocalFrame);
	if (Ordinal == INDEX_NONE)
	{
		return NumQueued;
	}
	/** A capture a coalesced resim stepped over holds the forward pass's prediction: the resim starts from the recomputed one before it, and the input waits for the next state when none is held. */
	Ordinal = FreshOrdinalAtOrBefore(Ordinal);
	if (Ordinal == INDEX_NONE)
	{
		++Counters.NumRewindsSkippedStaleHistory;
		return NumQueued;
	}
	const uint64 CaptureFrame = CapturePoints.PointAt(Ordinal)->Frame;

	TArray<const APlayerState*> Drivers;
	for (const TPair<int32, TWeakObjectPtr<UObject>>& Pair : TrackedObjectsById)
	{
		UObject* Object = Pair.Value.Get();
		const FRegisteredSource* Reg = Sources.Find(Pair.Key);
		if (Object == nullptr || Reg == nullptr || !Reg->Source.IsValid() || !Reg->Source->IsValid_GameThread() || Reg->Source->IsAttached_GameThread())
		{
			continue;
		}
		Drivers.Reset();
		Reg->Source->GetDrivingPlayers_GameThread(Drivers);
		if (!Drivers.Contains(Driver))
		{
			continue;
		}

		/** The rewind reads whatever the slot holds, and only the input the prediction was built on was wrong. */
		if (FindSlot(Reg->Ring, CaptureFrame) != nullptr)
		{
			QueueGTResim(Object, CaptureFrame, /*bReplaysInput*/ true);
			++NumQueued;
		}
	}
	/** The point a replay is queued from has to stay: a provisional newest capture would otherwise be written over by the next frame. */
	if (NumQueued > 0)
	{
		CapturePoints.CommitAt(Ordinal);
	}
	return NumQueued;
}
