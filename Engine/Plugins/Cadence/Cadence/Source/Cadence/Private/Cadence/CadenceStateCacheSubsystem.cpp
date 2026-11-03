// Copyright Epic Games, Inc. All Rights Reserved.

#include "Cadence/CadenceStateCacheSubsystem.h"
#include "Cadence/CadenceReports.h"

#include "CadenceLog.h"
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
	/** Must cover the solver's rewind history for late-packet comparison; engage warns when it does not. */
	constexpr int32 CadenceStateRingCapacity = UE::Cadence::HistoryFrames;

	/** Receive gate only; capture runs always to build cache independently. */
	TAutoConsoleVariable<int32> CVarCadenceStateReplicationEnable(
		TEXT("cadence.StateReplication.Enable"),
		1,
		TEXT("Client: route received replicated state for Cadence-tracked objects into the Cadence state cache (compare +\n")
		TEXT("resim), suppressing the stock correction. 0 = fall through to the stock replicated-movement apply."),
		ECVF_Default);

	TAutoConsoleVariable<int32> CVarCadenceStateCacheTrackPredictedReads(
		TEXT("cadence.StateCache.TrackPredictedReads"),
		1,
		TEXT("Client: a predicted read of an object's state registers it for tracking, with what its state depends on (IReplicatedMovementHandler::TrackPredictedState).\n")
		TEXT("0 = only predicted writes register; a rewind then leaves what predicted code merely reads where it stands."),
		ECVF_Default);

	TAutoConsoleVariable<int32> CVarCadenceStateCacheDebugLog(
		TEXT("cadence.StateCache.Debug.Log"),
		0,
		TEXT("When non-zero, logs the Cadence state cache: per-frame capture counts and each detected mispredict\n")
		TEXT("(server frame, local frame, per-axis error vs threshold)."),
		ECVF_Default);

	TAutoConsoleVariable<int32> CVarCadenceStateForceMispredict(
		TEXT("cadence.StateCache.Debug.ForceMispredict"),
		0,
		TEXT("Client dev override: treat every received authoritative state for a tracked actor as a mispredict, so the\n")
		TEXT("GT compare -> resim-request -> Cadence-driven resim path is exercised deterministically."),
		ECVF_Cheat);

	/** Thresholds (above FRepMovement quantization) to avoid resinning on every packet; rotation/angular in degrees. */
	TAutoConsoleVariable<float> CVarCadenceStatePosThreshold(
		TEXT("cadence.StateCache.PosThresholdCm"), 5.0f, TEXT("Position divergence (cm) that triggers a resim."), ECVF_Default);
	TAutoConsoleVariable<float> CVarCadenceStateRotThreshold(
		TEXT("cadence.StateCache.RotThresholdDeg"), 3.0f, TEXT("Rotation divergence (degrees) that triggers a resim."), ECVF_Default);
	TAutoConsoleVariable<float> CVarCadenceStateLinVelThreshold(
		TEXT("cadence.StateCache.LinVelThresholdCmS"), 15.0f, TEXT("Linear-velocity divergence (cm/s) that triggers a resim."), ECVF_Default);
	TAutoConsoleVariable<float> CVarCadenceStateAngVelThreshold(
		TEXT("cadence.StateCache.AngVelThresholdDegS"), 10.0f, TEXT("Angular-velocity divergence (deg/s) that triggers a resim."), ECVF_Default);

	/** Cache and interface both carry radians/s; thresholds are degrees/s. */
	constexpr double RadToDeg = 180.0 / 3.141592653589793;

	/** Render smoothing of game-thread corrections: the counterpart of p.RenderInterp.ErrorCorrection* for Chaos bodies, for the objects the state cache rewinds. */
	TAutoConsoleVariable<int32> CVarCadenceRenderSmoothingEnable(
		TEXT("cadence.RenderSmoothing.Enable"),
		1,
		TEXT("Client: when a game-thread correction moves a tracked object, show the pre-correction pose plus a render-only offset that\n")
		TEXT("fades out, instead of snapping. Transform only, the object's own mesh only; the simulation state is corrected at once."),
		ECVF_Default);
	TAutoConsoleVariable<int32> CVarCadenceRenderSmoothingMode(
		TEXT("cadence.RenderSmoothing.Mode"),
		1,
		TEXT("1 (default) = exponential: the offset halves every cadence.RenderSmoothing.HalfLife seconds (rotation: AngularHalfLife) and clears below\n")
		TEXT("cadence.RenderSmoothing.MinErrorCm; a run of small corrections shows as a lag of about the half-life times the speed rather than a ripple.\n")
		TEXT("0 = linear: the offset reaches zero after cadence.RenderSmoothing.Duration seconds (rotation: AngularDuration)."),
		ECVF_Default);
	TAutoConsoleVariable<float> CVarCadenceRenderSmoothingDuration(
		TEXT("cadence.RenderSmoothing.Duration"), 0.1f, TEXT("Linear mode: seconds a positional correction takes to fade out of view."), ECVF_Default);
	TAutoConsoleVariable<float> CVarCadenceRenderSmoothingAngularDuration(
		TEXT("cadence.RenderSmoothing.AngularDuration"), 0.07f, TEXT("Linear mode: seconds a rotational correction takes to fade out of view."), ECVF_Default);
	TAutoConsoleVariable<float> CVarCadenceRenderSmoothingHalfLife(
		TEXT("cadence.RenderSmoothing.HalfLife"), 0.12f, TEXT("Exponential mode: seconds for the shown positional correction to halve."), ECVF_Default);
	TAutoConsoleVariable<float> CVarCadenceRenderSmoothingAngularHalfLife(
		TEXT("cadence.RenderSmoothing.AngularHalfLife"), 0.1f, TEXT("Exponential mode: seconds for the shown rotational correction to halve."), ECVF_Default);
	TAutoConsoleVariable<float> CVarCadenceRenderSmoothingMinErrorCm(
		TEXT("cadence.RenderSmoothing.MinErrorCm"), 0.5f, TEXT("A correction smaller than this (and than MinErrorDeg) is shown at once; a fading offset below it clears."), ECVF_Default);
	TAutoConsoleVariable<float> CVarCadenceRenderSmoothingMinErrorDeg(
		TEXT("cadence.RenderSmoothing.MinErrorDeg"), 0.5f, TEXT("Rotation counterpart of MinErrorCm, in degrees."), ECVF_Default);
	TAutoConsoleVariable<float> CVarCadenceRenderSmoothingMaxErrorCm(
		TEXT("cadence.RenderSmoothing.MaxErrorCm"), 2000.0f, TEXT("A correction larger than this snaps: fading it would show the object gliding across the map. 0 or less never snaps."), ECVF_Default);
	TAutoConsoleVariable<int32> CVarCadenceRenderSmoothingDebugLog(
		TEXT("cadence.RenderSmoothing.Debug.Log"), 0, TEXT("1 = log every correction the render smoothing takes over (the jump, what was still fading, the offset shown) and every snap; 2 = also log every frame of the fade."), ECVF_Default);
	TAutoConsoleVariable<int32> CVarCadenceRenderSmoothingDebugDraw(
		TEXT("cadence.RenderSmoothing.Debug.Draw"), 0, TEXT("Draw the smoothing like p.RenderInterp.DebugDraw: yellow box at the simulated pose, green box at the rendered pose, blue arrow for the offset; a red box at the simulated pose a correction landed on with a red arrow to where the mesh is still shown, standing for the fade; a red box alone on a snap."), ECVF_Default);
	TAutoConsoleVariable<float> CVarCadenceRenderSmoothingDebugDrawZOffset(
		TEXT("cadence.RenderSmoothing.Debug.DrawZOffset"), 0.0f, TEXT("Vertical offset of the debug draw, to lift it out of the mesh."), ECVF_Default);
	TAutoConsoleVariable<float> CVarCadenceRenderSmoothingDebugDrawSeconds(
		TEXT("cadence.RenderSmoothing.Debug.DrawSeconds"), 3.0f, TEXT("Seconds every debug draw element stays, so the fade leaves a trail of poses to read."), ECVF_Default);

	/** Fraction of a correction still shown Age seconds after it: linear mode fades both parts over the duration, exponential mode halves each by its own half-life. */
	double VisualErrorRemaining(double Age, bool bAngular)
	{
		if (CVarCadenceRenderSmoothingMode.GetValueOnGameThread() == 1)
		{
			const float HalfLifeSetting = bAngular ? CVarCadenceRenderSmoothingAngularHalfLife.GetValueOnGameThread() : CVarCadenceRenderSmoothingHalfLife.GetValueOnGameThread();
			const double HalfLife = FMath::Max(static_cast<double>(HalfLifeSetting), 0.001);
			return FMath::Pow(0.5, Age / HalfLife);
		}
		const float DurationSetting = bAngular ? CVarCadenceRenderSmoothingAngularDuration.GetValueOnGameThread() : CVarCadenceRenderSmoothingDuration.GetValueOnGameThread();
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
	Super::PostInitialize();

	UWorld* World = GetWorld();
	if (UCadenceSubsystem* Cadence = World ? World->GetSubsystem<UCadenceSubsystem>() : nullptr)
	{
		EngagementSource = Cadence;
		EngagementChangedHandle = Cadence->OnEngagementChanged().AddUObject(this, &UCadenceStateCacheSubsystem::HandleCadenceEngagementChanged);
	}
}

void UCadenceStateCacheSubsystem::HandleCadenceEngagementChanged(bool bRunning)
{
	if (!bRunning)
	{
		/** Nothing ages the offsets once the driver stops, so none may stay on a mesh. */
		ClearVisualOffsets();
		UntrackProviderObjects(nullptr, TEXT("Cadence disengaged"));

		/** The history's stamps belong to the precision this run latched, and the next engage may latch another, so it starts from empty slots. */
		for (TPair<int32, FRegisteredSource>& Pair : Sources)
		{
			Pair.Value.Ring.Slots.Reset();
			Pair.Value.Ring.NewestFrame = TNumericLimits<uint64>::Max();
		}
		FrameMetas.Reset();
		NewestMetaFrame = TNumericLimits<uint64>::Max();
		PendingGTResims.Reset();
	}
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
	}
	EngagementSource.Reset();
	EngagementChangedHandle.Reset();
	TrackingProviders.Reset();
	ProviderTrackedObjects.Reset();

	ClearVisualOffsets();
	Sources.Reset();
	ObjectToSourceId.Reset();
	TrackedObjectsById.Reset();
	PendingGTResims.Reset();
	PendingRegistrations.Reset();
	PendingUnregistrations.Reset();
	bResimInProgress = false;

	Super::Deinitialize();
}

int32 UCadenceStateCacheSubsystem::GetRingCapacity()
{
	return CadenceStateRingCapacity;
}

int32 UCadenceStateCacheSubsystem::RegisterSource(TSharedRef<ICadenceStateSource> Source, UObject* Object)
{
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
			PendingUnregistrations.AddUnique(SourceId);
		}
		return;
	}

	RemoveSource(SourceId);
}

void UCadenceStateCacheSubsystem::AddTrackingProvider(ICadenceTrackingProvider* Provider)
{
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
	if (Access == IReplicatedMovementHandler::EPredictedAccess::Read && CVarCadenceStateCacheTrackPredictedReads.GetValueOnGameThread() == 0)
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
	const bool bLog = CVarCadenceStateCacheDebugLog.GetValueOnGameThread() != 0;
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

	/** Registry changes mid-replay are deferred anyway; the next outer frame re-diffs. */
	if (bResimInProgress)
	{
		return;
	}

	const bool bLog = CVarCadenceStateCacheDebugLog.GetValueOnGameThread() != 0;
	UWorld* World = GetWorld();

	/** A write to an object no provider offers stays pending no longer than the history it could have marked. */
	const uint64 HeadFrame = UCadenceSubsystem::GetCadenceFrameNumber(World);
	for (TMap<TObjectKey<const UObject>, uint64>::TIterator It = PredictedWritesBeforeRegistration.CreateIterator(); It; ++It)
	{
		if (HeadFrame > It.Value() + static_cast<uint64>(CadenceStateRingCapacity))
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

const FCadenceSourceState* UCadenceStateCacheSubsystem::ReadEntry(const FSourceRing& Ring, uint64 Frame)
{
	if (Ring.Slots.Num() == 0)
	{
		return nullptr;
	}
	const FStateFrameEntry& Slot = Ring.Slots[Frame % Ring.Slots.Num()];
	return (Slot.Frame == Frame) ? &Slot.State : nullptr;
}

UCadenceStateCacheSubsystem::FStateFrameEntry* UCadenceStateCacheSubsystem::FindSlot(FSourceRing& Ring, uint64 Frame)
{
	if (Ring.Slots.Num() == 0)
	{
		return nullptr;
	}
	FStateFrameEntry& Slot = Ring.Slots[Frame % Ring.Slots.Num()];
	return (Slot.Frame == Frame) ? &Slot : nullptr;
}

const UCadenceStateCacheSubsystem::FStateFrameEntry* UCadenceStateCacheSubsystem::FindPlaybackSlot(FSourceRing& Ring, uint64 Frame)
{
	const FStateFrameEntry* Slot = FindSlot(Ring, Frame);
	if (Slot == nullptr || Slot->bAuthoritative)
	{
		return Slot;
	}

	/**
	 * Nothing in the replay produces this state:
	 * the server's latest landed state at or before Frame stands for it, held across the frames it did not land in.
	 */
	const uint64 Depth = static_cast<uint64>(Ring.Slots.Num());
	for (uint64 Back = 1; Back < Depth && Back <= Frame; ++Back)
	{
		const FStateFrameEntry* Earlier = FindSlot(Ring, Frame - Back);
		if (Earlier != nullptr && Earlier->bAuthoritative)
		{
			return Earlier;
		}
	}
	return Slot;
}

bool UCadenceStateCacheSubsystem::IsPlayedBack(const FRegisteredSource& Reg) const
{
	/** Any predicted write within the ring makes the source the replay's, the frames it did not write included. */
	const uint64 Newest = Reg.Ring.NewestFrame;
	const uint64 OldestFrame = (Newest == TNumericLimits<uint64>::Max()) ? 0 : GetOldestRestorableFrame(Newest);
	return !Reg.Source->HasPredictedWriteSince_GameThread(OldestFrame);
}

void UCadenceStateCacheSubsystem::WriteSlot(FSourceRing& Ring, uint64 Frame, const FCadenceSourceState& State)
{
	if (Ring.Slots.Num() != CadenceStateRingCapacity)
	{
		Ring.Slots.SetNum(CadenceStateRingCapacity);
	}
	FStateFrameEntry& Slot = Ring.Slots[Frame % Ring.Slots.Num()];
	Slot.Frame = Frame;
	Slot.State = State;
	Slot.bAuthoritative = false;
	Slot.bOpaqueAuthoritative = false;
	Slot.PredictedSummary.Reset();
	Slot.bOpaqueMatched = true;
	Slot.AuthoritativeStamp = INDEX_NONE;
	if (Ring.NewestFrame == TNumericLimits<uint64>::Max() || Frame > Ring.NewestFrame)
	{
		Ring.NewestFrame = Frame;
	}
}

void UCadenceStateCacheSubsystem::WriteSlotSummaryOnly(FSourceRing& Ring, uint64 Frame, const FCadenceBodyState& Summary)
{
	if (Ring.Slots.Num() != CadenceStateRingCapacity)
	{
		Ring.Slots.SetNum(CadenceStateRingCapacity);
	}
	FStateFrameEntry& Slot = Ring.Slots[Frame % Ring.Slots.Num()];

	/** If slot held a different frame, drop its opaque blob; if this frame, keep the source's own record. */
	if (Slot.Frame != Frame)
	{
		Slot.State.Opaque.Reset();
		Slot.bOpaqueAuthoritative = false;
		Slot.bOpaqueMatched = true;
		Slot.PredictedSummary.Reset();
		Slot.AuthoritativeStamp = INDEX_NONE;
		Slot.Frame = Frame;
	}
	else if (!Slot.bAuthoritative)
	{
		Slot.PredictedSummary = Slot.State.Summary;
	}
	Slot.State.Summary = Summary;
	Slot.bAuthoritative = true;

	if (Ring.NewestFrame == TNumericLimits<uint64>::Max() || Frame > Ring.NewestFrame)
	{
		Ring.NewestFrame = Frame;
	}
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

	FCadenceGTResimTarget& Pending = PendingGTResims.AddDefaulted_GetRef();
	Pending.Object = Object;
	Pending.LocalFrame = LocalFrame;
	Pending.bReplaysInput = bReplaysInput;
}

void UCadenceStateCacheSubsystem::CaptureFrame(uint64 CadenceFrame)
{
	check(IsInGameThread());

	const bool bLog = CVarCadenceStateCacheDebugLog.GetValueOnGameThread() != 0;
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
			WriteSlot(Reg->Ring, CadenceFrame, State);
			++NumCaptured;
		}
	}

	if (bLog && NumCaptured > 0)
	{
		UE_CADENCE_LOG(Verbose, "[statecache] captured %d source(s) @ frame %llu", NumCaptured, CadenceFrame);
	}
}

bool UCadenceStateCacheSubsystem::TryConsumeAuthoritativeState(const UObject* Object, int32 ServerFrame, const FVector& Location, const FQuat& Rotation,
	const FVector* LinearVelocity, const FVector* AngularVelocity, const bool* bSleeping)
{
	check(IsInGameThread());

	if (CVarCadenceStateReplicationEnable.GetValueOnGameThread() == 0 || Object == nullptr)
	{
		return false;
	}

	/** Unstamped packets (ServerFrame <= 0) cannot be mapped to history; stock path must handle them. */
	if (ServerFrame <= 0)
	{
		return false;
	}

	const int32 SourceId = FindSourceIdForObject(Object);
	FRegisteredSource* Reg = (SourceId != INDEX_NONE) ? Sources.Find(SourceId) : nullptr;
	if (Reg == nullptr || !Reg->Source.IsValid())
	{
		return false;
	}

	/** An invalid or attached source is never rewound, so claiming its state would swallow the correction. */
	if (!Reg->Source->IsValid_GameThread() || Reg->Source->IsAttached_GameThread())
	{
		return false;
	}

	/** Suppression requires a correction: the GT resim that would apply it must be running. */
	const TWeakObjectPtr<UObject>* TrackedObject = TrackedObjectsById.Find(SourceId);
	if (TrackedObject == nullptr || !UCadenceSubsystem::IsGameThreadResimEnabled())
	{
		return false;
	}

	const bool bLog = CVarCadenceStateCacheDebugLog.GetValueOnGameThread() != 0;

	/** No mapping yet (offset unassigned, or a frame before this client's history): stock handles it. */
	uint64 LocalFrame = 0;
	if (!MapServerFrameToLocal(ServerFrame, LocalFrame))
	{
		UE_CADENCE_LOG(Verbose, "[statecache] recv %ls sf=%d: no frame mapping yet, deferring to the stock path", *GetNameSafe(Object), ServerFrame);
		return false;
	}
	NoteAuthoritativeStamp(LocalFrame, ServerFrame);

	const FCadenceSourceState* PredictedEntry = ReadEntry(Reg->Ring, LocalFrame);
	if (PredictedEntry == nullptr)
	{
		/** No cached prediction (warm-up or evicted): do not suppress; stock path snaps (visible correction, not drift). */
		if (bLog)
		{
			UE_CADENCE_LOG(Verbose, "[statecache] recv %ls sf=%d lf=%llu: no cached prediction, deferring to the stock path", *GetNameSafe(Object), ServerFrame, LocalFrame);
		}
		return false;
	}

	/** Copied: the stomp below overwrites the slot this was read from. */
	const FCadenceBodyState Predicted = PredictedEntry->Summary;

	/** Fields the channel did not carry keep the prediction's value, since this state is written into the slot. */
	FCadenceBodyState Target;
	Target.X = Location;
	Target.R = Rotation;
	Target.V = LinearVelocity ? *LinearVelocity : Predicted.V;
	Target.W = AngularVelocity ? *AngularVelocity : Predicted.W;
	Target.bSleeping = bSleeping ? *bSleeping : Predicted.bSleeping;

	const double PosErr = FVector::Dist(Predicted.X, Target.X);
	const double RotErrDeg = FMath::RadiansToDegrees(Predicted.R.AngularDistance(Target.R));
	const double LinVelErr = FVector::Dist(Predicted.V, Target.V);
	const double AngVelErrDeg = FVector::Dist(Predicted.W, Target.W) * RadToDeg;

	/** Thresholded only on fields the source declares meaningful AND the channel carried: a source is not judged on data nobody sent. */
	const ECadenceStateFields ComparedFields = Reg->Source->GetComparedFields();
	bool bDiverged =
		(EnumHasAnyFlags(ComparedFields, ECadenceStateFields::Position) && PosErr > CVarCadenceStatePosThreshold.GetValueOnGameThread())
		|| (EnumHasAnyFlags(ComparedFields, ECadenceStateFields::Rotation) && RotErrDeg > CVarCadenceStateRotThreshold.GetValueOnGameThread())
		|| (LinearVelocity != nullptr && EnumHasAnyFlags(ComparedFields, ECadenceStateFields::LinearVelocity) && LinVelErr > CVarCadenceStateLinVelThreshold.GetValueOnGameThread())
		|| (AngularVelocity != nullptr && EnumHasAnyFlags(ComparedFields, ECadenceStateFields::AngularVelocity) && AngVelErrDeg > CVarCadenceStateAngVelThreshold.GetValueOnGameThread());

	const bool bPlayedBack = IsPlayedBack(*Reg);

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
		Report->PosErrCm = PosErr;
		Report->RotErrDeg = RotErrDeg;
		Report->bAboveThreshold = bDiverged;
	}
	ON_SCOPE_EXIT
	{
		if (Report.IsSet())
		{
			UE::Cadence::Reports::BroadcastCorrection(*Report);
		}
	};

	if (CVarCadenceStateForceMispredict.GetValueOnGameThread() != 0)
	{
		bDiverged = true;
	}

	/** Per-frame prediction compares a slot up to a frame away from the server's instant, so the variable frame replays every state rather than trusting the thresholds. */
	if (UCadenceSubsystem::IsVariableFrame(GetWorld()) && UCadenceSubsystem::IsVariableFrameResimAlways())
	{
		bDiverged = true;
	}

	/** Every server state lands in its slot, diverged or not, so any later rewind that reads this frame starts from server state. */
	WriteSlotSummaryOnly(Reg->Ring, LocalFrame, Target);
	if (FStateFrameEntry* Written = FindSlot(Reg->Ring, LocalFrame))
	{
		Written->AuthoritativeStamp = ServerFrame;
	}

	/**
	 * A source nothing in the replay writes, server driven
	 * or driven by local code outside the replay, is no prediction to judge:
	 * its slot keeps the server's state for the frames a replay plays back, and the stock path applies it at head.
	 * Returning false leaves the received value in the object.
	 * A Cadence state push, the owner's per-frame state or an entity keyframe, anchors the ring here
	 * and applies nothing: it exists for a client-only mispredict, which a source nothing predicted wrote cannot hold.
	 */
	if (bPlayedBack)
	{
		return false;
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
			UE_CADENCE_LOG(Log, "[statecache] MISPREDICT %ls sf=%d lf=%llu pos=%.2f rotDeg=%.2f linV=%.2f angVdeg=%.2f -> GT resim queued",
				*Reg->Source->GetDebugName(), ServerFrame, LocalFrame, PosErr, RotErrDeg, LinVelErr, AngVelErrDeg);
		}
	}
	return true;
}

void UCadenceStateCacheSubsystem::ReceiveOwnerState(UObject* Object, const FVector& X, const FQuat& R, int32 ServerFrame)
{
	/** A declined state is dropped, not snapped to: it is a round trip behind the predicted head, and for an owner stock behaviour is no correction at all. */
	TryConsumeAuthoritativeState(Object, ServerFrame, X, R, nullptr, nullptr, nullptr);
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

int32 UCadenceStateCacheSubsystem::AgeOutPendingGTResims(uint64 OldestRestorableFrame)
{
	check(IsInGameThread());

	PendingGTResims.RemoveAll([](const FCadenceGTResimTarget& Target) { return !Target.Object.IsValid(); });
	const int32 NumDropped = PendingGTResims.RemoveAll([OldestRestorableFrame](const FCadenceGTResimTarget& Target)
	{
		return Target.LocalFrame < OldestRestorableFrame;
	});

	if (NumDropped > 0)
	{
		UE_CADENCE_LOG(Warning, "[statecache] %d queued resim(s) dropped: their frame is older than lf=%llu, the oldest the state rings can restore. Those objects keep their current state until the next server state for them.",
			NumDropped, (unsigned long long)OldestRestorableFrame);
	}
	return NumDropped;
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

uint64 UCadenceStateCacheSubsystem::GetOldestRestorableFrame(uint64 HeadFrame)
{
	/** Ring holds Capacity frames including head; oldest is Head - (Capacity - 1), clamped at 0. */
	const uint64 Depth = (uint64)CadenceStateRingCapacity - 1;
	return (HeadFrame > Depth) ? (HeadFrame - Depth) : 0;
}

void UCadenceStateCacheSubsystem::RewindAllToFrame(uint64 RewindFrame, TArray<UObject*>& OutRestored, TArray<UObject*>& OutSkipped, uint64 LiveSlotFrame)
{
	check(IsInGameThread());
	OutRestored.Reset();
	OutSkipped.Reset();

	TArray<UObject*> OrderedObjects;
	GatherTrackedObjectsByDepth(OrderedObjects);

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
		const FStateFrameEntry* StoredEntry = (bPlayedBack && RewindFrame != LiveSlotFrame) ? FindPlaybackSlot(Reg->Ring, RewindFrame) : FindSlot(Reg->Ring, RewindFrame);
		Reg->PlaybackLandedFrame = (bPlayedBack && StoredEntry != nullptr && StoredEntry->bAuthoritative) ? StoredEntry->Frame : TNumericLimits<uint64>::Max();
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
	check(IsInGameThread());

	if (CVarCadenceStateReplicationEnable.GetValueOnGameThread() == 0)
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
	FStateFrameEntry* Slot = Reg ? FindSlot(Reg->Ring, LocalFrame) : nullptr;
	if (Slot == nullptr)
	{
		return false;
	}

	const bool bMatches = Reg->Source->OpaqueStatesMatch_GameThread(Slot->State.Opaque, Bytes);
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
	const bool bMismatchStands = Slot->bOpaqueAuthoritative && !Slot->bOpaqueMatched;
	Slot->State.Opaque = TArray<uint8>(Bytes.GetData(), Bytes.Num());
	Slot->bOpaqueAuthoritative = true;
	Slot->bOpaqueMatched = bMatches && !bMismatchStands;

	if (CVarCadenceStateCacheDebugLog.GetValueOnGameThread() != 0)
	{
		UE_CADENCE_LOG(Log, "[statecache] %ls opaque state for '%ls' at lf=%llu", bMatches ? TEXT("CONFIRMED") : TEXT("MISPREDICT"), *Reg->Source->GetDebugName(), LocalFrame);
	}

	const bool bResimAlways = UCadenceSubsystem::IsVariableFrame(GetWorld()) && UCadenceSubsystem::IsVariableFrameResimAlways();
	if (!bMatches || bResimAlways)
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
		if (FrameMetas.IsEmpty() || NewestMetaFrame == TNumericLimits<uint64>::Max())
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

		/** The earliest slot at or past the server's instant: the first whose state holds everything the server's does. */
		const uint64 Capacity = static_cast<uint64>(FrameMetas.Num());
		const uint64 Oldest = (NewestMetaFrame + 1 > Capacity) ? (NewestMetaFrame + 1 - Capacity) : 0;
		bool bAnyStamped = false;
		for (uint64 Frame = Oldest; Frame <= NewestMetaFrame; ++Frame)
		{
			const FCadenceFrameMeta& Meta = FrameMetas[Frame % Capacity];
			if (Meta.Frame != Frame || Meta.ServerStamp == INDEX_NONE)
			{
				continue;
			}
			bAnyStamped = true;
			const double SlotInstant = static_cast<double>(Meta.ServerStamp) + ((StepSeconds <= 0.0) ? 0.0 : Meta.CarrySeconds / StepSeconds);
			if (SlotInstant >= ServerInstant)
			{
				OutLocalFrame = Frame;
				return true;
			}
		}

		/** Past every recorded slot: the live one is the first that can hold it. */
		if (bAnyStamped)
		{
			OutLocalFrame = NewestMetaFrame + 1;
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
	if (FrameMetas.IsEmpty())
	{
		return nullptr;
	}
	const FCadenceFrameMeta& Meta = FrameMetas[Frame % FrameMetas.Num()];
	return (Meta.Frame == Frame) ? &Meta : nullptr;
}

void UCadenceStateCacheSubsystem::SetFrameMeta(uint64 Frame, const FCadenceFrameMeta& InMeta)
{
	check(IsInGameThread());

	if (FrameMetas.Num() != CadenceStateRingCapacity)
	{
		FrameMetas.SetNum(CadenceStateRingCapacity);
	}

	/** A state consumed before the frame's clock was written stays noted. */
	FCadenceFrameMeta& Meta = FrameMetas[Frame % FrameMetas.Num()];
	const int64 KeptAuthoritativeStamp = (Meta.Frame == Frame) ? Meta.AuthoritativeStamp : static_cast<int64>(INDEX_NONE);
	Meta = InMeta;
	Meta.Frame = Frame;
	Meta.AuthoritativeStamp = KeptAuthoritativeStamp;

	if (NewestMetaFrame == TNumericLimits<uint64>::Max() || Frame > NewestMetaFrame)
	{
		NewestMetaFrame = Frame;
	}
}

void UCadenceStateCacheSubsystem::NoteAuthoritativeStamp(uint64 LocalFrame, int64 ServerFrame)
{
	check(IsInGameThread());

	if (FrameMetas.Num() != CadenceStateRingCapacity)
	{
		FrameMetas.SetNum(CadenceStateRingCapacity);
	}

	/** A slot ahead of the recorded clocks (the live one) gets an entry holding only the stamp; SetFrameMeta fills the rest when its frame ends. */
	FCadenceFrameMeta& Meta = FrameMetas[LocalFrame % FrameMetas.Num()];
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
	NoteAuthoritativeStamp(LocalFrame, ServerFrame);
	FRegisteredSource* Reg = FindSource(Object);
	if (FStateFrameEntry* Slot = Reg ? FindSlot(Reg->Ring, LocalFrame) : nullptr)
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
		if (Object == nullptr || Reg == nullptr || Reg->Ring.Slots.IsEmpty())
		{
			continue;
		}

		const FStateFrameEntry& Slot = Reg->Ring.Slots[Frame % Reg->Ring.Slots.Num()];
		if (Slot.Frame == Frame && (Slot.bAuthoritative || Slot.bOpaqueAuthoritative))
		{
			OutObjects.Add(Object);
			if (OutStamps != nullptr)
			{
				OutStamps->Add(Slot.AuthoritativeStamp);
			}
		}
	}
}

void UCadenceStateCacheSubsystem::SavePredictedOpaqueForAlignment(uint64 Frame, TConstArrayView<UObject*> MovedObjects)
{
	check(IsInGameThread());
	AlignedOpaques.Reset();
	for (const TPair<int32, TWeakObjectPtr<UObject>>& Pair : TrackedObjectsById)
	{
		UObject* Object = Pair.Value.Get();
		const FRegisteredSource* Reg = Sources.Find(Pair.Key);
		if (Object == nullptr || Reg == nullptr || Reg->Ring.Slots.IsEmpty() || !MovedObjects.Contains(Object))
		{
			continue;
		}
		const FStateFrameEntry& Slot = Reg->Ring.Slots[Frame % Reg->Ring.Slots.Num()];
		if (Slot.Frame != Frame)
		{
			continue;
		}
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
		if (!Slot.bAuthoritative)
		{
			Kept.Summary = Slot.State.Summary;
		}
		if (!Slot.bOpaqueAuthoritative && !Slot.State.Opaque.IsEmpty())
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
	if (Reg == nullptr || Reg->Ring.Slots.IsEmpty())
	{
		return false;
	}
	const FStateFrameEntry& Slot = Reg->Ring.Slots[Frame % Reg->Ring.Slots.Num()];
	if (Slot.Frame != Frame)
	{
		return false;
	}
	OutSlot.bSummaryAuthoritative = Slot.bAuthoritative;
	OutSlot.bOpaqueAuthoritative = Slot.bOpaqueAuthoritative;
	OutSlot.bOpaqueMatched = Slot.bOpaqueMatched;
	OutSlot.PredictedSummary = Slot.PredictedSummary;
	OutSlot.AuthoritativeStamp = Slot.AuthoritativeStamp;
	return true;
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
		const FCadenceSourceState* Stored = Reg ? ReadEntry(Reg->Ring, Frame) : nullptr;
		if (Stored == nullptr)
		{
			continue;
		}
		const TSharedPtr<ICadenceStateSource> Source = Reg->Source;
		const FStateFrameEntry& Slot = Reg->Ring.Slots[Frame % Reg->Ring.Slots.Num()];
		const FCadenceBodyState Summary = (Slot.bAuthoritative && Slot.PredictedSummary.IsSet()) ? Slot.PredictedSummary.GetValue() : Stored->Summary;
		const TArray<uint8> Opaque = Stored->Opaque;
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

void UCadenceStateCacheSubsystem::BeginVisualCorrection()
{
	check(IsInGameThread());

	for (TPair<int32, FRegisteredSource>& Pair : Sources)
	{
		FRegisteredSource& Reg = Pair.Value;
		Reg.VisualBeforeCorrection.Reset();
		Reg.VisualSimBeforeCorrection.Reset();
		FTransform Simulated;
		if (CVarCadenceRenderSmoothingEnable.GetValueOnGameThread() == 0 || !Reg.Source.IsValid() || !Reg.Source->IsValid_GameThread() || !Reg.Source->GetVisualTransform_GameThread(Simulated))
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

	const double MinErrorCm = CVarCadenceRenderSmoothingMinErrorCm.GetValueOnGameThread();
	const double MinErrorDeg = CVarCadenceRenderSmoothingMinErrorDeg.GetValueOnGameThread();
	const double MaxErrorCm = CVarCadenceRenderSmoothingMaxErrorCm.GetValueOnGameThread();
	const bool bLog = CVarCadenceRenderSmoothingDebugLog.GetValueOnGameThread() != 0;
	const bool bDraw = CVarCadenceRenderSmoothingDebugDraw.GetValueOnGameThread() != 0;
	const double FadeSeconds = (CVarCadenceRenderSmoothingMode.GetValueOnGameThread() == 1)
		? 3.0 * FMath::Max(CVarCadenceRenderSmoothingHalfLife.GetValueOnGameThread(), CVarCadenceRenderSmoothingAngularHalfLife.GetValueOnGameThread())
		: FMath::Max(CVarCadenceRenderSmoothingDuration.GetValueOnGameThread(), CVarCadenceRenderSmoothingAngularDuration.GetValueOnGameThread());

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
				const FVector ZOffset(0.0, 0.0, CVarCadenceRenderSmoothingDebugDrawZOffset.GetValueOnGameThread());
				DrawDebugBox(GetWorld(), ZOffset + Now.GetLocation(), FVector(4.0, 2.0, 2.0), Now.GetRotation(), FColor::Red, false, CVarCadenceRenderSmoothingDebugDrawSeconds.GetValueOnGameThread(), 0, 0.5f);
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
			const FVector ZOffset(0.0, 0.0, CVarCadenceRenderSmoothingDebugDrawZOffset.GetValueOnGameThread());
			DrawDebugBox(GetWorld(), ZOffset + Now.GetLocation(), FVector(4.0, 2.0, 2.0), Now.GetRotation(), FColor::Red, false, CVarCadenceRenderSmoothingDebugDrawSeconds.GetValueOnGameThread(), 0, 0.5f);
			DrawDebugDirectionalArrow(GetWorld(), ZOffset + Now.GetLocation(), ZOffset + Shown.GetLocation(), 1.0f, FColor::Red, false, CVarCadenceRenderSmoothingDebugDrawSeconds.GetValueOnGameThread(), 0, 0.5f);
		}
#endif
	}
}

void UCadenceStateCacheSubsystem::DecayVisualOffsets(float DeltaSeconds)
{
	check(IsInGameThread());

	const bool bEnabled = CVarCadenceRenderSmoothingEnable.GetValueOnGameThread() != 0;
	const double MinErrorCm = CVarCadenceRenderSmoothingMinErrorCm.GetValueOnGameThread();
	const double MinErrorDeg = CVarCadenceRenderSmoothingMinErrorDeg.GetValueOnGameThread();
	const bool bLogEveryFrame = CVarCadenceRenderSmoothingDebugLog.GetValueOnGameThread() >= 2;
	const bool bDraw = CVarCadenceRenderSmoothingDebugDraw.GetValueOnGameThread() != 0;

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
			const FVector ZOffset(0.0, 0.0, CVarCadenceRenderSmoothingDebugDrawZOffset.GetValueOnGameThread());
			const FVector Rendered = Simulated.GetLocation() + Translation;
			const FQuat RenderedRotation = (Rotation * Simulated.GetRotation()).GetNormalized();
			DrawDebugBox(GetWorld(), ZOffset + Simulated.GetLocation(), FVector(2.0, 1.0, 1.0), Simulated.GetRotation(), FColor::Yellow, false, CVarCadenceRenderSmoothingDebugDrawSeconds.GetValueOnGameThread(), 0, 0.5f);
			DrawDebugBox(GetWorld(), ZOffset + Rendered, FVector(2.0, 1.0, 1.0), RenderedRotation, FColor::Green, false, CVarCadenceRenderSmoothingDebugDrawSeconds.GetValueOnGameThread(), 0, 0.5f);
			DrawDebugDirectionalArrow(GetWorld(), ZOffset + Simulated.GetLocation(), ZOffset + Rendered, 1.0f, FColor::Blue, false, CVarCadenceRenderSmoothingDebugDrawSeconds.GetValueOnGameThread(), 0, 0.5f);
		}
#endif
	}
}

void UCadenceStateCacheSubsystem::RecaptureFrame(uint64 Frame, const TArray<UObject*>& Objects, uint64 LiveSlotFrame)
{
	check(IsInGameThread());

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
		const FStateFrameEntry* Slot = FindSlot(Sources.FindChecked(SourceId).Ring, Frame);

		/**
		 * A source nothing in the replay writes, server driven or driven by local code outside the replay:
		 * play its landed history back and keep the ring as it is.
		 * The replay visits frames in order, so the latest landed frame it passed stands until a later one lands.
		 */
		if (IsPlayedBack(*Reg))
		{
			FRegisteredSource& Current = Sources.FindChecked(SourceId);
			/** The live slot is the stock path's: a played-back source keeps what the head frame left on it. */
			const FStateFrameEntry* Landed = (Frame == LiveSlotFrame || (Slot != nullptr && Slot->bAuthoritative)) ? Slot
				: ((Current.PlaybackLandedFrame != TNumericLimits<uint64>::Max()) ? FindSlot(Current.Ring, Current.PlaybackLandedFrame) : nullptr);
			if (Landed != nullptr && Landed->bAuthoritative)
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

		if (Slot != nullptr && Slot->bOpaqueAuthoritative)
		{
			/** The server's opaque state replaces what the replay derived, so later frames continue from it. A summary the server did not correct is the replay's. */
			const bool bSummaryAuthoritative = Slot->bAuthoritative;
			const FCadenceBodyState AuthoritativeSummary = Slot->State.Summary;
			const TArray<uint8> AuthoritativeOpaque = Slot->State.Opaque;
			FCadenceBodyState ReplayedSummary;
			const bool bReadReplayedSummary = !bSummaryAuthoritative && Source->ReadState_GameThread(ReplayedSummary);
			if (FRegisteredSource* Current = Sources.Find(SourceId))
			{
				if (FStateFrameEntry* CurrentSlot = FindSlot(Current->Ring, Frame); CurrentSlot != nullptr && bReadReplayedSummary)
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

		if (Slot != nullptr && Slot->bAuthoritative)
		{
			/** The server's summary stays; the replay's own opaque state is kept, as a transform correction knows nothing of it. */
			const FCadenceBodyState Authoritative = Slot->State.Summary;
			TArray<uint8> ReplayedOpaque;
			Source->SaveOpaqueState_GameThread(ReplayedOpaque);
			if (FRegisteredSource* Current = Sources.Find(SourceId))
			{
				if (FStateFrameEntry* CurrentSlot = FindSlot(Current->Ring, Frame))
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
				WriteSlot(Current->Ring, Frame, State);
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
			if (const APlayerState* Driver = Reg->Source->GetDrivingPlayer_GameThread())
			{
				OutPlayers.AddUnique(Driver);
			}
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

	for (const TPair<int32, TWeakObjectPtr<UObject>>& Pair : TrackedObjectsById)
	{
		UObject* Object = Pair.Value.Get();
		const FRegisteredSource* Reg = Sources.Find(Pair.Key);
		if (Object == nullptr || Reg == nullptr || !Reg->Source.IsValid() || !Reg->Source->IsValid_GameThread() || Reg->Source->IsAttached_GameThread()
			|| Reg->Source->GetDrivingPlayer_GameThread() != Driver)
		{
			continue;
		}

		/** A frame only: the rewind reads whatever the slot holds, and only the input the prediction was built on was wrong. */
		if (ReadEntry(Reg->Ring, LocalFrame) != nullptr)
		{
			QueueGTResim(Object, LocalFrame, /*bReplaysInput*/ true);
			++NumQueued;
		}
	}
	return NumQueued;
}
