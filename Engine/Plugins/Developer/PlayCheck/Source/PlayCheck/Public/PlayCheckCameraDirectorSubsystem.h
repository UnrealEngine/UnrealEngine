// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Engine/EngineBaseTypes.h"
#include "Math/IntRect.h"
#include "Stats/Stats.h"
#include "Subsystems/WorldSubsystem.h"
#include "Templates/SubclassOf.h"
#include "WorldPartition/WorldPartitionStreamingSource.h"

#include "PlayCheckCameraDirectorSubsystem.generated.h"

#define UE_API PLAYCHECK_API

class AActor;
class ACameraActor;
class APlayerController;
class UCameraComponent;
class USceneComponent;
class UWorldPartitionSubsystem;
struct FMinimalViewInfo;

// What a shot frames itself around. The anchor is resolved once per tick and is the
// point every offset, radius and orbit is measured from.
UENUM(BlueprintType)
enum class EPlayCheckFramingAnchor : uint8
{
	// The subject actor's COLLISION-only bounds origin. The collision filter is the whole point:
	// a weapon mesh, a cape or a particle system would otherwise swell the RENDER bounds and
	// jitter the frame between ticks, so a shot that is supposed to hold still would not. An actor
	// with no colliding component falls back to the subject's own drawn extent (ComputeSubjectBounds),
	// the box the in-frame diagnostic projects, and failing that to the subject's origin.
	StableBounds,

	// The subject's own socket transform location, which needs no bounds API at all. This is the
	// socket and bone case's natural anchor, and what it unlocks: a shot aimed at a foot socket
	// at ground contact frames the footstep dust without ever holding a handle to the dust.
	ActorOrigin
};

// What a shot does when its subject stops existing. Chosen PER SHOT rather than fixed,
// because the agent validating quality is the one who knows which it wants.
UENUM(BlueprintType)
enum class EPlayCheckSubjectLostPolicy : uint8
{
	// Freeze on the last relationship resolved while the subject was still valid, and keep
	// filming. This is the rocket-impact case: a camera on a projectile must survive its own
	// subject's destruction and keep filming the trail and the impact FX for many seconds,
	// because the footage worth reviewing plays AFTER the projectile is gone.
	Hold,

	// Terminate the shot and run teardown. The DEFAULT, because ending is the conservative
	// behaviour and the other two are deliberate choices.
	End,

	// Switch the subject to the bare world transform supplied at arm time and carry on.
	FallbackTransform
};

// The thing a staged shot is aimed at. One {component, socket} pair covers four subject kinds,
// because USceneComponent::GetSocketTransform(Name, RTS_World) resolves an actor root, a named
// component, a socket and a bone through the same virtual call (SceneComponent.h:795-801;
// SkinnedMeshComponent.h:1360, where GetBoneTransform is literally an alias for it). The bare
// world transform is the fifth case and needs no component at all.
//
// Deliberately NOT a USTRUCT: nothing reflected takes or returns it, and keeping it out of the
// reflected surface keeps the published verb signatures simple.
struct FPlayCheckCameraSubject
{
	TWeakObjectPtr<USceneComponent> Component;
	FName SocketName = NAME_None;
	FTransform WorldTransform = FTransform::Identity;
	bool bUseWorldTransform = false;

	// Short uppercase identifier for logs, and for the burned-in frame telemetry.
	FString SubjectId;
};

// An amendment to the armed shot's rigid-offset follow and framing -- what `camera.track` parses
// into and what TrackSubjectFromRequest takes. Each value has a "was this field SET" companion, and
// ONLY a field whose companion is true is applied: every other field keeps whatever the armed shot
// already had. Set the value AND its companion; a value with its companion left false is ignored.
// Values are Unreal units (centimetres) and degrees.
//
// The companion is what makes "the caller left this out" different from "the caller passed the
// group's neutral value", and a group-wide flag could not tell the two apart: it copied the
// OPTIONS STRUCT'S DEFAULTS over an armed anchor, anchor offset and framing radius, so a
// `camera.track offset=...` with no `anchor=` silently reframed a staged shot onto a different
// point. Every verb that merges into a running shot routes through a request like this one.
USTRUCT(BlueprintType)
struct FPlayCheckCameraTrackRequest
{
	GENERATED_BODY()

	// The lens position relative to the framing anchor, in the subject's frame.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FVector Offset = FVector::ZeroVector;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	bool bOffsetSet = false;

	// The lens rotation relative to the subject.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FRotator OffsetRotation = FRotator::ZeroRotator;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	bool bOffsetRotationSet = false;

	// The point every offset, radius and orbit is measured from.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	EPlayCheckFramingAnchor Anchor = EPlayCheckFramingAnchor::StableBounds;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	bool bAnchorSet = false;

	// Moves the anchor itself, e.g. up to the subject's head.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FVector AnchorOffset = FVector::ZeroVector;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	bool bAnchorOffsetSet = false;

	// True composes AnchorOffset in world space; false in the subject's local space.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	bool bAnchorOffsetIsWorldSpace = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	bool bAnchorOffsetSpaceSet = false;

	// The distance to hold the lens at along Offset's direction. 0 takes Offset at its own length.
	// Needs a non-zero offset (armed or in this request) to give it a direction.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	double FramingRadius = 0.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	bool bFramingRadiusSet = false;

	// Keep the shot running at least this many more frames / world seconds from now (capped at the
	// shot ceilings). 0 leaves the armed budget alone, and so does a budget on a clock the shot has no
	// budget on while it runs on the other one.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	int32 Frames = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	float Seconds = 0.0f;
};

// An amendment that swings the armed shot's lens around the framing anchor at a FIXED radius -- what
// `camera.orbit` parses into and what OrbitSubjectFromRequest takes. Same companion rule as the track
// request: only fields whose companion is true are applied. On the orbit that FIRST arms a shot, an
// unnamed radius or elevation is taken from the staged lens (as the start bearing always is), and so is
// an unnamed aim offset while both of those are unnamed too: then arming moves nothing. A named radius
// or elevation moves the lens, and an unnamed aim then looks straight at the anchor. On a later
// amendment an unnamed field keeps its armed value. A ZERO arc is a DELIBERATE value here (an aim-only
// gimbal), never an absent one, which is exactly why the arc needs a companion of its own rather than a
// neutrality test.
USTRUCT(BlueprintType)
struct FPlayCheckCameraOrbitRequest
{
	GENERATED_BODY()

	// Lens-to-anchor distance in Unreal units, held exactly for the whole orbit. Must be positive when
	// named; unnamed on the first orbit it is the staged lens's distance from the anchor.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	double Radius = 0.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	bool bRadiusSet = false;

	// TOTAL degrees swept over the shot's budget, not a rate. 0 aims without moving.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	double ArcDegrees = 0.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	bool bArcSet = false;

	// Degrees above the anchor's horizontal plane, within +/-89. Unnamed on the first orbit, the
	// staged lens's own elevation from the anchor.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	double ElevationDegrees = 0.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	bool bElevationSet = false;

	// The lens rotation relative to looking straight at the anchor, held as the orbit swings. Zero
	// looks straight at it. Unnamed on a first orbit that names no radius or elevation either, the
	// staged lens's own aim relative to the anchor, so the lens neither moves nor turns on arming.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	FRotator AimOffset = FRotator::ZeroRotator;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	bool bAimOffsetSet = false;

	// Keep the shot running at least this many more frames / world seconds from now (capped at the
	// shot ceilings). 0 leaves the armed budget alone, and so does a budget on a clock the shot has no
	// budget on while it runs on the other one.
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	int32 Frames = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "PlayCheck")
	float Seconds = 0.0f;
};

// The active subject's identity and the lens-to-subject geometry, measured fresh against the camera
// manager's view at call time -- the same numbers each captured frame records in manifest.json.
USTRUCT(BlueprintType)
struct FPlayCheckSubjectTelemetry
{
	GENERATED_BODY()

	// False when no shot is armed, no camera manager is reachable, or the subject has gone invalid and
	// the director's next tick has not yet applied its subject-lost policy; every other field is then its
	// sentinel (empty, -1). Check this before reading the others: -1 is also a legal bearing, so the
	// bearing's sentinel alone cannot tell "not measurable" from a real reading.
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	bool bMeasurable = false;

	// Short uppercase identifier of the subject, as burned into the frame telemetry.
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	FString SubjectId;

	// Lens-to-anchor distance, Unreal units.
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	double SubjectDistanceUu = -1.0;

	// World yaw from the anchor to the lens, degrees in [-180, 180] -- the quantity an orbit
	// integrates. Its -1 sentinel is inside that range; only bMeasurable says whether it is real.
	UPROPERTY(BlueprintReadOnly, Category = "PlayCheck")
	double SubjectBearingDegrees = -1.0;
};

// The armed shot. Every field belongs to exactly one GROUP, and a group is the unit the arming
// merge reports on: rigid, framing, orbit, lens, budget. The COPY, however, is per FIELD under
// that field's own "was this named" companion, never wholesale per group -- a wholesale group copy
// is what let an unnamed field overwrite an armed one. Runtime fields belong to no group and are
// never copied, because a merge amends a running shot rather than restarting it.
struct FPlayCheckShotState
{
	// -- Rigid group. Naming only a rotation must not zero an armed offset, so each field carries
	// its own companion.
	FVector RigidOffset = FVector::ZeroVector;
	bool bRigidOffsetSet = false;
	FRotator RigidRotation = FRotator::ZeroRotator;
	bool bRigidRotationSet = false;

	// -- Framing group. One companion per field, because a default enum value is
	// indistinguishable from a deliberate one and a default vector is indistinguishable from a
	// deliberate zero.
	EPlayCheckFramingAnchor Anchor = EPlayCheckFramingAnchor::StableBounds;
	bool bAnchorSet = false;
	FVector AnchorOffset = FVector::ZeroVector;
	bool bAnchorOffsetSet = false;
	bool bAnchorOffsetIsWorldSpace = false;
	bool bAnchorOffsetSpaceSet = false;
	// The distance to frame the camera at, in Unreal units. Neutral value 0.0, meaning "use the
	// supplied offset verbatim and do not re-derive a distance".
	double FramingRadius = 0.0;
	bool bFramingRadiusSet = false;

	// -- Orbit group. One companion per field for the same reason: an aim-only gimbal is
	// this same orbit at a ZERO arc, so a zero arc is a value and not an absence, and a shot that
	// named only a radius must keep the elevation it was already orbiting at.
	double OrbitTotalArcDegrees = 0.0;
	bool bOrbitArcSet = false;
	double OrbitRadius = 0.0;
	bool bOrbitRadiusSet = false;
	double OrbitElevationDegrees = 0.0;
	bool bOrbitElevationSet = false;
	FRotator OrbitAimOffset = FRotator::ZeroRotator;
	bool bOrbitAimOffsetSet = false;
	// The world yaw from the anchor to the lens when the orbit first armed, so the orbit starts where
	// the staged lens already was. The travelled arc is added to it. Only the arming verb names it.
	double OrbitStartBearingDegrees = 0.0;
	bool bOrbitStartBearingSet = false;

	// -- Lens group. GEOMETRIC ONLY: transform,
	// field of view, aspect ratio, projection mode and the near clip plane. Depth of field,
	// focus distance, exposure lock and post-process overrides are ABSENT, not stubbed.
	//
	// There is NO far-clip field, key or parameter anywhere. The far plane is deliberately out of
	// scope, so nothing here stores, parses, honours or refuses one -- `far` is simply
	// an unknown option key and is refused exactly like any other typo. For the record, and so it
	// is not rediscovered later: FMinimalViewInfo has no perspective far plane at all
	// (only OrthoFarClipPlane, CameraTypes.h:90), because UE uses a reversed-Z infinite-far
	// projection.
	//
	// Each field carries an explicit "was this set" companion, so the merge can tell a neutral
	// field from a deliberate zero.
	double FieldOfViewDegrees = 0.0;
	bool bFieldOfViewSet = false;
	double AspectRatio = 0.0;
	bool bAspectRatioSet = false;
	// Set TRUE alongside an explicit aspect ratio, because the engine honours AspectRatio only
	// when this flag is true (CameraComponent.h:107, its EditCondition); or set either way on its
	// own by an explicit constrain request. The companion says whether anything set it. The
	// staged camera itself starts unconstrained (ConfigureStagedCameraComponent).
	bool bConstrainAspectRatio = false;
	bool bConstrainAspectRatioSet = false;
	bool bProjectionIsOrthographic = false;
	bool bProjectionModeSet = false;
	double OrthoWidthUu = 0.0;
	bool bOrthoWidthSet = false;
	double NearClipUu = 0.0;
	bool bNearClipSet = false;

	// -- Subject-loss group. Not part of the merge: it is set once per shot by its own
	// verb and a later track / orbit / lens call must not disturb it.
	EPlayCheckSubjectLostPolicy SubjectLostPolicy = EPlayCheckSubjectLostPolicy::End;
	FTransform FallbackWorldTransform = FTransform::Identity;
	bool bFallbackTransformSupplied = false;

	// -- Budget group.
	double BudgetSeconds = 0.0;
	int32 BudgetFrames = 0;

	// -- Runtime. Never copied by a merge: copying any of these restarts a shot the caller meant
	// to amend, and merging an elapsed count into a budget ends it on the very next tick.
	double ElapsedWorldSeconds = 0.0;
	int32 FramesElapsed = 0;
	double OrbitArcTravelledDegrees = 0.0;
	bool bLensApplicationLogged = false;

	// The last relationship resolved while the subject was still valid. Cached EVERY tick, so
	// the Hold policy freezes on a real value rather than on a default. The anchor is frozen
	// alongside the pose: freezing only the pose would move the lens on the loss frame, because
	// a bounds anchor and a socket-origin anchor are not the same point.
	FTransform LastGoodSubjectTransform = FTransform::Identity;
	FVector LastGoodAnchorLocation = FVector::ZeroVector;
	bool bAnchorFrozen = false;

	// The degenerate-collision-bounds fallback is reported EXACTLY once per shot, guarded by this
	// flag. mutable because ResolveFramingAnchor is const and is reached four ways per tick -- the
	// transform write, the framing diagnostics, the capture manager's per-captured-frame telemetry
	// read and any status poll -- so an ungated line was 3+ warnings per tick for the life of a
	// shot, which is the availability problem this class designs around everywhere else.
	mutable bool bDegenerateBoundsLogged = false;
	// The same, for a subject component with no owning actor.
	mutable bool bOwnerlessBoundsLogged = false;

	// The loss transition is logged EXACTLY once, guarded by this flag. A per-frame line would
	// flood a multi-second hold, which is a real availability problem for the agent that has to
	// read the log. The count makes "exactly once" a measurement rather than an inference.
	bool bSubjectLossLogged = false;
	int32 SubjectLossLogCount = 0;

	// The "unchanged" half of the subject diagnostic. The weak pointer answers "valid"; it does
	// not answer "the same thing". RECORDED, never acted on -- every framing measurement is a
	// diagnostic, surfaced through the shot diagnostics and the frame telemetry.
	bool bSubjectIdentityChanged = false;
	int32 SubjectIdentityChangedAtFrame = INDEX_NONE;

	// -- The three framing measurements, computed on EVERY tick of an armed shot, at the end of the
	// world's actor tick (FWorldDelegates::OnWorldPostActorTick), after the camera update.
	//
	// They are DIAGNOSTICS and nothing else. Not one of them ends a shot, refuses a
	// stage, aborts a capture or changes the value written to the camera, and nothing anywhere
	// turns them into a pass/fail verdict. The reason is measured rather than stylistic: a
	// displacement check once passed a backwards walk into a wall AND a 16,572-unit
	// fall, and the resolution was to stop gating on the metric and start looking at the frames.
	// The design intent is "helpful to debug without bothering the user" -- an agent that has
	// already noticed something looks wrong reads these; nothing else consults them.
	//
	// The lens half of every measurement is the staged camera's view, the one the staged view draws, and
	// WHEN it is read is load-bearing: after the world's actors have ticked (LevelTick.cpp:1906), so the
	// lens and the subject describe the same tick, which is also the state the frame drawn after it shows.
	// Read inside the director's own tick, a subject running at 600 uu/s read 20 uu out of a +/-9 uu
	// band on a lens that held 450.000 uu on every captured frame.

	// Measurement 1: does the subject project inside the frame, through the ACTUAL view
	// matrix. bInFrameMeasurable is false when ULocalPlayer::GetProjectionData declined -- no
	// viewport, or a zero-sized one (LocalPlayer.cpp:1150) -- which is "not measurable this frame"
	// and is recorded rather than asserted.
	bool bSubjectInFrame = false;
	bool bInFrameMeasurable = false;
	bool bSubjectBehindLens = false;
	FVector2D SubjectPixelLowerLeft = FVector2D::ZeroVector;
	FVector2D SubjectPixelUpperRight = FVector2D::ZeroVector;
	bool bSubjectPixelBoxResolved = false;
	FIntRect ConstrainedViewRect = FIntRect(0, 0, 0, 0);
	// How many of the subject bounding box's eight corners fell inside the frustum's lateral
	// planes this tick. Kept because it is the only measurement that distinguishes "just clipping
	// the edge" from "dead centre", and the pixel box cannot: GetPixelBoundingBox CLAMPS every
	// projected point into the view rect (LocalPlayer.cpp:1078-1079), so an entirely off-screen
	// subject still reports a box that lies inside the rect.
	int32 SubjectCornersInFrame = 0;
	// What the box the in-frame test projects was taken from, and its half-size: ComputeSubjectBounds'
	// "rendered" (the subject's drawn primitives, child-actor parts included, a follow camera and its
	// boom excluded -- the actor's whole bounds put a 2020 uu cube around a 183 uu character, with the
	// staged lens inside it) or "colliding", else "fixed_box" (a bare world transform, a bare scene
	// component), a SubjectBoundsFallbackExtentUu box around the anchor.
	const TCHAR* SubjectBoundsSource = TEXT("none");
	FVector SubjectBoundsExtentUu = FVector::ZeroVector;

	// Measurement 2: did the lens-to-subject distance hold within the requested band.
	// The distance is read from the camera manager, never from the rig: a project camera component
	// writes its mode-stack result back onto its own transform every frame, so a component read
	// returns last frame's output, and no static property predicted any camera defect this
	// pipeline has hit. The raw numbers are kept, not just the boolean -- this is the measurement
	// that caught a 274 uu shot collapsing to 69.3 uu.
	double LensToSubjectDistanceUu = -1.0;
	double LensToSubjectBearingDegrees = 0.0;
	double RequestedDistanceUu = 0.0;
	double RequestedDistanceBandMinUu = 0.0;
	double RequestedDistanceBandMaxUu = 0.0;
	bool bDistanceInBand = true;
	bool bDistanceMeasurable = false;

	// Measurement 3: did the subject handle stay valid and unchanged. A shot that lost
	// its subject and carried on under Hold or FallbackTransform reads bSubjectValid false from
	// that tick onwards -- the policy switches the subject to a bare world transform, which would
	// otherwise make a held shot read as though nothing had happened. bChangePermittedByPolicy is
	// what keeps that from reading as a fault.
	bool bSubjectValid = true;
	bool bChangePermittedByPolicy = false;

	// -- The rolling per-shot record. Counts, the first and last tick each measurement went out of
	// band, and the worst value observed for each. This is how a measurement that tripped for two
	// ticks in the middle of a shot is still readable at the end of it.
	int32 OutOfFrameTickCount = 0;
	int32 FirstOutOfFrameTick = INDEX_NONE;
	int32 LastOutOfFrameTick = INDEX_NONE;
	// -1 until a tick could measure it: 8, the best value, would claim every corner was seen.
	int32 WorstSubjectCornersInFrame = -1;
	int32 BehindLensTickCount = 0;
	int32 NotMeasurableTickCount = 0;
	// Director ticks that wrote a transform but got no measurement: OnWorldPostActorTick fires only
	// when the world ticks its actors, which a time-only tick, an actor-tick-disabled world or a client
	// without an open server connection does not. Counted on the director's next tick, the one that
	// retires a spent shot included.
	int32 UnmeasuredTickCount = 0;

	int32 OutOfBandTickCount = 0;
	int32 FirstOutOfBandTick = INDEX_NONE;
	int32 LastOutOfBandTick = INDEX_NONE;
	double WorstDistanceDeviationUu = 0.0;
	double WorstLensToSubjectDistanceUu = -1.0;

	int32 SubjectInvalidTickCount = 0;
	int32 FirstSubjectInvalidTick = INDEX_NONE;

	// One log line per measurement per shot, on the tick it FIRST goes out of band. A per-tick
	// line floods the log an agent has to read, which is an availability problem of its own.
	bool bOutOfFrameLogged = false;
	bool bOutOfBandLogged = false;
	bool bSubjectInvalidLogged = false;

	// The world the shot was armed in, compared by identity every tick. A restarted Play In
	// Editor session tears the old world down and stands the new one up inside a single engine
	// tick, so a null check never sees a world-less frame in between.
	TWeakObjectPtr<UWorld> ArmedWorld;
};

// A staged shot's subject, how far it has run and the budget it runs against (0 for a budget it does not have).
struct FPlayCheckShotProgress
{
	FString SubjectId;
	int32 FramesElapsed = 0;
	double ElapsedWorldSeconds = 0.0;
	int32 BudgetFrames = 0;
	double BudgetSeconds = 0.0;
};

// How a shot ended, as the one teardown funnel recorded and broadcast it (OnShotEnded). A capture filming through the shot
// takes it up to say when and why its frames stopped being filmed through the staged camera. An end the director only
// notices on its next tick -- the view taken by another actor, the staged camera destroyed -- is recorded then, up to a
// frame after the picture changed.
struct FPlayCheckShotEnd
{
	// What ended it, as RestoreRecordedBaselines was told: "budget spent", "stop requested", "restaged", "subject lost",
	// "staged camera destroyed" (or "... before <verb>"), "viewing controller replaced", "play world replaced" or
	// "world deinitialized".
	FString Reason;

	// The shot as it stood when it ended.
	FPlayCheckShotProgress Progress;

	// When it ended: GFrameCounter, the world's game time and FPlatformTime::Seconds, the clock each captured frame's
	// wall_clock_time is read on.
	int64 EngineFrame = -1;
	double WorldTimeSeconds = -1.0;
	double WallClockSeconds = -1.0;

	// Whether it ended before this engine frame's camera update for the view the shot held, so the frame drawn in it is the
	// first without the shot; after the update, that frame still shows the staged view and the next one is the first. Inside
	// the world's tick the viewing camera manager says which: the world advances its time before its tick groups run, and
	// the camera manager stamps its cache with that time when it updates, so a stamp short of the world's time is an update
	// still to come. Outside the tick, while paused (the world's time holds) or with no camera manager left, the update is
	// still to come only if this director has not ticked this engine frame. What the rule cannot see reads as already
	// updated, placed a frame late and never early: an end from network receive ahead of the time advance, a tick that does
	// not advance the time (a time dilation of zero), two times the float stamp cannot tell apart, an UpdateCamera called
	// early, and under a pause whose controller still updates its camera, an end after this director's tick.
	bool bEndedBeforeCameraUpdate = false;

	// Whether the world was paused with the viewing controller's camera held (it updates only for a controller that ticks
	// fully while paused), so the frames drawn until play resumes still show the staged view and none can be named for it.
	bool bCameraHeldByPause = false;
};

class UPlayCheckCameraDirectorSubsystem;

// Every shot end as a director records it, with the director whose world it ended in. A capture takes up each end in the
// worlds it films as it happens, so none is lost however many end between two of the capture's ticks.
DECLARE_MULTICAST_DELEGATE_TwoParams(FOnPlayCheckShotEnded, const UPlayCheckCameraDirectorSubsystem& /*Director*/,
	const FPlayCheckShotEnd& /*ShotEnd*/);

// What moving the view off a view target does to the primitives it and the actors it owns carry, each named
// "Actor.Component". A staged camera filming a first-person pawn as an observer changes all three.
struct FPlayCheckViewTargetPrimitives
{
	// bOnlyOwnerSee: the engine draws them only for a view whose view target is in their owner chain, so the new view
	// hides them. A first-person weapon is the usual one.
	TArray<FString> OwnerOnly;

	// FirstPerson and not owner-only: still drawn, but the first-person field of view and scale come from the view's own
	// camera, and a staged camera sets neither, so they are drawn at their true place and size.
	TArray<FString> FirstPersonUnscaled;

	// bOwnerNoSee, which the engine forces on a WorldSpaceRepresentation: hidden while the old view target viewed them,
	// and drawn by the new view in place of the first-person ones.
	TArray<FString> OwnerNoSee;

	// Whether the new view is no longer the old view target's first-person view.
	bool LosesFirstPersonView() const
	{
		return !OwnerOnly.IsEmpty() || !FirstPersonUnscaled.IsEmpty();
	}

	// The non-empty lists for a log line, e.g. "1 owner-only primitive(s) hidden (Rifle.FP_Weapon); ...".
	FString Describe() const
	{
		TArray<FString> Parts;
		if (!OwnerOnly.IsEmpty())
		{
			Parts.Add(FString::Printf(TEXT("%d owner-only primitive(s) hidden (%s)"), OwnerOnly.Num(), *FString::Join(OwnerOnly, TEXT(", "))));
		}
		if (!FirstPersonUnscaled.IsEmpty())
		{
			Parts.Add(FString::Printf(TEXT("%d first-person primitive(s) drawn without the first-person field of view and scale (%s)"),
				FirstPersonUnscaled.Num(), *FString::Join(FirstPersonUnscaled, TEXT(", "))));
		}
		if (!OwnerNoSee.IsEmpty())
		{
			Parts.Add(FString::Printf(TEXT("%d owner-no-see primitive(s) drawn instead (%s)"), OwnerNoSee.Num(), *FString::Join(OwnerNoSee, TEXT(", "))));
		}
		return FString::Join(Parts, TEXT("; "));
	}
};

// Spawns a capture-owned camera into the live play world, draws the player's viewport from it
// without taking the player's view target (FPlayCheckStagedView), drives the camera's transform
// every frame, and hands everything back on stop.
//
// A UTickableWorldSubsystem rather than an actor tick or an FTSTicker, and that is load-bearing:
// FTickableGameObject::TickObjects runs inside the world tick (LevelTick.cpp:1821), after the physics
// group, so the transform it writes is the one the same frame's viewport draws. The capture module's
// own FTSTicker runs at LaunchEngineLoop.cpp:6125, after GEngine->Tick at :5881 has drawn the frame,
// so a driver there is a full frame late on every shot. ACameraActor itself never ticks
// (CameraActor.cpp:16 leaves PrimaryActorTick alone), so the driver has to be a separate object
// regardless.
UCLASS(MinimalAPI)
class UPlayCheckCameraDirectorSubsystem : public UTickableWorldSubsystem, public IWorldPartitionStreamingSourceProvider
{
	GENERATED_BODY()

public:
	// The staged actor's name prefix, and the only cross-plugin identifier for "this camera
	// belongs to the capture". It is load-bearing rather than cosmetic: this plugin ships no
	// UCameraComponent subclass, so the staged actor carries the engine's stock
	// component and a component-class test can no longer tell a staged camera from any other.
	static UE_API const TCHAR* const StagedCameraNamePrefix;

	// The whole view the staged player's viewport draws while a shot is staged, read the way FPlayCheckStagedView reads it.
	// False when nothing is staged.
	UE_API bool TryReadStagedView(FMinimalViewInfo& OutView) const;

	// The staged camera Controller's viewport draws from, or null when this world stages nothing for it.
	UE_API const ACameraActor* GetStagedCameraFor(const APlayerController& Controller) const;

	//~ IWorldPartitionStreamingSourceProvider: the staged camera streams the cells around it, as a view target would, while
	// the player's own streaming source keeps the cells around the player.
	virtual bool GetStreamingSources(TArray<FWorldPartitionStreamingSource>& OutStreamingSources) const override;
	virtual const UObject* GetStreamingSourceOwner() const override { return this; }

	// Budget ceilings, mirroring the drive loop's measured pair. A shot that outlives the session
	// that armed it is a leak, not a long shot.
	static constexpr int32 MaxShotFrames = 7200;
	static constexpr double MaxShotSeconds = 120.0;

	// The orbit elevation bound. At the pole the look-at that aims the lens at the anchor has no roll
	// reference left -- FRotationMatrix::MakeFromX of a vertical vector picks an arbitrary one -- so
	// the framing rolls unpredictably between one tick and the next. Enforced here, where every
	// caller arrives.
	static constexpr double MaxOrbitElevationDegrees = 89.0;

	// The shortest lens-to-anchor distance a first orbit carries over as its radius. A staged lens
	// closer than this sits on the anchor, where the orbit has no direction to swing, so the orbit
	// refuses and asks for a named radius instead.
	static constexpr double MinCarriedOrbitRadiusUu = 1.0;

	// SubjectId is truncated to this many characters at bind time. The frame telemetry burns the
	// string into the pixels and a contact-sheet tile line fits about this much; the stamp font is also
	// incomplete and its glyph lookup fails SILENTLY, so a long or lowercase identifier renders
	// with holes rather than erroring.
	static constexpr int32 SubjectIdMaxLength = 23;

	// The tolerance on the distance measurement's band, as a fraction of the requested distance plus a
	// floor in Unreal units. Both halves are needed: a fraction alone collapses to nothing on a
	// short shot, and a fixed floor alone would call a 4000 uu crane out of band for a 2 uu
	// wobble. The measured failure this band exists to catch is a 274 uu shot collapsing to
	// 69.3 uu -- a 75% miss, which any sane tolerance reports. The band is this narrow honestly only
	// because the lens and the subject are read on the same tick (see the framing measurements).
	static constexpr double DistanceBandToleranceFraction = 0.02;
	static constexpr double DistanceBandToleranceFloorUu = 1.0;

	// Half-extent of the box the in-frame test falls back to when the subject has no primitive to
	// take bounds from -- a bare world transform, or a scene component with nothing drawn or colliding
	// beneath it. Roughly a character's torso, so the measurement means the same thing in every case.
	static constexpr double SubjectBoundsFallbackExtentUu = 50.0;

	// The stock-Python entry point to this world subsystem.
	//
	// There is no other one. USubsystemBlueprintLibrary::GetWorldSubsystem is marked
	// BlueprintInternalUseOnly, and PyGenUtil.cpp:1621 excludes every such function from the
	// Python bindings, so unreal.get_engine_subsystem / unreal.get_editor_subsystem are the only
	// module-level accessors the Python plugin exposes and neither reaches a world subsystem.
	// This static UFUNCTION is therefore the reflected route to it.
	UFUNCTION(BlueprintCallable, Category = "PlayCheck", meta = (WorldContext = "WorldContextObject"))
	static UPlayCheckCameraDirectorSubsystem* GetCameraDirector(UObject* WorldContextObject);

	// Spawn a capture-owned camera into this world, draw the viewing player's viewport from it (its view
	// target stays its own), and hold Offset / OffsetRotation rigidly to SubjectComponent's SocketName
	// until a budget expires.
	//
	// SubjectComponent null stages against the world origin. Whichever of Frames / Seconds is
	// reached first ends the shot; at least one must be positive. Values are Unreal units
	// (centimetres) and degrees, with no conversion at any boundary.
	UFUNCTION(BlueprintCallable, Category = "PlayCheck")
	UE_API bool StageCamera(USceneComponent* SubjectComponent, FName SocketName, FVector Offset,
		FRotator OffsetRotation, int32 Frames = 0, float Seconds = 0.0f);

	// Whether StageCamera would stage against SubjectComponent now, given valid numbers and budgets: false,
	// with the reason in OutRefusal, for a subject being destroyed, in another world or belonging to the
	// staged camera itself, or a world with no local player controller. Changes nothing, so a caller staging
	// several players can refuse them all before any shot is staged or stopped.
	UE_API bool CanStageCamera(const USceneComponent* SubjectComponent, FString& OutRefusal) const;

	// Amend the armed shot's rigid-offset follow and its framing. A rigid
	// offset cannot drift by construction, which is the direct fix for the drift a project camera
	// shows during a run cycle.
	//
	// Merges rather than replaces: a field left at its neutral value keeps whatever the
	// shot already had, so amending the framing cannot silently cancel a running orbit. The anchor
	// has no neutral value and is always applied; use TrackSubjectFromRequest to leave it. Dolly and
	// crane are this verb called twice with different offsets -- they need no primitive of their
	// own. Values are Unreal units (centimetres) and degrees, with no conversion at any boundary.
	UFUNCTION(BlueprintCallable, Category = "PlayCheck")
	bool TrackSubject(FVector Offset, FRotator OffsetRotation, EPlayCheckFramingAnchor Anchor,
		FVector AnchorOffset, bool bAnchorOffsetIsWorldSpace, double FramingRadius, int32 Frames = 0,
		float Seconds = 0.0f);

	// The full-fidelity track entry point: amend the armed shot with only the fields whose "set"
	// companion is true, leaving every other field exactly as the shot had it. Prefer this to
	// TrackSubject, which cannot leave a field untouched or re-assert a neutral value. False, with
	// the reason logged, when no shot is armed, a value is out of range or not finite, or (unless an
	// orbit is armed) a FramingRadius would be left with a zero offset to scale -- the shot is kept as
	// it was. Also false when the staged camera
	// has been destroyed, and that one ENDS the shot: it is torn down and the viewport draws the player's
	// own camera again.
	//
	// TrackSubject above is this same call with the companions derived from each field's neutrality,
	// because a positional caller supplies every parameter and has no way to leave one out. The
	// console verb routes through this one because it knows which keys the caller typed.
	UFUNCTION(BlueprintCallable, Category = "PlayCheck")
	UE_API bool TrackSubjectFromRequest(const FPlayCheckCameraTrackRequest& Request);

	// Whether TrackSubjectFromRequest would take Request on the armed shot, whose staged camera is alive: false, with the
	// reason in OutRefusal, for a value that is not finite or out of range, or a FramingRadius left with a zero offset to
	// scale. Changes nothing, so a caller amending several players can refuse them all before any shot is amended.
	UE_API bool CanTrackSubject(const FPlayCheckCameraTrackRequest& Request, FString& OutRefusal) const;

	// Swing the camera around the framing anchor at a FIXED radius, through ArcDegrees in total
	// over the shot. The radius is fixed by construction, which is the shot a project
	// camera with penetration avoidance makes impossible -- that system pulls the lens in when its
	// feelers meet geometry.
	//
	// ArcDegrees is a TOTAL, not a rate, because a total composes with a frame budget and a rate
	// does not. The first orbit on a shot starts at the world bearing the staged lens already has
	// from the anchor; this positional verb names the radius and elevation and aims straight at the
	// anchor, so the lens moves to those on arming unless they match the staged ones. Leave fields
	// unnamed through OrbitSubjectFromRequest to carry the whole staged framing over with no cut.
	// Nothing is ever written back onto the subject or the controller: orbiting the camera must not
	// rotate the subject.
	UFUNCTION(BlueprintCallable, Category = "PlayCheck")
	UE_API bool OrbitSubject(double Radius, double ArcDegrees, double ElevationDegrees, int32 Frames = 0,
		float Seconds = 0.0f);

	// The orbit half of TrackSubjectFromRequest, and for the same reason: an orbit request that sets
	// only a radius keeps the elevation and arc the shot was already orbiting with. On the orbit that
	// first arms a shot, an unnamed radius and elevation are taken from the staged lens alongside the
	// start bearing, and with both unnamed so is the aim, so the lens does not move on arming.
	// OrbitSubject, by contrast, names the radius, elevation and a zero aim offset. False, with the
	// reason logged, when no shot is armed, the staged camera is gone, a named radius is not positive,
	// an elevation (named or carried) is beyond +/-89 degrees, or an unnamed radius has no subject to
	// be measured against.
	UFUNCTION(BlueprintCallable, Category = "PlayCheck")
	bool OrbitSubjectFromRequest(const FPlayCheckCameraOrbitRequest& Request);

	// Whether OrbitSubjectFromRequest would take Request on the armed shot, whose staged camera is alive: false, with the
	// reason in OutRefusal, for a value that is not finite or out of range, or a first orbit whose unnamed radius or
	// elevation the staged lens cannot give. Changes nothing, so a caller amending several players can refuse them all
	// before any shot is amended.
	UE_API bool CanOrbitSubject(const FPlayCheckCameraOrbitRequest& Request, FString& OutRefusal) const;

	// Amend the armed shot's GEOMETRIC lens.
	//
	// A negative value in any of the numeric parameters means "leave this one alone", which is
	// how a caller sets one lens value without disturbing the others and is why a deliberate
	// zero can still be rejected rather than mistaken for absence. bSetProjectionMode is the
	// same idea for the one boolean, and bSetAspectConstraint the same idea again for the aspect
	// constraint: the staged camera starts unconstrained, an explicit aspect constrains to it,
	// and a named constraint is applied AFTER the aspect so one call can name an aspect and still
	// lift the constraint -- the aspect is then only recorded, for a later constrain to use, and
	// does not change the unconstrained frame. FieldOfViewDegrees is the HORIZONTAL field of view
	// whether or not the aspect is constrained, because the staged camera pins its axis to
	// MaintainXFOV. The pair is trailing and defaulted so every six-argument caller --
	// Blueprint, stock editor Python, the camera toolset's SetLens -- keeps binding unchanged.
	//
	// There is NO far clip plane parameter, in either projection mode. The near plane is taken
	// at the engine C++ global through SetNearClipPlaneGlobals; there is no per-camera
	// perspective near property to write.
	UFUNCTION(BlueprintCallable, Category = "PlayCheck")
	UE_API bool SetLens(double FieldOfViewDegrees, double AspectRatio, bool bSetProjectionMode,
		bool bProjectionIsOrthographic, double OrthoWidthUu, double NearClipUu,
		bool bSetAspectConstraint = false, bool bConstrainAspectRatio = false);

	// SetLens, with the reason a near clip was refused in OutRefusal: the near plane is one engine-wide
	// value every player's shot shares through the module's near clip arbiter, so a value different from
	// the one another player's shot holds is refused naming that player and value. SameCallDirectors is
	// every director one call sets this lens on: shots among them that hold the near clip move to the new
	// value together, and only a holder outside them refuses it. Other refusals leave OutRefusal empty and
	// are logged as SetLens logs them.
	UE_API bool SetLensWithReason(double FieldOfViewDegrees, double AspectRatio, bool bSetProjectionMode,
		bool bProjectionIsOrthographic, double OrthoWidthUu, double NearClipUu,
		bool bSetAspectConstraint, bool bConstrainAspectRatio, FString& OutRefusal,
		TConstArrayView<const UPlayCheckCameraDirectorSubsystem*> SameCallDirectors = {});

	// Choose what the armed shot does when its subject stops existing. Set once per
	// shot; the merge never touches it, so a later track / orbit / lens call cannot disturb it.
	//
	// FallbackTransform with no transform supplied is refused by name: a fallback policy with
	// nothing to fall back to would silently degrade to Hold, and a camera that quietly did
	// something other than what it was told is worse than one that refused.
	UFUNCTION(BlueprintCallable, Category = "PlayCheck")
	bool SetSubjectLostPolicy(EPlayCheckSubjectLostPolicy Policy, bool bFallbackTransformSupplied,
		FVector FallbackLocation, FRotator FallbackRotation);

	// End the shot and restore everything it took. False when nothing was staged.
	UFUNCTION(BlueprintCallable, Category = "PlayCheck")
	UE_API bool StopShot();

	// JSON-shaped status text. Facts only, no verdict: the caller judges.
	UFUNCTION(BlueprintCallable, Category = "PlayCheck")
	UE_API FString GetShotStatus() const;

	// The three framing measurements and their rolling per-shot record, as JSON text.
	//
	// Facts only. There is deliberately no pass, score, quality or safety field in here and there
	// never may be: a verdict computed from these numbers would be a guess wearing a boolean's
	// clothes. The drive toolset shipped exactly such a boolean once and measuring two projects
	// refuted the theory behind it, so its describe_view_target now returns six keys of fact and
	// no verdict -- that is the reporting shape this inherits.
	//
	// Same content as the "framing_diagnostics" object inside GetShotStatus, so an agent that has
	// already noticed something looks wrong can pull just this rather than the whole status.
	UFUNCTION(BlueprintCallable, Category = "PlayCheck")
	UE_API FString GetShotDiagnostics() const;

	// Whether a shot is armed right now. Goes false when the shot's budget expires, when StopShot
	// runs, when its subject is lost under the End policy, or when its controller stops viewing its player.
	UFUNCTION(BlueprintPure, Category = "PlayCheck")
	bool IsShotArmed() const { return bShotArmed; }

	// The armed shot's subject and progress, unset when no shot is armed.
	UE_API TOptional<FPlayCheckShotProgress> GetArmedShotProgress() const;

	// Broadcast on the game thread for every shot any director ends, from the one teardown funnel, once the director has
	// handed everything back.
	static UE_API FOnPlayCheckShotEnded& OnShotEnded();

	// The active subject's identity and lens-to-subject distance and bearing, measured now.
	UFUNCTION(BlueprintCallable, Category = "PlayCheck")
	FPlayCheckSubjectTelemetry GetSubjectTelemetry() const;

	// The active subject's identity, and the lens-to-subject distance and bearing measured FRESH
	// against the camera manager's cache view at call time. False, with sentinels written to every
	// out parameter, when nothing is armed, no camera manager is reachable, or the armed shot's subject
	// has gone invalid and Tick has not yet applied the subject-lost policy.
	//
	// Computed on demand rather than handed back from the tick's cached diagnostic deliberately:
	// the capture reads this on the viewport draw that produces a frame's pixels
	// (OnViewportRenderedSampleFrameState), so a fresh read there names the same frame as the lens
	// position the capture reads beside it. Returning the tick's cached value would pair a current
	// lens location with a one-tick-old distance.
	bool GetActiveSubjectTelemetry(FString& OutSubjectId, double& OutSubjectDistanceUu,
		double& OutSubjectBearingDegrees) const;

	// One-shot resolve query at a moment the caller picks. Iterates this world's actors
	// ONCE, matches on class and on a case-insensitive substring of the actor's name, and
	// registers NOTHING -- no spawn watch, no polling loop, no persistent hook.
	UFUNCTION(BlueprintCallable, Category = "PlayCheck")
	UE_API USceneComponent* ResolveSubjectComponent(TSubclassOf<AActor> ActorClass, const FString& NameFilter,
		FName SocketName);

	// The component of one known actor a shot frames: the scene component carrying SocketName, else the actor's
	// root (with a warning when a socket was named and none carries it). Null when the actor has no scene root.
	// ResolveSubjectComponent's per-actor rule, shared by the subject-player path that already knows the actor.
	UE_API USceneComponent* ResolveSubjectComponentOnActor(AActor& Actor, FName SocketName) const;

	// The camera the armed shot spawned, or null with no shot staged.
	ACameraActor* GetStagedCamera() const { return StagedCamera.Get(); }

	// The subject's own extent -- the box the in-frame test projects and the stable-bounds anchor falls
	// back to -- and what it was taken from: "rendered", "colliding", or "none" with an invalid box.
	//
	// The walk covers the subject component's attachment subtree. Its owners are the subject's actor
	// and every actor a UChildActorComponent in that tree spawned, which is how a character is composed
	// from parts (Lyra's character parts are child actors under the pawn's mesh). It skips the whole
	// subtree under a camera or a spring arm (they move with the lens), any other attached actor (a
	// carried weapon), particle and Niagara systems (loose, often fixed bounds), editor-only and
	// unregistered primitives. "rendered" counts only primitives the renderer draws: visible in game, in
	// a shown actor, with a scene proxy, and not a shape component (a collision volume). "colliding"
	// is the fallback when there are none. Static and public so a test can hold it to those rules.
	static FBox ComputeSubjectBounds(const USceneComponent& SubjectComponent, const TCHAR*& OutBoundsSource);

	// What moving a view from PriorViewTarget to NewViewTarget does to the primitives PriorViewTarget and every actor it
	// owns, at any depth, carry (a carried weapon is owned by its pawn). The engine tests each primitive's owner chain
	// against the view target, so NewViewTarget and what it owns keep their visibility and are left out, and a
	// NewViewTarget that owns PriorViewTarget changes nothing. Only registered primitives visible in game, in shown actors,
	// and not editor-only count; a hidden actor's own actors are still walked. Visibility owners a game adds to a
	// primitive are not followed. Static and public so a test can hold it to those rules.
	static UE_API FPlayCheckViewTargetPrimitives CollectViewTargetPrimitives(const AActor& PriorViewTarget, const AActor& NewViewTarget);

	// CollectViewTargetPrimitives from the player's view target to the staged camera the last StageCamera filmed it with.
	const FPlayCheckViewTargetPrimitives& GetPriorViewTargetPrimitives() const { return PriorViewTargetPrimitives; }

	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

protected:
	//~FTickableGameObject interface
	virtual ETickableTickType GetTickableTickType() const override;
	// Ticks through a pause too, so LastTickEngineFrame marks every world tick; the shot itself holds while the world is
	// paused.
	virtual bool IsTickableWhenPaused() const override { return true; }
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override
	{
		RETURN_QUICK_DECLARE_CYCLE_STAT(UPlayCheckCameraDirectorSubsystem, STATGROUP_Tickables);
	}
	//~End of FTickableGameObject interface

	//~UWorldSubsystem interface
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;
	//~End of UWorldSubsystem interface

private:
	// Force, on the STOCK component ACameraActor already owns, everything the engine would
	// otherwise override or reshape. No UCameraComponent subclass exists: the near plane is taken
	// at the engine global, which was the only job a subclass had, and the far plane is out of
	// scope entirely.
	void ConfigureStagedCameraComponent(UCameraComponent& CameraComponent);

	// The ONE teardown funnel. StopShot() and Deinitialize() both route through it, including the
	// third recorded baseline (the process-wide engine near-clipping-plane global). Do not let a
	// second restore path grow beside it.
	//
	// Gameplay destroys and respawns pawns and controllers under a shot as a matter of course, and on
	// the Deinitialize and world-replacement paths everything belongs to a world being torn down, so
	// nothing here asserts that the controller or the staged camera still resolves.
	void RestoreRecordedBaselines(const TCHAR* const Reason);

	// The armed shot's subject and progress as they stand now.
	FPlayCheckShotProgress MakeShotProgress() const;

	// Whether this engine frame's camera update for the view the shot holds is still to come; see
	// FPlayCheckShotEnd::bEndedBeforeCameraUpdate. Read while the shot still holds its controller.
	bool IsCameraUpdateStillToCome() const;

	// Recompute the staged camera's world transform from scratch and write it. Never parented:
	// a recomputed transform is uniform across every tracking mode, is identical for a bare world
	// transform, and needs nothing un-parented when the subject dies.
	void UpdateStagedCameraTransform();

	// The ONE arming funnel. Every verb routes through it, and it merges field by field, each only
	// when the incoming state's "was this named" companion for it is set. An unnamed incoming field
	// must not overwrite an armed one, or arming a lens change would silently cancel a running
	// orbit. The first arm takes the incoming state whole; after that the only runtime field it writes
	// is bLensApplicationLogged, cleared when a lens field is taken so the change is logged once.
	void MergeShotState(const FPlayCheckShotState& IncomingState);

	// The subject's world pose with its SCALE DROPPED. A skeletal socket can carry a scale, and
	// composing against it would scale a centimetre offset.
	FTransform ResolveSubjectPose() const;

	// Resolve this tick's framing anchor in world space, from the shot's anchor mode and the
	// composed anchor offset.
	FVector ResolveFramingAnchor(const FTransform& SubjectPose) const;

	// True while the orbit group holds a real request. An orbit always carries a radius, so the
	// radius is what makes the group real; the arc may legitimately be zero (an aim-only gimbal).
	bool IsOrbitArmed() const;

	// Push the shot's geometric lens onto the STOCK component the staged ACameraActor owns, and
	// take the near clip plane at the engine global when the request changes. Called every tick,
	// but logs exactly once per lens change, because a per-frame line floods the log an agent
	// has to read.
	void ApplyLensToStagedCamera();

	// Integrate the orbit arc on the WORLD clock. Never the wall clock: a wall-clock-integrated
	// rotation turned a requested 60-degree arc into 203 degrees under a fixed-timestep capture
	// and left the camera facing against the travel direction.
	void AdvanceOrbitArc(const double WorldDeltaSeconds);

	// Poll the subject's identity, not only its validity, and RECORD any change. Cheap equality
	// and existence tests; no engine API and nothing is failed on the result.
	void RecordSubjectIdentityDrift();

	// Compute and record all three framing measurements for this tick. Called at the end of this
	// world's actor tick, after the camera update has consumed the transform and lens this tick wrote,
	// so the lens and the subject it is measured against describe the same tick. Returns nothing and
	// decides nothing: every outcome is data.
	void RecordFramingDiagnostics();

	// FWorldDelegates::OnWorldPostActorTick, for every world; acts only for this one with a shot armed.
	void OnWorldPostActorTick(UWorld* TickedWorld, ELevelTick TickType, float DeltaSeconds);

	// This tick's framing anchor in world space, and whether it was resolvable at all. The one
	// place the diagnostics and GetActiveSubjectTelemetry agree on what "the subject" means.
	bool TryResolveAnchorLocation(FVector& OutAnchorLocation) const;

	// The lens position, rotation and field of view the staged view draws, taken from ONE view read
	// so the three cannot disagree by having sampled different frames. False when nothing is staged.
	bool TryReadReportedLens(FVector& OutLensLocation, FRotator& OutLensRotation,
		double& OutFieldOfViewDegrees) const;

	// The distance this shot asked the lens to hold, in Unreal units: the orbit radius when an
	// orbit is armed, else the framing radius, else the rigid offset's own length. Zero means the
	// shot never named a distance, and the band check then records the distance as in band.
	double ResolveRequestedDistanceUu() const;

	// Apply the shot's subject-loss policy. Returns false when the shot has ended and the
	// caller must stop touching it this tick.
	bool HandleSubjectLost();

	// For a verb reached from OUTSIDE Tick (a console command, a script, a toolset call). Tick is what
	// notices a destroyed staged camera, so between the actor's destruction -- a level unload, a
	// game-side destroy-all, an editor delete during PIE -- and the next tick, bShotArmed is still true
	// while the actor is gone. Ends the shot and returns true in that window, naming the verb, so the
	// verb refuses instead of reaching the check() on the camera behind it.
	bool EndShotIfStagedCameraDestroyed(const TCHAR* const VerbName, const TCHAR* const RefusedAction);

	bool bShotArmed = false;
	FPlayCheckCameraSubject Subject;
	FPlayCheckShotState Shot;

	// The shot as it stood at teardown. Without this, the one number the orbit primitive exists
	// to produce -- the arc actually travelled when the shot TERMINATED -- is readable while armed
	// for a single frame at most, between its last drawn tick and the tick that retires it.
	FPlayCheckShotState LastCompletedShot;
	// How the last shot ended; unset until one has.
	TOptional<FPlayCheckShotEnd> LastShotEnd;

	// The engine frame this director last ticked in, which it does in every world tick, paused or not: an end outside the
	// world's tick in that engine frame came after its camera update.
	uint64 LastTickEngineFrame = MAX_uint64;

	// Ownership bookkeeping for teardown. Every one of these is READ AND RECORDED at acquire
	// time; none is restored to a hardcoded default.
	TWeakObjectPtr<AActor> PriorViewTarget;
	// What the staged camera changes about PriorViewTarget's own primitives, taken when StageCamera recorded it.
	FPlayCheckViewTargetPrimitives PriorViewTargetPrimitives;
	// True while FPlayCheckStagedView draws OwningController's viewport from StagedCamera.
	bool bViewStaged = false;
	// Whether OwningController had a local player when staged; one that loses it ends the shot. A bare controller (an
	// automation test's) never had one.
	bool bStagedForLocalPlayer = false;
	// The world partition this director is registered with as a streaming source while a view is staged.
	TWeakObjectPtr<UWorldPartitionSubsystem> StreamingSourceSubsystem;
	TWeakObjectPtr<ACameraActor> StagedCamera;
	TWeakObjectPtr<APlayerController> OwningController;

	// True while this shot holds the PROCESS-WIDE engine near-clipping-plane global through the module's
	// near clip arbiter, which records the baseline once for every player's shot and restores it when the
	// last one releases. The global moves the near plane for everything the renderer draws, in every
	// client, not only the staged camera; that is the accepted tradeoff, and the arbiter makes it safe.
	bool bHoldsNearClip = false;

	FDelegateHandle WorldPostActorTickHandle;

	// GFrameCounter of the last director Tick that wrote the staged transform. The post-actor-tick
	// measurement runs only on that same frame, so a shot armed after TickObjects -- whose camera
	// cache still shows the project's camera -- is not measured until the director has written it.
	uint64 LastDirectorTickFrame = MAX_uint64;

	// GFrameCounter of the last post-actor-tick measurement, compared with LastDirectorTickFrame on the
	// next director tick to count a tick the measurement never ran on.
	uint64 LastMeasuredFrame = MAX_uint64;
};

#undef UE_API
