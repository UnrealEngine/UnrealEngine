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

	int32 GCadenceStateAssumeUnchanged = 1;
	FAutoConsoleVariableRef CVarCadenceStateAssumeUnchanged(
		TEXT("cadence.StateCache.AssumeUnchanged"),
		GCadenceStateAssumeUnchanged,
		TEXT("Client: a tracked source whose predicted state left the last real server state, with nothing arriving for it although other sources\n")
		TEXT("received states past that point and its own delivery time has passed, is corrected at the head to that real state, with no replay.\n")
		TEXT("Transforms and <predicts> vars only replicate on change, so a change the server never made would otherwise stand. 0 = off."),
		ECVF_Default);

	int32 GCadenceStateAssumeMarginFrames = 3;
	FAutoConsoleVariableRef CVarCadenceStateAssumeMarginFrames(
		TEXT("cadence.StateCache.AssumeMarginFrames"),
		GCadenceStateAssumeMarginFrames,
		TEXT("Frames added to a source's measured lag and gap before a change it predicted counts as unconfirmed (AssumeUnchanged); the jitter a late arrival may have without being taken for silence."),
		ECVF_Default);

	int32 GCadenceStateAssumeMinGapFrames = 3;
	FAutoConsoleVariableRef CVarCadenceStateAssumeMinGapFrames(
		TEXT("cadence.StateCache.AssumeMinGapFrames"),
		GCadenceStateAssumeMinGapFrames,
		TEXT("Floor for a source's measured interval between arrivals (AssumeUnchanged), for a source with one arrival so far."),
		ECVF_Default);

	int32 GCadenceStateAssumeMaxGapFrames = 30;
	FAutoConsoleVariableRef CVarCadenceStateAssumeMaxGapFrames(
		TEXT("cadence.StateCache.AssumeMaxGapFrames"),
		GCadenceStateAssumeMaxGapFrames,
		TEXT("Cap on a measured interval between two arrivals (AssumeUnchanged): a longer one is a silence the source came back from, not how often it sends."),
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
		TEXT("fades out, instead of snapping. Transform only, the object's own mesh only; the simulation state is corrected at once."),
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
	float GCadenceRenderSmoothingMaxErrorCm = -1.0f;
	FAutoConsoleVariableRef CVarCadenceRenderSmoothingMaxErrorCm(
		TEXT("cadence.RenderSmoothing.MaxErrorCm"), GCadenceRenderSmoothingMaxErrorCm, TEXT("A correction larger than this snaps: fading it would show the object gliding across the map. 0 or less never snaps."), ECVF_Default);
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
		/** The frames received are stamps as well. */
		NewestReceivedServerFrame.Reset();
		/** The baselines and arrival statistics belong to the run that ends; the next run judges silence from its own real states. */
		for (TPair<int32, FRegisteredSource>& Pair : Sources)
		{
			Pair.Value.LastRealSummary.Reset();
			Pair.Value.LastRealSummaryFrame = TNumericLimits<uint64>::Max();
			Pair.Value.LastRealOpaque.Reset();
			Pair.Value.LastRealOpaqueFrame = TNumericLimits<uint64>::Max();
			Pair.Value.LastAssumedSummaryFrame = TNumericLimits<uint64>::Max();
			Pair.Value.LastAssumedOpaqueFrame = TNumericLimits<uint64>::Max();
			Pair.Value.SummaryLeftSince = TNumericLimits<uint64>::Max();
			Pair.Value.OpaqueLeftSince = TNumericLimits<uint64>::Max();
			Pair.Value.AssumedStomps = 0;
			Pair.Value.SummaryArrivals = FRegisteredSource::FArrivalStats();
			Pair.Value.OpaqueArrivals = FRegisteredSource::FArrivalStats();
		}
		NewestRealSummaryFrame = TNumericLimits<uint64>::Max();
		NewestRealOpaqueFrame = TNumericLimits<uint64>::Max();
	}
}

void UCadenceStateCacheSubsystem::ResetHistoryRings()
{
	for (TPair<int32, FRegisteredSource>& Pair : Sources)
	{
		Pair.Value.Ring.Slots.Empty();
	}
	FrameMetas.Empty();
	CapturePoints.Empty();
	PendingGTResims.Reset();
}

void UCadenceStateCacheSubsystem::ClearVisualOffset(FRegisteredSource& Reg)
{
	if (!Reg.bVisualErrorActive)
	{
		return;
	}
	Reg.bVisualErrorActive = false;
	Reg.VisualBeforeCorrection.Reset();
	if (Reg.Source.IsValid() && Reg.Source->IsValid_GameThread())
	{
		Reg.Source->SetVisualOffset_GameThread(nullptr, nullptr);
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
	if (Object != nullptr)
	{
		ObjectToSourceId.Add(TObjectKey<const UObject>(Object), SourceId);
		TrackedObjectsById.Add(SourceId, Object);

		uint64 WriteFrame = 0;
		if (PredictedWritesBeforeRegistration.RemoveAndCopyValue(TObjectKey<const UObject>(Object), WriteFrame))
		{
			Source->MarkWrittenByPrediction_GameThread(WriteFrame);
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

void UCadenceStateCacheSubsystem::TrackPredictedState(UObject* Object, IReplicatedMovementHandler::EPredictedAccess Access)
{
	check(IsInGameThread());
	if (Object == nullptr)
	{
		return;
	}

	/**
	 * A handler scanning many entities would track them all,
	 * a ring each: the reads can be turned off, the writes always count.
	 */
	if (Access == IReplicatedMovementHandler::EPredictedAccess::Read && GCadenceStateCacheTrackPredictedReads == 0)
	{
		return;
	}

	if (Access == IReplicatedMovementHandler::EPredictedAccess::Write)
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
			uint64& Parked = PredictedWritesBeforeRegistration.FindOrAdd(TObjectKey<const UObject>(Object), Frame);
			Parked = FMath::Max(Parked, Frame);
		}
	}

	/** Copied: a provider callout may add or remove providers. */
	const TArray<ICadenceTrackingProvider*, TInlineAllocator<4>> Providers(TrackingProviders);
	for (ICadenceTrackingProvider* Provider : Providers)
	{
		Provider->TrackPredictedState_GameThread(*Object);
	}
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
	for (TMap<TObjectKey<const UObject>, uint64>::TIterator It = PredictedWritesBeforeRegistration.CreateIterator(); It; ++It)
	{
		if (HeadFrame > It.Value() + static_cast<uint64>(GetFrameRecordCapacity()))
		{
			It.RemoveCurrent();
		}
	}

	TSet<TObjectKey<const UObject>> Offered;
	TArray<FCadenceTrackedCandidate> Candidates;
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
		/**
		 * A correction dropped here never reaches the object,
		 * which keeps its local state until replication delivers that write or a later one.
		 * The frame it landed still counts as received, lifetime not being handled yet,
		 * and goes on ordering later payload copies.
		 */
		PendingGTResims.RemoveAll([RemovedObject](const FCadenceGTResimTarget& Target)
		{
			/** Also drops entries whose object already died (Get() == nullptr on both sides). */
			return Target.Object.Get() == RemovedObject;
		});
	}

	Sources.Remove(SourceId);
	TrackedObjectsById.Remove(SourceId);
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

bool UCadenceStateCacheSubsystem::IsPlayedBack(const FRegisteredSource& Reg) const
{
	/** Any predicted write within the held captures makes the source the replay's, the frames it did not write included. */
	const uint64 Newest = CapturePoints.NewestFrame();
	const uint64 OldestFrame = (Newest == TNumericLimits<uint64>::Max()) ? 0 : GetOldestRestorableFrame(Newest);
	return !Reg.Source->HasPredictedWriteSince_GameThread(OldestFrame);
}

void UCadenceStateCacheSubsystem::WriteSlot(FSourceRing& Ring, uint64 Frame, const FCadenceSourceState& State)
{
	WriteSlotAtOrdinal(Ring, CapturePoints.FindOrdinal(Frame), Frame, State);
}

void UCadenceStateCacheSubsystem::WriteSlotAtOrdinal(FSourceRing& Ring, int64 Ordinal, uint64 Frame, const FCadenceSourceState& State)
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
	Slot.State = State;
	Slot.SummaryProvenance = ECadenceProvenance::Predicted;
	Slot.OpaqueProvenance = ECadenceProvenance::Predicted;
	Slot.PredictedSummary.Reset();
	Slot.PredictedOpaque.Reset();
	Slot.bOpaqueMatched = true;
	Slot.AuthoritativeStamp = INDEX_NONE;
	Slot.SummaryServerFrame = INDEX_NONE;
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
		Slot.AuthoritativeStamp = INDEX_NONE;
		Slot.SummaryServerFrame = INDEX_NONE;
		Slot.Frame = Frame;
	}
	else if (Slot.SummaryProvenance == ECadenceProvenance::Predicted)
	{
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

void UCadenceStateCacheSubsystem::GatherTrackedObjectsByDepth(TArray<UObject*>& OutObjects)
{
	OutObjects.Reset(TrackedObjectsById.Num());
	TMap<const UObject*, int32> Depths;
	for (const TPair<int32, TWeakObjectPtr<UObject>>& Pair : TrackedObjectsById)
	{
		UObject* Object = Pair.Value.Get();
		const FRegisteredSource* Reg = Sources.Find(Pair.Key);
		if (Object != nullptr && Reg != nullptr && Reg->Source.IsValid())
		{
			OutObjects.Add(Object);
			Depths.Add(Object, Reg->Source->GetAttachmentDepth_GameThread());
		}
	}

	/** Parents before children: a child restores against a parent state about to change otherwise; pointer order keeps it stable across rehashes. */
	Algo::Sort(OutObjects, [&Depths](const UObject* A, const UObject* B)
	{
		const int32 DepthA = Depths.FindRef(A);
		const int32 DepthB = Depths.FindRef(B);
		if (DepthA != DepthB)
		{
			return DepthA < DepthB;
		}
		return reinterpret_cast<UPTRINT>(A) < reinterpret_cast<UPTRINT>(B);
	});
}

void UCadenceStateCacheSubsystem::QueueGTResim(UObject* Object, uint64 LocalFrame, bool bReplaysInput)
{
	/** Coalesce per object onto EARLIEST diverged frame: ONE replay from oldest divergence; later server states are not lost, they already sit in their slots. */
	for (FCadenceGTResimTarget& Existing : PendingGTResims)
	{
		if (Existing.Object.Get() == Object)
		{
			Existing.LocalFrame = FMath::Min(Existing.LocalFrame, LocalFrame);
			Existing.bReplaysInput |= bReplaysInput;
			return;
		}
	}

	LLM_SCOPE_BYTAG(Cadence_StateCache);
	FCadenceGTResimTarget& Pending = PendingGTResims.AddDefaulted_GetRef();
	Pending.Object = Object;
	Pending.LocalFrame = LocalFrame;
	Pending.bReplaysInput = bReplaysInput;
}

void UCadenceStateCacheSubsystem::CaptureFrame(uint64 CadenceFrame, double SlotInstantSeconds)
{
	LLM_SCOPE_BYTAG(Cadence_StateCache);
	check(IsInGameThread());
	UE::Cadence::FCadencePerfScope CaptureScope(PerfCounters, UE::Cadence::EPerfPhase::Capture);

	/** The capture point first: the provisional one while the spacing since the last committed capture has not passed, a new one after; every source then writes its slot at that ordinal. */
	if (CapturePoints.Capacity() != GetRingCapacity())
	{
		CapturePoints.Reset(GetRingCapacity(), CachedCaptureSpacingSeconds);
	}
	const int64 CaptureOrdinal = CapturePoints.Open(CadenceFrame, SlotInstantSeconds);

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
	TArray<int32, TInlineAllocator<32>> SourceIds;
	Sources.GenerateKeyArray(SourceIds);
	for (const int32 SourceId : SourceIds)
	{
		const FRegisteredSource* Found = Sources.Find(SourceId);
		if (Found == nullptr || !Found->Source.IsValid())
		{
			continue;
		}

		const TSharedPtr<ICadenceStateSource> Source = Found->Source;
		if (!Source->IsValid_GameThread())
		{
			continue;
		}

		/** Sources attach at runtime, so check per-capture: attached frames corrupt rewind by conflating parent and source motion. */
		if (TrackedObjectsById.Contains(SourceId))
		{
			const bool bAttached = Source->IsAttached_GameThread();
			FRegisteredSource* Reg = Sources.Find(SourceId);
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

		FCadenceSourceState State;
		if (!Source->ReadState_GameThread(State.Summary))
		{
			continue;
		}

		/** Source's own state alongside summary; empty for transform-only sources (default, no allocation). */
		Source->SaveOpaqueState_GameThread(State.Opaque);

		if (FRegisteredSource* Reg = Sources.Find(SourceId))
		{
			WriteSlotAtOrdinal(Reg->Ring, CaptureOrdinal, CadenceFrame, State);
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
		if (!CorrectPastHistory(SourceId, *Reg, LocalFrame, &Real, TConstArrayView<uint8>()))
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
	NoteAuthoritativeStamp(LocalFrame, ServerFrame);
	const uint64 OldestClearedAssumption = NoteRealArrival(*Reg, LocalFrame, /*bOpaque*/ false);
	const bool bClearedAssumed = OldestClearedAssumption != TNumericLimits<uint64>::Max();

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
		/** An assumption this state cleared had moved the object onto the baseline; with no slot of this frame to replay from, the replay starts at the oldest restored prediction. */
		if (bClearedAssumed)
		{
			if (UObject* Tracked = TrackedObject->Get())
			{
				QueueGTResim(Tracked, OldestClearedAssumption);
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

	/** Fields the channel did not carry keep the prediction's value, since this state is written into the slot. */
	const FCadenceBodyState Target = ArrivedOver(Predicted);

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
	/** An assumption this state clears had moved the object onto the baseline; the replay from here puts it back on the restored prediction. */
	bDiverged |= bClearedAssumed;

	/** A slot already holding real state compares the server with itself, not with a prediction. */
	if (!bPlayedBack && PredictedSlot->SummaryProvenance == ECadenceProvenance::Predicted)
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
	if (UCadenceSubsystem::IsVariableFrame(GetWorld()) && UCadenceSubsystem::IsVariableFrameResimAlways())
	{
		bDiverged = true;
	}

	/** Every server state lands in its slot, diverged or not, so any later rewind that reads this frame starts from server state. */
	if (FStateFrameEntry* Written = WriteSlotSummaryOnlyAtOrdinal(Reg->Ring, Ordinal, LocalFrame, Target, Provenance))
	{
		Written->AuthoritativeStamp = ServerFrame;
		Written->SummaryServerFrame = ServerFrame;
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

	/** Below threshold: nothing else, by rule. */
	if (!bDiverged)
	{
		return true;
	}

	if (UObject* Tracked = TrackedObject->Get())
	{
		QueueGTResim(Tracked, LocalFrame);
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
		if (UObject* Object = Target.Object.Get())
		{
			QueueGTResim(Object, Target.LocalFrame, Target.bReplaysInput);
		}
	}
}

bool UCadenceStateCacheSubsystem::IsOlderThanHistory(uint64 LocalFrame) const
{
	return CapturePoints.HasAny() && LocalFrame < CapturePoints.OldestFrame();
}

bool UCadenceStateCacheSubsystem::CorrectPastHistory(int32 SourceId, FRegisteredSource& Reg, uint64 LocalFrame, const FCadenceBodyState* Summary, TConstArrayView<uint8> Opaque)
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
		Reg.LastRealOpaque = TArray<uint8>(Opaque.GetData(), Opaque.Num());
		Reg.LastRealOpaqueFrame = LocalFrame;
	}
	/** The newest capture is the head the drive restores at the frame's end: the frame's own while a state arrives during the tick, the next frame's once it was captured. */
	const bool bStomped = StompAssumed(SourceId, CapturePoints.NewestFrame(), !bOpaque, bOpaque, TEXT("older than the history"));
	/** A state from before the first capture the ring ever held lost nothing to the depth: an engagement's first server states name frames its captures start after. */
	if (CapturePoints.Oldest() == 0)
	{
		UE_CADENCE_LOG(Verbose, "[statecache] a %ls state for lf=%llu is from before the first capture (lf=%llu): %ls",
			bOpaque ? TEXT("opaque") : TEXT("summary"), (unsigned long long)LocalFrame, (unsigned long long)CapturePoints.OldestFrame(),
			bStomped ? TEXT("the head takes the newest real state and nothing replays.") : TEXT("the stock path applies it."));
		return bStomped;
	}
	/** Warned once per engagement, as the aged-out resims are: states that keep arriving past the history would repeat it every frame. */
	if (!bWarnedAgedOut)
	{
		bWarnedAgedOut = true;
		UE_CADENCE_LOG(Warning, "[statecache] a %ls state for lf=%llu is older than lf=%llu, the oldest capture held: %ls",
			bOpaque ? TEXT("opaque") : TEXT("summary"), (unsigned long long)LocalFrame, (unsigned long long)CapturePoints.OldestFrame(),
			bStomped ? TEXT("the head takes the newest real state and nothing replays.") : TEXT("the stock path applies it."));
	}
	return bStomped;
}

int32 UCadenceStateCacheSubsystem::AgeOutPendingGTResims(uint64 OldestRestorableFrame, uint64 LiveFrame)
{
	check(IsInGameThread());

	PendingGTResims.RemoveAll([](const FCadenceGTResimTarget& Target) { return !Target.Object.IsValid(); });
	TArray<FCadenceGTResimTarget, TInlineAllocator<4>> TooOld;
	for (int32 Index = PendingGTResims.Num() - 1; Index >= 0; --Index)
	{
		if (PendingGTResims[Index].LocalFrame < OldestRestorableFrame)
		{
			TooOld.Add(PendingGTResims[Index]);
			PendingGTResims.RemoveAtSwap(Index, EAllowShrinking::No);
		}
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
		const int32 SourceId = FindSourceIdForObject(Target.Object.Get());
		const FRegisteredSource* Reg = (SourceId != INDEX_NONE) ? Sources.Find(SourceId) : nullptr;
		if (Reg != nullptr && StompAssumed(SourceId, LiveFrame, Reg->LastRealSummary.IsSet(), !Reg->LastRealOpaque.IsEmpty(), TEXT("aged out of the history")))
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
		const uint64 MaxGap = static_cast<uint64>(FMath::Max(GCadenceStateAssumeMaxGapFrames, 1));
		Arrivals.GapFrames = EaseMaximum(Arrivals.GapFrames, FMath::Min(Head - Arrivals.LastHeadFrame, MaxGap));
	}
	Arrivals.LastHeadFrame = Head;
	++Arrivals.Count;
	Reg.AssumedStomps = 0;
	uint64& NewestReal = bOpaque ? NewestRealOpaqueFrame : NewestRealSummaryFrame;
	NewestReal = (NewestReal == TNumericLimits<uint64>::Max()) ? LocalFrame : FMath::Max(NewestReal, LocalFrame);

	/** Real data always wins: an assumption of this channel about a later slot is forgotten and the replay from this slot decides. */
	uint64& LastAssumed = bOpaque ? Reg.LastAssumedOpaqueFrame : Reg.LastAssumedSummaryFrame;
	if (LastAssumed != TNumericLimits<uint64>::Max() && LastAssumed > LocalFrame)
	{
		LastAssumed = TNumericLimits<uint64>::Max();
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
		if (Slot == nullptr || (bOpaque ? Slot->OpaqueProvenance : Slot->SummaryProvenance) != ECadenceProvenance::Assumed)
		{
			continue;
		}
		OldestCleared = FMath::Min(OldestCleared, Frame);
		/** The arriving channel's assumption alone is forgotten; the other channel keeps its own until its data arrives. */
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
			Slot->AuthoritativeStamp = INDEX_NONE;
			Slot->SummaryServerFrame = INDEX_NONE;
		}
	}
	return OldestCleared;
}

bool UCadenceStateCacheSubsystem::SummaryLeftBaseline(const ICadenceStateSource& Source, const FCadenceBodyState& Summary, const FCadenceBodyState& Baseline)
{
	const ECadenceStateFields ComparedFields = Source.GetComparedFields();
	const bool bPosition = EnumHasAnyFlags(ComparedFields, ECadenceStateFields::Position) && FVector::Dist(Summary.X, Baseline.X) > GCadenceStatePosThreshold;
	const bool bRotation = EnumHasAnyFlags(ComparedFields, ECadenceStateFields::Rotation) && FMath::RadiansToDegrees(Summary.R.AngularDistance(Baseline.R)) > GCadenceStateRotThreshold;
	const bool bScale = EnumHasAnyFlags(ComparedFields, ECadenceStateFields::Scale) && (Summary.S - Baseline.S).GetAbsMax() > GCadenceStateScaleThreshold;
	const bool bLinVel = EnumHasAnyFlags(ComparedFields, ECadenceStateFields::LinearVelocity) && FVector::Dist(Summary.V, Baseline.V) > GCadenceStateLinVelThreshold;
	const bool bAngVel = EnumHasAnyFlags(ComparedFields, ECadenceStateFields::AngularVelocity) && FMath::RadiansToDegrees(FVector::Dist(Summary.W, Baseline.W)) > GCadenceStateAngVelThreshold;
	return bPosition || bRotation || bScale || bLinVel || bAngVel;
}

bool UCadenceStateCacheSubsystem::StompAssumed(int32 SourceId, uint64 LiveFrame, bool bSummary, bool bOpaque, const TCHAR* Why)
{
	FRegisteredSource* Reg = Sources.Find(SourceId);
	const TWeakObjectPtr<UObject>* Tracked = TrackedObjectsById.Find(SourceId);
	UObject* Object = Tracked ? Tracked->Get() : nullptr;
	if (Reg == nullptr || Object == nullptr || !Reg->Source.IsValid())
	{
		return false;
	}
	bSummary &= Reg->LastRealSummary.IsSet();
	bOpaque &= !Reg->LastRealOpaque.IsEmpty();
	const FStateFrameEntry* Live = FindSlot(Reg->Ring, LiveFrame);
	if ((!bSummary && !bOpaque) || Live == nullptr)
	{
		return false;
	}
	const double PosErr = bSummary ? FVector::Dist(Live->State.Summary.X, Reg->LastRealSummary->X) : 0.0;
	const double RotErrDeg = bSummary ? FMath::RadiansToDegrees(Live->State.Summary.R.AngularDistance(Reg->LastRealSummary->R)) : 0.0;
	const double ScaleErr = bSummary ? (Live->State.Summary.S - Reg->LastRealSummary->S).GetAbsMax() : 0.0;

	/** The live slot takes the baseline as its authoritative state over the prediction, and the drive's head path restores it with nothing to replay; no stamp is noted, so nothing aligns it. */
	if (bSummary)
	{
		WriteSlotSummaryOnly(Reg->Ring, LiveFrame, Reg->LastRealSummary.GetValue(), ECadenceProvenance::Assumed);
	}
	FStateFrameEntry* Slot = FindSlot(Reg->Ring, LiveFrame);
	if (bOpaque)
	{
		/** The prediction's bytes are kept as the summary's are, so a real arrival that clears the assumption gives the slot its prediction back. */
		if (!Slot->PredictedOpaque.IsSet())
		{
			Slot->PredictedOpaque = Slot->State.Opaque;
		}
		Slot->State.Opaque = Reg->LastRealOpaque;
		Slot->OpaqueProvenance = ECadenceProvenance::Assumed;
		Slot->bOpaqueMatched = false;
	}
	CapturePoints.Commit(LiveFrame);
	QueueGTResim(Object, LiveFrame);
	++Reg->AssumedStomps;
	if (bSummary)
	{
		Reg->LastAssumedSummaryFrame = LiveFrame;
	}
	if (bOpaque)
	{
		Reg->LastAssumedOpaqueFrame = LiveFrame;
	}

	/** Read before the report goes out: a listener runs gameplay code that can unregister the source. */
	const uint64 BaselineFrame = bSummary ? Reg->LastRealSummaryFrame : Reg->LastRealOpaqueFrame;
	const int32 AssumedStomps = Reg->AssumedStomps;
	if (GCadenceStateCacheDebugLog != 0)
	{
		UE_CADENCE_LOG(Log, "[statecache] ASSUMED %ls at lf=%llu (%ls): the last real state (%ls lf=%llu) stands in for the prediction, pos=%.2f rotDeg=%.2f scale=%.3f, %d assumed since the last arrival",
			*Reg->Source->GetDebugName(), (unsigned long long)LiveFrame, Why, bSummary ? TEXT("summary") : TEXT("opaque"), (unsigned long long)BaselineFrame, PosErr, RotErrDeg, ScaleErr, AssumedStomps);
	}
	if (UE::Cadence::Reports::IsEnabled())
	{
		FCadenceCorrectionReport Report;
		Report.World = GetWorld();
		Report.Object = Object;
		Report.LocalFrame = LiveFrame;
		Report.ServerFrame = static_cast<int32>(BaselineFrame);
		Report.PosErrCm = PosErr;
		Report.RotErrDeg = RotErrDeg;
		Report.ScaleErr = ScaleErr;
		Report.bOpaque = bOpaque && !bSummary;
		Report.bOpaqueMatched = false;
		Report.bAboveThreshold = true;
		Report.bAssumed = true;
		UE::Cadence::Reports::BroadcastCorrection(Report);
	}
	return true;
}

int32 UCadenceStateCacheSubsystem::AssumeUnchangedStates(uint64 HeadFrame)
{
	check(IsInGameThread());
	UE::Cadence::FCadencePerfScope JudgeScope(PerfCounters, UE::Cadence::EPerfPhase::Judge);
	const UWorld* World = GetWorld();
	if (GCadenceStateAssumeUnchanged == 0 || World == nullptr || World->GetNetMode() != NM_Client
		|| (NewestRealSummaryFrame == TNumericLimits<uint64>::Max() && NewestRealOpaqueFrame == TNumericLimits<uint64>::Max()) || !UCadenceSubsystem::IsGameThreadResimEnabled())
	{
		return 0;
	}

	const uint64 LiveFrame = HeadFrame + 1;
	const int64 LiveOrdinal = CapturePoints.FindOrdinal(LiveFrame);
	const uint64 Margin = static_cast<uint64>(FMath::Max(GCadenceStateAssumeMarginFrames, 0));
	const uint64 MinGap = static_cast<uint64>(FMath::Max(GCadenceStateAssumeMinGapFrames, 0));
	int32 NumStomped = 0;

	/** Ids snapshotted: a stomp's report may run code that edits the registry. */
	TArray<int32, TInlineAllocator<32>> SourceIds;
	TrackedObjectsById.GenerateKeyArray(SourceIds);
	for (const int32 SourceId : SourceIds)
	{
		FRegisteredSource* Reg = Sources.Find(SourceId);
		if (Reg == nullptr || !Reg->Source.IsValid() || !Reg->Source->IsValid_GameThread() || Reg->Source->IsAttached_GameThread())
		{
			continue;
		}
		const bool bHasSummary = Reg->LastRealSummary.IsSet();
		const bool bHasOpaque = !Reg->LastRealOpaque.IsEmpty();
		const FStateFrameEntry* Live = SlotAtOrdinal(Reg->Ring, LiveOrdinal, LiveFrame);
		if ((!bHasSummary && !bHasOpaque) || Live == nullptr)
		{
			continue;
		}
		/** A source nothing in the replay writes is played back from its landed history and moved by the stock apply at head: there is no prediction to judge. */
		if (IsPlayedBack(*Reg))
		{
			continue;
		}

		/** A channel is judged from its last real state, or from the last assumption that already stood in for it. */
		auto ChannelBaseline = [](uint64 RealFrame, uint64 AssumedFrame) { return (AssumedFrame != TNumericLimits<uint64>::Max() && AssumedFrame > RealFrame) ? AssumedFrame : RealFrame; };
		/** The live prediction against the baseline, per channel: a source holding its last real state has nothing to confirm, a channel the live slot already holds real state for is not judged, a summary no predicted code wrote since its baseline is not a client-only change, and a channel heard from once (its spawn) has shown no interval silence could break, which is also what a transform whose replication the server turned off looks like. */
		const bool bSummaryLeft = bHasSummary && Reg->SummaryArrivals.Count >= 2 && Live->SummaryProvenance == ECadenceProvenance::Predicted && Reg->Source->HasPredictedWriteSince_GameThread(ChannelBaseline(Reg->LastRealSummaryFrame, Reg->LastAssumedSummaryFrame)) && SummaryLeftBaseline(*Reg->Source, Live->State.Summary, Reg->LastRealSummary.GetValue());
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

		/** Per channel, the first slot after its baseline where the prediction left it: the instant whose server state is missing. A change the last assumption already stood in for is judged from that assumption on. */
		const uint64 SummaryBaseline = bSummaryLeft ? ChannelBaseline(Reg->LastRealSummaryFrame, Reg->LastAssumedSummaryFrame) : TNumericLimits<uint64>::Max();
		const uint64 OpaqueBaseline = bOpaqueLeft ? ChannelBaseline(Reg->LastRealOpaqueFrame, Reg->LastAssumedOpaqueFrame) : TNumericLimits<uint64>::Max();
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
			const FStateFrameEntry* Slot = SlotAtOrdinal(Reg->Ring, Ordinal, Frame);
			if (Slot == nullptr)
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
		/** Silence means something only once another source has real state of the same channel past the instant by more than this one's interval for that channel, and that channel's own delivery time has passed. */
		auto Judged = [&](uint64 Left, uint64 NewestReal, const FRegisteredSource::FArrivalStats& Arrivals)
		{
			const uint64 Gap = FMath::Max(Arrivals.GapFrames, MinGap);
			return HeadFrame > Left + Arrivals.LagFrames + Gap + Margin && NewestReal != TNumericLimits<uint64>::Max() && NewestReal > Left + Gap + Margin;
		};
		const bool bSummaryCovered = bSummaryLeft && Judged(LeftSummary, NewestRealSummaryFrame, Reg->SummaryArrivals);
		const bool bOpaqueCovered = bOpaqueLeft && Judged(LeftOpaque, NewestRealOpaqueFrame, Reg->OpaqueArrivals);
		if (!bSummaryCovered && !bOpaqueCovered)
		{
			if (GCadenceStateCacheDebugLog != 0)
			{
				UE_CADENCE_LOG(Log, "[statecache] unconfirmed %ls: left at summary lf=%llu opaque lf=%llu (baseline lf=%llu), head lf=%llu, lag %llu/%llu gap %llu/%llu margin %llu, newest real summary lf=%lld opaque lf=%lld, %ls%ls: waiting",
					*Reg->Source->GetDebugName(), (unsigned long long)LeftSummary, (unsigned long long)LeftOpaque, (unsigned long long)Baseline, (unsigned long long)HeadFrame,
					(unsigned long long)Reg->SummaryArrivals.LagFrames, (unsigned long long)Reg->OpaqueArrivals.LagFrames, (unsigned long long)Reg->SummaryArrivals.GapFrames, (unsigned long long)Reg->OpaqueArrivals.GapFrames, (unsigned long long)Margin,
					(long long)NewestRealSummaryFrame, (long long)NewestRealOpaqueFrame, bSummaryLeft ? TEXT("summary left ") : TEXT(""), bOpaqueLeft ? TEXT("opaque left") : TEXT(""));
			}
			continue;
		}
		if (StompAssumed(SourceId, LiveFrame, bSummaryCovered, bOpaqueCovered, TEXT("unconfirmed change")))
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

	TArray<UObject*> OrderedObjects;
	GatherTrackedObjectsByDepth(OrderedObjects);
	const int64 RewindOrdinal = CapturePoints.FindOrdinal(RewindFrame);

	for (UObject* Object : OrderedObjects)
	{
		/** Looked up afresh per object and copied before any callout: a restore can run gameplay that edits the registry. */
		FRegisteredSource* Reg = FindSource(Object);
		if (Reg == nullptr)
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
		const bool bPlayedBack = IsPlayedBack(*Reg);
		/** The live slot is the stock path's: a played-back source keeps what the head frame left on it. */
		const FStateFrameEntry* StoredEntry = (bPlayedBack && RewindFrame != LiveSlotFrame) ? FindPlaybackSlot(Reg->Ring, RewindFrame) : SlotAtOrdinal(Reg->Ring, RewindOrdinal, RewindFrame);
		Reg->PlaybackLandedFrame = (bPlayedBack && StoredEntry != nullptr && IsLandedSlot(*StoredEntry)) ? StoredEntry->Frame : TNumericLimits<uint64>::Max();
		if (StoredEntry == nullptr)
		{
			OutSkipped.Add(Object);
			continue;
		}
		const FCadenceSourceState Stored = StoredEntry->State;

		if (!Source->RestoreState_GameThread(Stored.Summary))
		{
			OutSkipped.Add(Object);
			continue;
		}

		/** Opaque after the transform: a correction carries position, not model state. */
		Source->LoadOpaqueState_GameThread(Stored.Opaque);
		Source->OnRewound_GameThread();
		OutRestored.Add(Object);
	}
}

bool UCadenceStateCacheSubsystem::TryConsumeAuthoritativeOpaqueState(const UObject* Object, uint64 LocalFrame, TConstArrayView<uint8> Bytes)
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
		return CorrectPastHistory(SourceId, *Reg, LocalFrame, nullptr, Bytes);
	}
	FStateFrameEntry* Slot = SlotAtOrdinal(Reg->Ring, Ordinal, LocalFrame);
	if (Slot == nullptr)
	{
		/** No cached prediction (warm-up or evicted): the stock path applies it, and it is still the newest real state a later silence is judged against. */
		const uint64 OldestClearedAssumption = NoteRealArrival(*Reg, LocalFrame, /*bOpaque*/ true);
		if (Reg->LastRealOpaqueFrame == TNumericLimits<uint64>::Max() || LocalFrame >= Reg->LastRealOpaqueFrame)
		{
			Reg->LastRealOpaque = TArray<uint8>(Bytes.GetData(), Bytes.Num());
			Reg->LastRealOpaqueFrame = LocalFrame;
		}
		/** An assumption this state cleared had moved the object onto the baseline; with no slot of this frame to replay from, the replay starts at the oldest restored prediction. */
		if (OldestClearedAssumption != TNumericLimits<uint64>::Max())
		{
			if (UObject* Tracked = TrackedObjectsById.FindRef(SourceId).Get())
			{
				QueueGTResim(Tracked, OldestClearedAssumption);
			}
		}
		return false;
	}

	const bool bMatches = Reg->Source->OpaqueStatesMatch_GameThread(Slot->State.Opaque, Bytes);
	/** A repeat of real bytes compares the server with itself, not with the prediction they replaced. */
	if (Slot->OpaqueProvenance == ECadenceProvenance::Predicted)
	{
		++Counters.NumOpaqueCompares;
		Counters.NumOpaqueMismatches += bMatches ? 0 : 1;
	}
	const bool bClearedAssumed = NoteRealArrival(*Reg, LocalFrame, /*bOpaque*/ true) != TNumericLimits<uint64>::Max();
	if (Reg->LastRealOpaqueFrame == TNumericLimits<uint64>::Max() || LocalFrame >= Reg->LastRealOpaqueFrame)
	{
		Reg->LastRealOpaque = TArray<uint8>(Bytes.GetData(), Bytes.Num());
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
	Slot->State.Opaque = TArray<uint8>(Bytes.GetData(), Bytes.Num());
	/** The opaque state reaches a client with the <predicts> payload alone. */
	Slot->OpaqueProvenance = ECadenceProvenance::Payload;
	Slot->bOpaqueMatched = bMatches && !bMismatchStands;
	Slot->PredictedOpaque.Reset();
	CapturePoints.CommitAt(Ordinal);

	if (GCadenceStateCacheDebugLog != 0)
	{
		UE_CADENCE_LOG(Log, "[statecache] %ls opaque state for '%ls' at lf=%llu", bMatches ? TEXT("CONFIRMED") : TEXT("MISPREDICT"), *Reg->Source->GetDebugName(), LocalFrame);
	}

	const bool bResimAlways = UCadenceSubsystem::IsVariableFrame(GetWorld()) && UCadenceSubsystem::IsVariableFrameResimAlways();
	/** An assumption this state clears had moved the object onto the baseline; the replay from here puts it back on the restored prediction. */
	if (!bMatches || bResimAlways || bClearedAssumed)
	{
		if (UObject* Tracked = TrackedObjectsById.FindRef(SourceId).Get())
		{
			QueueGTResim(Tracked, LocalFrame);
		}
	}
	return true;
}

bool UCadenceStateCacheSubsystem::MapServerFrameToLocal(int64 ServerFrame, uint64& OutLocalFrame) const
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
				OutLocalFrame = Low - 1;
				return true;
			}
			OutLocalFrame = Low;
			return true;
		}
		/** Past every recorded slot: the live one is the first that can hold it, once the clocks carry stamps at all. */
		double NewestInstant = 0.0;
		if (InstantOf(Newest, NewestInstant))
		{
			OutLocalFrame = Newest + 1;
			return true;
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

	/** A state consumed before the frame's clock was written stays noted. */
	const FCadenceFrameMeta* Held = FrameMetas.Find(Frame);
	const int64 KeptAuthoritativeStamp = Held ? Held->AuthoritativeStamp : static_cast<int64>(INDEX_NONE);
	FCadenceFrameMeta& Meta = FrameMetas.Claim(Frame);
	Meta = InMeta;
	Meta.Frame = Frame;
	Meta.AuthoritativeStamp = KeptAuthoritativeStamp;
}

void UCadenceStateCacheSubsystem::ShiftFrameStamps(int64 Delta)
{
	check(IsInGameThread());
	if (Delta == 0)
	{
		return;
	}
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

void UCadenceStateCacheSubsystem::GetAuthoritativeObjectsAtFrame(uint64 Frame, TArray<UObject*>& OutObjects, TArray<int64>* OutStamps) const
{
	check(IsInGameThread());
	OutObjects.Reset();
	if (OutStamps != nullptr)
	{
		OutStamps->Reset();
	}

	for (const TPair<int32, TWeakObjectPtr<UObject>>& Pair : TrackedObjectsById)
	{
		UObject* Object = Pair.Value.Get();
		const FRegisteredSource* Reg = Sources.Find(Pair.Key);
		if (Object == nullptr || Reg == nullptr)
		{
			continue;
		}

		const FStateFrameEntry* Slot = FindSlot(Reg->Ring, Frame);
		if (Slot != nullptr && (Slot->SummaryProvenance != ECadenceProvenance::Predicted || Slot->OpaqueProvenance != ECadenceProvenance::Predicted))
		{
			OutObjects.Add(Object);
			if (OutStamps != nullptr)
			{
				OutStamps->Add(Slot->AuthoritativeStamp);
			}
		}
	}
}

void UCadenceStateCacheSubsystem::SavePredictedOpaqueForAlignment(uint64 Frame, TConstArrayView<UObject*> MovedObjects)
{
	LLM_SCOPE_BYTAG(Cadence_StateCache);
	check(IsInGameThread());
	AlignedOpaques.Reset();
	for (const TPair<int32, TWeakObjectPtr<UObject>>& Pair : TrackedObjectsById)
	{
		UObject* Object = Pair.Value.Get();
		const FRegisteredSource* Reg = Sources.Find(Pair.Key);
		if (Object == nullptr || Reg == nullptr || !MovedObjects.Contains(Object))
		{
			continue;
		}
		const FStateFrameEntry* SlotPtr = FindSlot(Reg->Ring, Frame);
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
		if (Reg->Source.IsValid() && IsPlayedBack(*Reg))
		{
			continue;
		}
		/** After the rewind the object holds the slot, which is the client's prediction wherever the server sent nothing. */
		FAlignedOpaque Kept;
		Kept.Object = Object;
		if (Slot.SummaryProvenance == ECadenceProvenance::Predicted)
		{
			Kept.Summary = Slot.State.Summary;
		}
		if (Slot.OpaqueProvenance == ECadenceProvenance::Predicted && !Slot.State.Opaque.IsEmpty())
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
	OutSlot.bOpaqueAuthoritative = Slot.OpaqueProvenance != ECadenceProvenance::Predicted;
	OutSlot.bOpaqueMatched = Slot.bOpaqueMatched;
	OutSlot.PredictedSummary = Slot.PredictedSummary;
	OutSlot.AuthoritativeStamp = Slot.AuthoritativeStamp;
	OutSlot.bAssumed = Slot.SummaryProvenance == ECadenceProvenance::Assumed || Slot.OpaqueProvenance == ECadenceProvenance::Assumed;
	OutSlot.ComparedFields = Reg->Source.IsValid() ? Reg->Source->GetComparedFields() : ECadenceStateFields::None;
	return true;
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
		SlotBytes += Reg.Ring.Slots.GetAllocatedSize();
		NumSlots += Reg.Ring.Slots.Num();
		for (const FStateFrameEntry& Slot : Reg.Ring.Slots)
		{
			const uint64 Bytes = Slot.State.Opaque.GetAllocatedSize() + (Slot.PredictedOpaque.IsSet() ? Slot.PredictedOpaque->GetAllocatedSize() : 0);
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
	for (UObject* Object : Objects)
	{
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
		const TArray<uint8> Opaque = Slot->State.Opaque;
		if (Source->RestoreState_GameThread(Summary))
		{
			Source->LoadOpaqueState_GameThread(Opaque);
			Source->OnRewound_GameThread();
		}
	}
}

bool UCadenceStateCacheSubsystem::ReadOpaqueState(const UObject* Object, uint64 LocalFrame, TArray<uint8>& OutBytes) const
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
		if (GCadenceRenderSmoothingEnable == 0 || !Reg.Source.IsValid() || !Reg.Source->IsValid_GameThread() || !Reg.Source->GetVisualTransform_GameThread(Simulated))
		{
			continue;
		}

		/** What is on screen is the simulated pose plus the remainder of the previous correction. */
		FTransform Shown = Simulated;
		if (Reg.bVisualErrorActive)
		{
			Shown.SetLocation(Simulated.GetLocation() + Reg.VisualErrorTranslation * VisualErrorRemaining(Reg.VisualErrorAge, /*bAngular*/ false));
			Shown.SetRotation((FQuat::Slerp(FQuat::Identity, Reg.VisualErrorRotation, VisualErrorRemaining(Reg.VisualErrorAge, /*bAngular*/ true)) * Simulated.GetRotation()).GetNormalized());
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
	const bool bLog = GCadenceRenderSmoothingDebugLog != 0;
	const bool bDraw = GCadenceRenderSmoothingDebugDraw != 0;
	const double FadeSeconds = (GCadenceRenderSmoothingMode == 1)
		? 3.0 * FMath::Max(GCadenceRenderSmoothingHalfLife, GCadenceRenderSmoothingAngularHalfLife)
		: FMath::Max(GCadenceRenderSmoothingDuration, GCadenceRenderSmoothingAngularDuration);

	for (TPair<int32, FRegisteredSource>& Pair : Sources)
	{
		FRegisteredSource& Reg = Pair.Value;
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

		FTransform Now;
		if (!Reg.Source.IsValid() || !Reg.Source->IsValid_GameThread() || !Reg.Source->GetVisualTransform_GameThread(Now))
		{
			continue;
		}

		/** The jump is what the correction moved the simulation by; the offset to show is that jump plus whatever of the previous correction was still showing. */
		const FVector Jump = SimulatedBefore.GetLocation() - Now.GetLocation();
		const double JumpCm = Jump.Size();
		const double JumpDeg = QuatAngleDegrees((SimulatedBefore.GetRotation() * Now.GetRotation().Inverse()).GetNormalized());
		const FVector Translation = Shown.GetLocation() - Now.GetLocation();
		const FQuat Rotation = (Shown.GetRotation() * Now.GetRotation().Inverse()).GetNormalized();
		const double Distance = Translation.Size();
		const double AngleDeg = QuatAngleDegrees(Rotation);
		const double PriorCm = (Shown.GetLocation() - SimulatedBefore.GetLocation()).Size();

		/** A bracket that moved nothing, such as a declined replay, keeps the fade it found rather than restarting it. */
		if (Reg.bVisualErrorActive && JumpCm < MinErrorCm && JumpDeg < MinErrorDeg)
		{
			continue;
		}

		const bool bNegligible = Distance < MinErrorCm && AngleDeg < MinErrorDeg;
		const bool bSnap = MaxErrorCm > 0.0 && Distance > MaxErrorCm;
		Counters.NumVisualSnaps += bSnap ? 1 : 0;
		if (bNegligible || bSnap)
		{
			if (Reg.bVisualErrorActive)
			{
				Reg.bVisualErrorActive = false;
				Reg.Source->SetVisualOffset_GameThread(nullptr, nullptr);
			}
			UE_CLOGF(bLog && bSnap, LogCadence, Log, "[%ls] RenderSmoothing '%ls': SNAP, a jump of %.1f cm %.1f deg (with %.1f cm still fading) exceeds MaxErrorCm %.0f",
				*GetNameSafe(GetWorld()), *Reg.Source->GetDebugName(), JumpCm, JumpDeg, PriorCm, MaxErrorCm);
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
		Reg.VisualErrorAge = 0.0;
		Reg.bVisualErrorActive = true;
		Reg.Source->SetVisualOffset_GameThread(&Translation, &Rotation);
		UE_CLOGF(bLog, LogCadence, Log, "[%ls] RenderSmoothing '%ls': correction jump %.1f cm %.1f deg, added to %.1f cm still fading, now showing an offset of %.1f cm %.1f deg that fades over %.2f s",
			*GetNameSafe(GetWorld()), *Reg.Source->GetDebugName(), JumpCm, JumpDeg, PriorCm, Distance, AngleDeg, FadeSeconds);

#if ENABLE_DRAW_DEBUG
		/** Red, as Chaos marks a resimulated state: the simulated pose the correction landed on, with an arrow to where the mesh is still shown, standing for the length of the fade. */
		if (bDraw)
		{
			const FVector ZOffset(0.0, 0.0, GCadenceRenderSmoothingDebugDrawZOffset);
			DrawDebugBox(GetWorld(), ZOffset + Now.GetLocation(), FVector(4.0, 2.0, 2.0), Now.GetRotation(), FColor::Red, false, GCadenceRenderSmoothingDebugDrawSeconds, 0, 0.5f);
			DrawDebugDirectionalArrow(GetWorld(), ZOffset + Now.GetLocation(), ZOffset + Shown.GetLocation(), 1.0f, FColor::Red, false, GCadenceRenderSmoothingDebugDrawSeconds, 0, 0.5f);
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
	const bool bLogEveryFrame = GCadenceRenderSmoothingDebugLog >= 2;
	const bool bDraw = GCadenceRenderSmoothingDebugDraw != 0;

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
		if (!bEnabled || !bSourceValid || (Remaining <= 0.0 && RemainingAngular <= 0.0) || (Translation.Size() < MinErrorCm && QuatAngleDegrees(Rotation) < MinErrorDeg))
		{
			Reg.bVisualErrorActive = false;
			if (bSourceValid)
			{
				Reg.Source->SetVisualOffset_GameThread(nullptr, nullptr);
			}
			UE_CLOGF(bLogEveryFrame && bSourceValid, LogCadence, Log, "[%ls] RenderSmoothing '%ls': faded out at age %.3f s", *GetNameSafe(GetWorld()), *Reg.Source->GetDebugName(), Reg.VisualErrorAge);
			continue;
		}
		Reg.Source->SetVisualOffset_GameThread(&Translation, &Rotation);
		UE_CLOGF(bLogEveryFrame, LogCadence, Log, "[%ls] RenderSmoothing '%ls': age %.3f s remaining %.0f%% (angular %.0f%%) offset %.2f cm %.2f deg",
			*GetNameSafe(GetWorld()), *Reg.Source->GetDebugName(), Reg.VisualErrorAge, Remaining * 100.0, RemainingAngular * 100.0, Translation.Size(), QuatAngleDegrees(Rotation));

#if ENABLE_DRAW_DEBUG
		/** Yellow: the simulated pose. Green: the rendered pose. Blue arrow: the offset between them. The colours of p.RenderInterp.DebugDraw for Chaos bodies. */
		FTransform Simulated;
		if (bDraw && Reg.Source->GetVisualTransform_GameThread(Simulated))
		{
			const FVector ZOffset(0.0, 0.0, GCadenceRenderSmoothingDebugDrawZOffset);
			const FVector Rendered = Simulated.GetLocation() + Translation;
			const FQuat RenderedRotation = (Rotation * Simulated.GetRotation()).GetNormalized();
			DrawDebugBox(GetWorld(), ZOffset + Simulated.GetLocation(), FVector(2.0, 1.0, 1.0), Simulated.GetRotation(), FColor::Yellow, false, GCadenceRenderSmoothingDebugDrawSeconds, 0, 0.5f);
			DrawDebugBox(GetWorld(), ZOffset + Rendered, FVector(2.0, 1.0, 1.0), RenderedRotation, FColor::Green, false, GCadenceRenderSmoothingDebugDrawSeconds, 0, 0.5f);
			DrawDebugDirectionalArrow(GetWorld(), ZOffset + Simulated.GetLocation(), ZOffset + Rendered, 1.0f, FColor::Blue, false, GCadenceRenderSmoothingDebugDrawSeconds, 0, 0.5f);
		}
#endif
	}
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

	/** Driven by caller's replay set (rewind-restored objects), not every tracked source. */
	for (UObject* Object : Objects)
	{
		const int32 SourceId = FindSourceIdForObject(Object);
		const FRegisteredSource* Reg = FindSource(Object);
		if (Reg == nullptr)
		{
			continue;
		}

		/** Held by value and the slot re-found after each callout: the source's code can edit the registry. */
		const TSharedPtr<ICadenceStateSource> Source = Reg->Source;
		const FStateFrameEntry* Slot = SlotAtOrdinal(Sources.FindChecked(SourceId).Ring, Ordinal, Frame);

		/**
		 * A source nothing in the replay writes, server driven or driven by local code outside the replay:
		 * play its landed history back and keep the ring as it is.
		 * The replay visits frames in order, so the latest landed frame it passed stands until a later one lands.
		 */
		if (IsPlayedBack(*Reg))
		{
			FRegisteredSource& Current = Sources.FindChecked(SourceId);
			/** The live slot is the stock path's: a played-back source keeps what the head frame left on it. */
			const FStateFrameEntry* Landed = (Frame == LiveSlotFrame || (Slot != nullptr && IsLandedSlot(*Slot))) ? Slot
				: ((Current.PlaybackLandedFrame != TNumericLimits<uint64>::Max()) ? FindSlot(Current.Ring, Current.PlaybackLandedFrame) : nullptr);
			if (Landed != nullptr && IsLandedSlot(*Landed))
			{
				Current.PlaybackLandedFrame = Landed->Frame;
			}
			else
			{
				Landed = Slot;
			}
			if (Landed == nullptr)
			{
				continue;
			}
			const FCadenceSourceState Recorded = Landed->State;
			Source->LoadOpaqueState_GameThread(Recorded.Opaque);
			if (Source->RestoreState_GameThread(Recorded.Summary))
			{
				Source->OnRewound_GameThread();
			}
			continue;
		}

		if (Slot != nullptr && Slot->OpaqueProvenance != ECadenceProvenance::Predicted)
		{
			/** The server's opaque state replaces what the replay derived, so later frames continue from it. A summary the server did not correct is the replay's. */
			const bool bSummaryAuthoritative = Slot->SummaryProvenance != ECadenceProvenance::Predicted;
			const FCadenceBodyState AuthoritativeSummary = Slot->State.Summary;
			const TArray<uint8> AuthoritativeOpaque = Slot->State.Opaque;
			FCadenceBodyState ReplayedSummary;
			const bool bReadReplayedSummary = !bSummaryAuthoritative && Source->ReadState_GameThread(ReplayedSummary);
			if (FRegisteredSource* Current = Sources.Find(SourceId))
			{
				if (FStateFrameEntry* CurrentSlot = SlotAtOrdinal(Current->Ring, Ordinal, Frame); CurrentSlot != nullptr && bReadReplayedSummary)
				{
					CurrentSlot->State.Summary = ReplayedSummary;
				}
			}

			Source->LoadOpaqueState_GameThread(AuthoritativeOpaque);
			if (bSummaryAuthoritative)
			{
				Source->RestoreState_GameThread(AuthoritativeSummary);
			}
			Source->OnRewound_GameThread();
			continue;
		}

		if (Slot != nullptr && Slot->SummaryProvenance != ECadenceProvenance::Predicted)
		{
			/** The server's summary stays; the replay's own opaque state is kept, as a transform correction knows nothing of it. */
			const FCadenceBodyState Authoritative = Slot->State.Summary;
			TArray<uint8> ReplayedOpaque;
			Source->SaveOpaqueState_GameThread(ReplayedOpaque);
			if (FRegisteredSource* Current = Sources.Find(SourceId))
			{
				if (FStateFrameEntry* CurrentSlot = SlotAtOrdinal(Current->Ring, Ordinal, Frame))
				{
					CurrentSlot->State.Opaque = MoveTemp(ReplayedOpaque);
				}
			}

			if (Source->RestoreState_GameThread(Authoritative))
			{
				Source->OnRewound_GameThread();
			}
			continue;
		}

		/** Full state (opaque blob): deeper resim must rewind internal state, not original forward-pass state. */
		FCadenceSourceState State;
		if (Source->ReadState_GameThread(State.Summary))
		{
			Source->SaveOpaqueState_GameThread(State.Opaque);
			if (FRegisteredSource* Current = Sources.Find(SourceId))
			{
				WriteSlotAtOrdinal(Current->Ring, Ordinal, Frame, State);
			}
		}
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
	for (const UObject* Object : Objects)
	{
		const int32 SourceId = FindSourceIdForObject(Object);
		const FRegisteredSource* Reg = (SourceId != INDEX_NONE && TrackedObjectsById.Contains(SourceId)) ? Sources.Find(SourceId) : nullptr;
		if (Reg == nullptr || !Reg->Source.IsValid() || !Reg->Source->IsValid_GameThread())
		{
			continue;
		}

		SourceBodies.Reset();
		Reg->Source->GetPhysicsBodies_GameThread(SourceBodies);
		for (FBodyInstance* Body : SourceBodies)
		{
			if (Body != nullptr)
			{
				OutBodies.AddUnique(Body);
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
	const int64 Ordinal = CapturePoints.FindOrdinalAtOrBefore(LocalFrame);
	if (Ordinal == INDEX_NONE)
	{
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
