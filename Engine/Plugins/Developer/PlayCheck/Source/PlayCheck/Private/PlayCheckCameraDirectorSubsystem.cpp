// Copyright Epic Games, Inc. All Rights Reserved.

#include "PlayCheckCameraDirectorSubsystem.h"
#include "PlayCheckSceneSnapshot.h"

#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Camera/CameraTypes.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/ChildActorComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Components/SceneComponent.h"
#include "Components/ShapeComponent.h"
#include "ConvexVolume.h"
#include "CoreGlobals.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/SpringArmComponent.h"
#include "PlayCheckModule.h"
#include "PlayCheckNearClipArbiter.h"
#include "PlayCheckPlayers.h"
#include "Math/RotationMatrix.h"
#include "RenderCore.h"
#include "SceneView.h"
#include "Slate/SceneViewport.h"
#include "UnrealClient.h"

// UFXSystemComponent (the base of Cascade and Niagara components) moved out of the Cascade header into
// its own in UE6, when Cascade became a plugin.
#include "Misc/EngineVersionComparison.h"
#if UE_VERSION_NEWER_THAN_OR_EQUAL(6, 0, 0)
#include "FXSystemComponent.h"
#else
#include "Particles/ParticleSystemComponent.h"
#endif

const TCHAR* const UPlayCheckCameraDirectorSubsystem::StagedCameraNamePrefix =
	TEXT("PlayCheckStagedCamera");

// World seconds are summed one delta at a time, so a budget of exactly N ticks' worth lands a hair short
// of its total; the same tolerance the drive loop allows its seconds budgets.
static constexpr double ShotSecondsTolerance = 1e-4;

UPlayCheckCameraDirectorSubsystem* UPlayCheckCameraDirectorSubsystem::GetCameraDirector(
	UObject* WorldContextObject)
{
	check(GEngine);
	UWorld* const ContextWorld =
		GEngine->GetWorldFromContextObject(WorldContextObject, EGetWorldErrorMode::LogAndReturnNull);
	// A script's None or world-less object lands here, so it is an error for the caller, not an ensure.
	if (ContextWorld == nullptr)
	{
		UE_LOGF(LogPlayCheck, Error,
			"GetCameraDirector: the context object '%ls' resolved to no world -- pass the play world or an actor in it",
			*GetNameSafe(WorldContextObject));
		return nullptr;
	}

	// Null for an editor or preview world by construction -- DoesSupportWorldType refuses to
	// create the subsystem there at all, which is the point.
	return ContextWorld->GetSubsystem<UPlayCheckCameraDirectorSubsystem>();
}

bool UPlayCheckCameraDirectorSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	// Play worlds only. Rejecting EWorldType::Editor is the mitigation for the -ExecCmds trap: a
	// deferred command issued before play begins is handed the engine's global world pointer,
	// which in an editor process with no play world is the EDITOR world (UnrealEngine.cpp:2793,
	// versus the with-a-local-player branch at :2788 that hands you the play world). Spawning
	// there would dirty the editor level, which the staged camera must never do.
	return WorldType == EWorldType::PIE || WorldType == EWorldType::Game;
}

ETickableTickType UPlayCheckCameraDirectorSubsystem::GetTickableTickType() const
{
	// Never for the class default object; otherwise the base's answer, which is Never until
	// Initialize() has run and Conditional afterwards (WorldSubsystem.cpp:68-78).
	return IsTemplate() ? ETickableTickType::Never : Super::GetTickableTickType();
}

void UPlayCheckCameraDirectorSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	WorldPostActorTickHandle = FWorldDelegates::OnWorldPostActorTick.AddUObject(
		this, &UPlayCheckCameraDirectorSubsystem::OnWorldPostActorTick);
}

void UPlayCheckCameraDirectorSubsystem::Deinitialize()
{
	FWorldDelegates::OnWorldPostActorTick.Remove(WorldPostActorTickHandle);
	WorldPostActorTickHandle.Reset();

	// The owning world is being cleaned up underneath this call. Its actors are not collected yet, so
	// the controller and prior view target usually still resolve and are handed back as on StopShot,
	// but either may be gone and must not be asserted on.
	RestoreRecordedBaselines(TEXT("world deinitialized"), /*bOwningWorldStillLive=*/false);
	Super::Deinitialize();
}

void UPlayCheckCameraDirectorSubsystem::OnWorldPostActorTick(UWorld* TickedWorld, ELevelTick TickType,
	float DeltaSeconds)
{
	// Broadcast for every world. Only this world's armed shot is measured, and only on a frame the
	// director's own Tick wrote its transform: a shot armed later in the world tick is measured from
	// the next frame, and Tick has already ended a shot whose budget was spent this frame.
	if (TickedWorld != GetWorld() || !bShotArmed || Shot.ArmedWorld.Get() != TickedWorld
		|| LastDirectorTickFrame != GFrameCounter)
	{
		return;
	}
	RecordFramingDiagnostics();
	LastMeasuredFrame = GFrameCounter;
}

void UPlayCheckCameraDirectorSubsystem::ConfigureStagedCameraComponent(UCameraComponent& CameraComponent)
{
	// The engine's transform pass-through at CameraComponent.cpp:457-461 is the ELSE of
	// bUseAdditiveOffset -- not of bUsePawnControlRotation, which GetCameraView never reads. The
	// flag is protected (CameraComponent.h:221), so it cannot be assigned from here; the public
	// ClearAdditiveOffset() sets it false and zeroes both offsets (CameraComponent.cpp:554-558),
	// and is the only route to it from outside the class.
	CameraComponent.ClearAdditiveOffset();

	// Already the engine default (CameraComponent.cpp:94) and never read by GetCameraView. Set
	// for self-documentation only; nothing asserts on it.
	CameraComponent.bUsePawnControlRotation = false;

	// The engine constructor defaults this TRUE (CameraComponent.cpp:96), and in an XR-enabled
	// process it is a third writer of the camera transform. A staged capture is deterministic or
	// it is not a measurement.
	CameraComponent.bLockToHmd = false;

	// Both default true (CameraComponent.cpp:83, :85) and are acted on at :482-484, recomputing
	// the orthographic clip planes from the owner's position and discarding whatever was
	// assigned. Orthographic projection is in scope and its near plane needs both off, so
	// force them here and the component is correct from the moment it is staged.
	CameraComponent.SetAutoCalculateOrthoPlanes(false);
	CameraComponent.SetUpdateOrthoPlanes(false);

	// GetCameraView ends by applying the component's overscan settings to the view
	// (CameraComponent.cpp:479-480), which reshapes the effective frustum and would change the
	// in-frame diagnostic. Verified neutral by default
	// (Overscan = 0.0f at CameraComponent.cpp:91; AsymmetricOverscan inline-zero at
	// CameraComponent.h:146), so assert and log rather than assign -- that catches a future
	// engine default change instead of masking it.
	const float OverscanRead = CameraComponent.Overscan;
	const FVector4f AsymmetricOverscanRead = CameraComponent.AsymmetricOverscan;
	const bool bAsymmetricOverscanNeutral =
		FMath::IsNearlyZero(AsymmetricOverscanRead.X) && FMath::IsNearlyZero(AsymmetricOverscanRead.Y) &&
		FMath::IsNearlyZero(AsymmetricOverscanRead.Z) && FMath::IsNearlyZero(AsymmetricOverscanRead.W);
	ensureMsgf(FMath::IsNearlyZero(OverscanRead),
		TEXT("ConfigureStagedCameraComponent: a freshly spawned camera component reported Overscan=%f, not 0 -- the engine default changed and the staged frustum is no longer the one the diagnostics assume"),
		OverscanRead);
	ensureMsgf(bAsymmetricOverscanNeutral,
		TEXT("ConfigureStagedCameraComponent: a freshly spawned camera component reported AsymmetricOverscan=%s, not zero -- the engine default changed and the staged frustum is reshaped"),
		*AsymmetricOverscanRead.ToString());

	// ACameraActor's constructor turns the aspect constraint ON at 16:9 (CameraActor.cpp:26-27), and
	// the engine then letterboxes whatever viewport the camera is given to that ratio. On the
	// near-square PIE viewport the capture films in, that cost 248 rows at the top and 247 at the
	// bottom of every 1282x1216 frame -- 40.7% of it black, carried into every dense and overview
	// tile (measured on mp456/20260924-121146). A staged camera therefore fills the viewport it
	// gets. A caller who wants the framing identical across window sizes asks for it: camera.lens
	// aspect=<ratio> constrains to that ratio, camera.lens constrain_aspect=1 at the one in force.
	// Read first so the log names what was cleared; written through the component's own setter
	// (the engine spells it SetConstraintAspectRatio), as ApplyLensToStagedCamera does.
	const bool bClassDefaultConstrainAspectRatio = CameraComponent.bConstrainAspectRatio;
	const float ClassDefaultAspectRatio = CameraComponent.AspectRatio;
	CameraComponent.SetConstraintAspectRatio(false);

	// Clearing the constraint also changes what FieldOfView MEANS. Constrained, the engine builds
	// the projection from it as a horizontal angle at AspectRatio (CameraStackTypes.cpp:263-272).
	// Unconstrained, it resolves the axis from the view's own override or, failing that, from
	// ULocalPlayer::AspectRatioAxisConstraint (:283-284) -- which BaseEngine.ini sets to
	// MaintainYFOV. Under that, fov=90 becomes the vertical angle a 90-degree lens has at 16:9
	// (:326-333), about 65 degrees across a 1381x1216 frame, while the burn-in, the manifest's
	// camera_fov_deg and camera.status all still read 90, and the framing then depends on the
	// project's config and the window's shape. The component forwards its own axis only under
	// bOverrideAspectRatioAxisConstraint (CameraComponent.cpp:490-493), a flag with no setter, so
	// it is assigned. Pinned to MaintainXFOV, fov= stays the horizontal field of view on every
	// project and every window; the window's height decides only how much shows above and below.
	const bool bClassDefaultOverrideAspectRatioAxisConstraint = CameraComponent.bOverrideAspectRatioAxisConstraint;
	CameraComponent.bOverrideAspectRatioAxisConstraint = true;
	CameraComponent.SetAspectRatioAxisConstraint(EAspectRatioAxisConstraint::AspectRatio_MaintainXFOV);
	UE_LOGF(LogPlayCheck, Log,
		"UPlayCheckCameraDirectorSubsystem: staged camera component '%ls' starts unconstrained -- cleared the class default constrain_aspect=%d at aspect=%.6f, so the camera fills the viewport, and pinned the field-of-view axis to MaintainXFOV (override_axis_constraint was %d, now 1) so fov= stays horizontal whatever the project's local-player axis; camera.lens aspect=<ratio> or camera.lens constrain_aspect=1 constrains the shot again",
		*CameraComponent.GetName(), bClassDefaultConstrainAspectRatio ? 1 : 0, ClassDefaultAspectRatio,
		bClassDefaultOverrideAspectRatioAxisConstraint ? 1 : 0);

	// No near clipping plane is written here, or anywhere on the component. UCameraComponent has no
	// perspective near-clip property, GetCameraView never writes
	// FMinimalViewInfo::PerspectiveNearClipPlane, it stays at its -1.0f "unset" sentinel, and
	// GetFinalPerspectiveNearClipPlane() (CameraTypes.h:216-219) then resolves it to the engine
	// global. The lens writes that global through the typed RenderCore setter and restores it
	// through RestoreRecordedBaselines. There is no far plane at all.

	UE_LOGF(LogPlayCheck, Log,
		"UPlayCheckCameraDirectorSubsystem: configured staged camera component '%ls' -- additive offset cleared, lock_to_hmd=0, pawn_control_rotation=0, auto_calculate_ortho_planes=0, update_ortho_planes=0, overscan=%f asymmetric_overscan=%ls (read, not assigned)",
		*CameraComponent.GetName(), OverscanRead, *AsymmetricOverscanRead.ToString());
}

USceneComponent* UPlayCheckCameraDirectorSubsystem::ResolveSubjectComponentOnActor(AActor& Actor, FName SocketName) const
{
	USceneComponent* const ActorRoot = Actor.GetRootComponent();
	if (ActorRoot == nullptr)
	{
		// Not a guard: an actor with no scene root has no transform to aim at, so it is not
		// a candidate at all.
		return nullptr;
	}

	if (SocketName != NAME_None)
	{
		TArray<USceneComponent*> SceneComponents;
		Actor.GetComponents<USceneComponent>(SceneComponents);
		for (USceneComponent* const SceneComponent : SceneComponents)
		{
			if (SceneComponent->DoesSocketExist(SocketName))
			{
				UE_LOGF(LogPlayCheck, Log,
					"UPlayCheckCameraDirectorSubsystem: resolved subject actor '%ls' component '%ls' carrying socket '%ls'",
					*Actor.GetName(), *SceneComponent->GetName(), *SocketName.ToString());
				return SceneComponent;
			}
		}

		// The engine's fallback is SILENT -- GetSocketTransform returns the component's own
		// world transform for a name it does not know -- and a perfectly-framed wrong subject
		// is indistinguishable from success.
		UE_LOGF(LogPlayCheck, Warning,
			"UPlayCheckCameraDirectorSubsystem: actor '%ls' matched but carries no socket or bone named '%ls' on any of its %d scene components -- falling back to its root component '%ls', which is what the engine would have silently done anyway",
			*Actor.GetName(), *SocketName.ToString(), SceneComponents.Num(), *ActorRoot->GetName());
	}
	return ActorRoot;
}

USceneComponent* UPlayCheckCameraDirectorSubsystem::ResolveSubjectComponent(
	TSubclassOf<AActor> ActorClass, const FString& NameFilter, FName SocketName)
{
	UWorld* const World = GetWorld();
	check(World);

	UClass* const SearchClass = ActorClass != nullptr ? ActorClass.Get() : AActor::StaticClass();

	int32 CandidatesConsidered = 0;
	for (TActorIterator<AActor> ActorIterator(World, SearchClass); ActorIterator; ++ActorIterator)
	{
		AActor* const Candidate = *ActorIterator;
		if (Candidate == StagedCamera.Get())
		{
			// The shot's own camera: aimed at itself it chases its own offset, and a restage onto it
			// binds the camera the restage destroys.
			continue;
		}
		++CandidatesConsidered;

		if (!NameFilter.IsEmpty() && !Candidate->GetName().Contains(NameFilter, ESearchCase::IgnoreCase))
		{
			continue;
		}

		USceneComponent* const SubjectComponent = ResolveSubjectComponentOnActor(*Candidate, SocketName);
		if (SubjectComponent == nullptr)
		{
			continue;
		}
		UE_LOGF(LogPlayCheck, Log,
			"UPlayCheckCameraDirectorSubsystem: resolved subject actor '%ls' component '%ls' after considering %d actors of class '%ls' (filter='%ls')",
			*Candidate->GetName(), *SubjectComponent->GetName(), CandidatesConsidered,
			*SearchClass->GetName(), *NameFilter);
		return SubjectComponent;
	}

	UE_LOGF(LogPlayCheck, Error,
		"UPlayCheckCameraDirectorSubsystem: no actor of class '%ls' matched filter '%ls' -- %d considered in world '%ls'",
		*SearchClass->GetName(), *NameFilter, CandidatesConsidered, *World->GetName());
	return nullptr;
}

bool UPlayCheckCameraDirectorSubsystem::CanStageCamera(const USceneComponent* const SubjectComponent, FString& OutRefusal) const
{
	const UWorld* const World = GetWorld();
	check(World);

	// A subject already destroyed would resolve null on the first transform update, where the subject
	// is asserted; one from another world (another PIE client, the editor world) would be followed from
	// a world the camera is not in.
	if (SubjectComponent != nullptr && !IsValid(SubjectComponent))
	{
		OutRefusal = FString::Printf(TEXT("subject '%s' is being destroyed"), *SubjectComponent->GetPathName());
		return false;
	}
	if (SubjectComponent != nullptr && SubjectComponent->GetWorld() != World)
	{
		OutRefusal = FString::Printf(TEXT("subject '%s' is in world '%s', not '%s' where the shot is staged"),
			*SubjectComponent->GetPathName(), *GetNameSafe(SubjectComponent->GetWorld()), *World->GetName());
		return false;
	}

	// The restage destroys that camera and would leave the subject bound to it dead.
	if (SubjectComponent != nullptr && StagedCamera.IsValid() && SubjectComponent->GetOwner() == StagedCamera.Get())
	{
		OutRefusal = FString::Printf(TEXT("subject '%s' belongs to PlayCheck's own staged camera '%s', which cannot film itself"),
			*SubjectComponent->GetPathName(), *StagedCamera->GetName());
		return false;
	}

	// Not an invariant. A play world this subsystem lives in can legitimately have no controller yet -- a
	// `-ExecCmds=camera.stage` issued before the local player spawns, a mid-travel world, or a PIE
	// DEDICATED-SERVER world, whose WorldType is also PIE -- and a check() there turned a reachable timing
	// error into a lost editor session.
	if (UE::PlayCheckScene::FindViewingPlayerController(*World) == nullptr)
	{
		OutRefusal = FString::Printf(
			TEXT("world '%s' has no local player controller, so there is no view target to take; stage the shot once play has a local player (a dedicated server world never does)"),
			*World->GetName());
		return false;
	}
	return true;
}

bool UPlayCheckCameraDirectorSubsystem::StageCamera(USceneComponent* SubjectComponent, FName SocketName,
	FVector Offset, FRotator OffsetRotation, int32 Frames, float Seconds)
{
	UWorld* const World = GetWorld();
	check(World);
	ensureMsgf(World->WorldType == EWorldType::PIE || World->WorldType == EWorldType::Game,
		TEXT("StageCamera: the director is live in world type %d, which DoesSupportWorldType should have refused"),
		static_cast<int32>(World->WorldType));

	// Reject non-finite numbers explicitly. A not-a-number compares false against every bound, so
	// a NaN seconds value would pass both a lower bound and a ceiling and then never satisfy its
	// own expiry -- the shot would run until the session ended.
	if (!FMath::IsFinite(Seconds) || Offset.ContainsNaN() || OffsetRotation.ContainsNaN())
	{
		UE_LOGF(LogPlayCheck, Error,
			"StageCamera: rejected -- a non-finite value (offset=%ls rotation=%ls seconds=%f)",
			*Offset.ToString(), *OffsetRotation.ToString(), Seconds);
		return false;
	}

	const int32 ClampedFrames = FMath::Clamp(Frames, 0, MaxShotFrames);
	const double ClampedSeconds = FMath::Clamp(static_cast<double>(Seconds), 0.0, MaxShotSeconds);
	if (ClampedFrames <= 0 && ClampedSeconds <= 0.0)
	{
		UE_LOGF(LogPlayCheck, Error,
			"StageCamera: rejected -- a shot needs a frame budget or a seconds budget and both were zero (frames=%d seconds=%f)",
			Frames, Seconds);
		return false;
	}
	if (ClampedFrames != Frames || !FMath::IsNearlyEqual(ClampedSeconds, static_cast<double>(Seconds)))
	{
		UE_LOGF(LogPlayCheck, Warning,
			"StageCamera: budgets clamped -- frames %d -> %d (max %d), seconds %f -> %f (max %f)",
			Frames, ClampedFrames, MaxShotFrames, Seconds, ClampedSeconds, MaxShotSeconds);
	}

	// Every player's world has its own director, and a shot stages in this one only: the other clients
	// keep their own cameras unless a call names them too. Said once per stage, so a log reader sees which.
	check(GEngine);
	int32 PlayableWorldContextCount = 0;
	for (const FWorldContext& WorldContext : GEngine->GetWorldContexts())
	{
		if (WorldContext.WorldType == EWorldType::PIE || WorldContext.WorldType == EWorldType::Game)
		{
			++PlayableWorldContextCount;
		}
	}
	if (PlayableWorldContextCount > 1)
	{
		UE_LOGF(LogPlayCheck, Log,
			"StageCamera: %d playable world contexts are live -- staging into '%ls' only; the other clients keep their own cameras",
			PlayableWorldContextCount, *World->GetName());
	}

	// Before anything is spawned or torn down, so a refusal leaves a running shot running and cannot leak
	// the spawned actor.
	FString Refusal;
	if (!CanStageCamera(SubjectComponent, Refusal))
	{
		UE_LOGF(LogPlayCheck, Error, "StageCamera: rejected -- %ls", *Refusal);
		return false;
	}
	APlayerController* const PlayerController = UE::PlayCheckScene::FindViewingPlayerController(*World);
	check(PlayerController);

	// A second stage ends the first through the one teardown funnel, rather than growing a second
	// staged camera that teardown would not know about.
	if (bShotArmed || bViewTargetTaken)
	{
		UE_LOGF(LogPlayCheck, Log,
			"StageCamera: a shot was already armed -- ending it before staging the new one");
		RestoreRecordedBaselines(TEXT("restaged"));
	}

	// Named against the level it spawns into, which is where SpawnActor looks for a clash, and allowed
	// to be renamed there if one remains (a destroyed camera not yet collected still holds its name).
	check(World->PersistentLevel);
	FActorSpawnParameters SpawnParameters;
	SpawnParameters.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	SpawnParameters.OverrideLevel = World->PersistentLevel;
	SpawnParameters.Name = MakeUniqueObjectName(World->PersistentLevel, ACameraActor::StaticClass(), FName(StagedCameraNamePrefix));
	SpawnParameters.NameMode = FActorSpawnParameters::ESpawnActorNameMode::Requested;
	ACameraActor* const SpawnedCamera =
		World->SpawnActor<ACameraActor>(ACameraActor::StaticClass(), FTransform::Identity, SpawnParameters);
	// UCheatManager::Summon (CheatManager.cpp:459) is the engine's own proof that UWorld::SpawnActor
	// works mid-play; the editor-scripting refusal is a policy guard on editor verbs, not an
	// engine limit, and this module never touches those verbs. So a null here is a real failure.
	check(SpawnedCamera);
#if WITH_EDITOR
	SpawnedCamera->SetActorLabel(SpawnedCamera->GetName());
#endif

	// The class default object always creates one, so a null here means the spawn itself failed.
	UCameraComponent* const StagedCameraComponent = SpawnedCamera->GetCameraComponent();
	check(StagedCameraComponent);
	ConfigureStagedCameraComponent(*StagedCameraComponent);

	bPriorAutoManageActiveCameraTarget = PlayerController->bAutoManageActiveCameraTarget;
	AActor* const ViewTargetBeforeShot = PlayerController->GetViewTarget();
	PriorViewTarget = ViewTargetBeforeShot;

	// The view target is the actor the renderer tests every owner-only primitive against, so a staged camera hides the old
	// one's and draws its first-person ones without the first-person lens. Said once per stage, by name.
	PriorViewTargetPrimitives = CollectViewTargetPrimitives(*ViewTargetBeforeShot, *SpawnedCamera);
	if (PriorViewTargetPrimitives.LosesFirstPersonView())
	{
		UE_LOGF(LogPlayCheck, Warning,
			"StageCamera: the staged camera takes the view from '%ls', so this shot is not its first-person view: %ls. Film the player's own camera, without StageCamera, for the first-person view",
			*ViewTargetBeforeShot->GetName(), *PriorViewTargetPrimitives.Describe());
	}

	// Order matters and is proven. The flag goes false FIRST, or a respawn steals the camera back
	// through one of the seven AutoManageActiveCameraTarget call sites (PlayerController.cpp:865,
	// 923, 3612, 3616, 4986, 5828, 5838, 5842) between the two writes.
	PlayerController->bAutoManageActiveCameraTarget = false;
	// A server-side possess or unpossess (a death, a respawn) reaches a Play-As-Client player through
	// ClientSetViewTarget, which ignores the flag above and honours only this one
	// (PlayerController.cpp ClientSetViewTarget_Implementation).
	check(PlayerController->PlayerCameraManager);
	bPriorClientSimulatingViewTarget = PlayerController->PlayerCameraManager->bClientSimulatingViewTarget;
	PlayerController->PlayerCameraManager->bClientSimulatingViewTarget = true;
	// Plain SetViewTarget, never the blending variant: that one assigns BlendParams
	// unconditionally (PlayerCameraManager.cpp:200, even on its no-op path), and :362 and
	// :898-899 then read that member to decide whether to update the view target at all. This
	// call never touches the transition params.
	PlayerController->SetViewTarget(SpawnedCamera);

	OwningController = PlayerController;
	StagedCamera = SpawnedCamera;
	bViewTargetTaken = true;

	Subject = FPlayCheckCameraSubject();
	Subject.SocketName = SocketName;
	if (SubjectComponent != nullptr)
	{
		Subject.Component = SubjectComponent;

		// Short and uppercase, truncated at BIND time and the truncation logged. The frame
		// telemetry burns this into the pixels, a contact-sheet tile line fits about SubjectIdMaxLength
		// characters, and the stamp font's glyph lookup fails silently rather than erroring, so
		// a long identifier renders with holes and a lowercase one renders with gaps.
		const FString FullSubjectId = SubjectComponent->GetName().ToUpper();
		Subject.SubjectId = FullSubjectId.Left(SubjectIdMaxLength);
		if (FullSubjectId.Len() > SubjectIdMaxLength)
		{
			UE_LOGF(LogPlayCheck, Warning,
				"StageCamera: subject id '%ls' is %d characters and was truncated to '%ls' (%d), because the burned-in tile line fits no more and the stamp font fails silently on what it cannot draw",
				*FullSubjectId, FullSubjectId.Len(), *Subject.SubjectId, SubjectIdMaxLength);
		}
		if (SocketName != NAME_None && !SubjectComponent->DoesSocketExist(SocketName))
		{
			UE_LOGF(LogPlayCheck, Warning,
				"StageCamera: socket '%ls' does not exist on component '%ls' -- the shot will hold its offset to the component's own transform instead, which the engine would do silently",
				*SocketName.ToString(), *SubjectComponent->GetPathName());
		}
	}
	else
	{
		Subject.bUseWorldTransform = true;
		Subject.WorldTransform = FTransform::Identity;
		Subject.SubjectId = TEXT("WORLDORIGIN");
	}

	Shot = FPlayCheckShotState();

	FPlayCheckShotState IncomingState;
	IncomingState.RigidOffset = Offset;
	IncomingState.bRigidOffsetSet = true;
	IncomingState.RigidRotation = OffsetRotation;
	IncomingState.bRigidRotationSet = true;
	IncomingState.BudgetFrames = ClampedFrames;
	IncomingState.BudgetSeconds = ClampedSeconds;

	// camera.stage anchors on the subject's OWN transform, not on its collision bounds, and that
	// is deliberate rather than an oversight of the StableBounds default. This verb's contract is
	// published as "hold the offset rigidly to the resolved subject", with the commanded position
	// recomputable in Python from one compose_transforms call against the socket transform;
	// switching its anchor to the bounds origin would silently change every measured result
	// without changing anything the verb promises. The framing model belongs to camera.track,
	// which defaults to StableBounds.
	IncomingState.Anchor = EPlayCheckFramingAnchor::ActorOrigin;
	IncomingState.bAnchorSet = true;

	MergeShotState(IncomingState);

	// Write the first transform now, so the shot is correct on the frame it was staged rather
	// than on the frame after it.
	UpdateStagedCameraTransform();

	UE_LOGF(LogPlayCheck, Log,
		"StageCamera: armed -- camera='%ls' subject='%ls' socket='%ls' offset=%ls rotation=%ls frames=%d world_seconds=%.3f prior_view_target='%ls' prior_auto_manage=%d world='%ls'",
		*SpawnedCamera->GetName(), *Subject.SubjectId, *SocketName.ToString(), *Offset.ToString(),
		*OffsetRotation.ToString(), ClampedFrames, ClampedSeconds,
		PriorViewTarget.IsValid() ? *PriorViewTarget->GetName() : TEXT("none"),
		bPriorAutoManageActiveCameraTarget ? 1 : 0, *World->GetName());
	return true;
}

bool UPlayCheckCameraDirectorSubsystem::TrackSubject(FVector Offset, FRotator OffsetRotation,
	EPlayCheckFramingAnchor Anchor, FVector AnchorOffset, bool bAnchorOffsetIsWorldSpace,
	double FramingRadius, int32 Frames, float Seconds)
{
	// A reflected caller supplies every parameter and has no way to leave one out, so "did the
	// caller name this field" can only be read off each field's own NEUTRAL value here -- which is
	// exactly the rule the options struct publishes ("Every default here is the group's NEUTRAL
	// value"). The anchor is the one exception, and deliberately so: an enum has no neutral value,
	// so a reflected caller that passed one meant it.
	FPlayCheckCameraTrackRequest Request;
	Request.Offset = Offset;
	Request.bOffsetSet = !Offset.IsNearlyZero();
	Request.OffsetRotation = OffsetRotation;
	Request.bOffsetRotationSet = !OffsetRotation.IsNearlyZero();
	Request.Anchor = Anchor;
	Request.bAnchorSet = true;
	Request.AnchorOffset = AnchorOffset;
	Request.bAnchorOffsetSet = !AnchorOffset.IsNearlyZero();
	// The space is meaningless without an offset to compose, so on this path the two travel
	// together rather than a default 'local' overwriting an armed 'world'.
	Request.bAnchorOffsetIsWorldSpace = bAnchorOffsetIsWorldSpace;
	Request.bAnchorOffsetSpaceSet = Request.bAnchorOffsetSet;
	Request.FramingRadius = FramingRadius;
	Request.bFramingRadiusSet = FramingRadius > 0.0;
	Request.Frames = Frames;
	Request.Seconds = Seconds;
	return TrackSubjectFromRequest(Request);
}

bool UPlayCheckCameraDirectorSubsystem::TrackSubjectFromRequest(
	const FPlayCheckCameraTrackRequest& Request)
{
	if (!bShotArmed)
	{
		UE_LOGF(LogPlayCheck, Error,
			"TrackSubject: rejected -- no shot is staged, so there is no camera to track with; stage one first");
		return false;
	}

	// The same window as the orbit and lens verbs: a shot whose camera is already gone is ended, not
	// amended.
	if (EndShotIfStagedCameraDestroyed(TEXT("TrackSubject"), TEXT("amending a follow for a camera that is gone")))
	{
		return false;
	}

	FString Refusal;
	if (!CanTrackSubject(Request, Refusal))
	{
		UE_LOGF(LogPlayCheck, Error, "TrackSubject: rejected -- %ls", *Refusal);
		return false;
	}
	// An armed orbit places and aims the lens itself, so the follow fields are stored for nothing until
	// the shot is restaged. Taken anyway, as the merge always does, but said rather than silently a no-op.
	if (IsOrbitArmed() && (Request.bOffsetSet || Request.bOffsetRotationSet || Request.bFramingRadiusSet))
	{
		UE_LOGF(LogPlayCheck, Warning,
			"TrackSubject: an orbit is armed and places the lens, so offset/rotation/radius (named %d/%d/%d) have no effect on this shot -- restage it to follow rigidly, or change the orbit with camera.orbit; anchor and budgets still apply",
			Request.bOffsetSet ? 1 : 0, Request.bOffsetRotationSet ? 1 : 0, Request.bFramingRadiusSet ? 1 : 0);
	}

	const int32 ClampedFrames = FMath::Clamp(Request.Frames, 0, MaxShotFrames);
	const double ClampedSeconds = FMath::Clamp(static_cast<double>(Request.Seconds), 0.0, MaxShotSeconds);

	// Field by field, each under its own companion. A field the caller did not name arrives here
	// with a false companion and MergeShotState leaves the armed value alone -- which is the
	// contract the console help, the options struct and the merge itself all publish, and which a
	// wholesale group copy silently broke.
	FPlayCheckShotState IncomingState;
	IncomingState.RigidOffset = Request.Offset;
	IncomingState.bRigidOffsetSet = Request.bOffsetSet;
	IncomingState.RigidRotation = Request.OffsetRotation;
	IncomingState.bRigidRotationSet = Request.bOffsetRotationSet;
	IncomingState.Anchor = Request.Anchor;
	IncomingState.bAnchorSet = Request.bAnchorSet;
	IncomingState.AnchorOffset = Request.AnchorOffset;
	IncomingState.bAnchorOffsetSet = Request.bAnchorOffsetSet;
	IncomingState.bAnchorOffsetIsWorldSpace = Request.bAnchorOffsetIsWorldSpace;
	IncomingState.bAnchorOffsetSpaceSet = Request.bAnchorOffsetSpaceSet;
	IncomingState.FramingRadius = Request.FramingRadius;
	IncomingState.bFramingRadiusSet = Request.bFramingRadiusSet;
	IncomingState.BudgetFrames = ClampedFrames;
	IncomingState.BudgetSeconds = ClampedSeconds;

	// Which fields were NAMED is in the line, not only their values: a reader of the log otherwise
	// cannot tell a deliberate zero from a field that was left to the shot.
	UE_LOGF(LogPlayCheck, Log,
		"TrackSubject: arming -- offset=%ls(named=%d) rotation=%ls(named=%d) anchor=%ls(named=%d) anchor_offset=%ls(named=%d) anchor_space=%ls(named=%d) radius_uu=%f(named=%d) frames=%d seconds=%.3f",
		*Request.Offset.ToString(), Request.bOffsetSet ? 1 : 0,
		*Request.OffsetRotation.ToString(), Request.bOffsetRotationSet ? 1 : 0,
		Request.Anchor == EPlayCheckFramingAnchor::StableBounds ? TEXT("bounds") : TEXT("origin"),
		Request.bAnchorSet ? 1 : 0,
		*Request.AnchorOffset.ToString(), Request.bAnchorOffsetSet ? 1 : 0,
		Request.bAnchorOffsetIsWorldSpace ? TEXT("world") : TEXT("local"),
		Request.bAnchorOffsetSpaceSet ? 1 : 0,
		Request.FramingRadius, Request.bFramingRadiusSet ? 1 : 0, ClampedFrames, ClampedSeconds);

	MergeShotState(IncomingState);
	return true;
}

bool UPlayCheckCameraDirectorSubsystem::CanTrackSubject(const FPlayCheckCameraTrackRequest& Request, FString& OutRefusal) const
{
	// A not-a-number compares false against every bound, so it would pass both a lower bound and
	// a ceiling and then never satisfy its own expiry.
	if (Request.Offset.ContainsNaN() || Request.OffsetRotation.ContainsNaN()
		|| Request.AnchorOffset.ContainsNaN() || !FMath::IsFinite(Request.FramingRadius)
		|| !FMath::IsFinite(Request.Seconds))
	{
		OutRefusal = FString::Printf(TEXT("a non-finite value (offset=%s rotation=%s anchor_offset=%s radius=%f seconds=%f)"),
			*Request.Offset.ToString(), *Request.OffsetRotation.ToString(),
			*Request.AnchorOffset.ToString(), Request.FramingRadius, Request.Seconds);
		return false;
	}
	if (Request.FramingRadius < 0.0)
	{
		OutRefusal = FString::Printf(TEXT("radius must be zero (use the offset verbatim) or positive, got %f"), Request.FramingRadius);
		return false;
	}

	// The radius scales a DIRECTION, so it needs one. UpdateStagedCameraTransform honours
	// FramingRadius only when the resolved rigid offset is non-zero, and ResolveRequestedDistanceUu
	// agrees with it, so a radius armed against a zero offset put the lens ON the anchor and the
	// distance-band diagnostic still reported "in band" -- no rejection, no warning, and a docstring
	// promising "distance from the anchor to hold the lens at". Refused at arm time, where the caller
	// can still act on it, measured against the offset and radius this merge will actually leave armed.
	const FVector OffsetAfterMerge = Request.bOffsetSet ? Request.Offset : Shot.RigidOffset;
	const double RadiusAfterMerge = Request.bFramingRadiusSet ? Request.FramingRadius : Shot.FramingRadius;
	if (RadiusAfterMerge > 0.0 && OffsetAfterMerge.IsNearlyZero() && !IsOrbitArmed())
	{
		OutRefusal = FString::Printf(
			TEXT("radius=%f (named=%d) needs a direction to scale and the offset this shot would be left with is zero (incoming named=%d %s, armed %s); pass an offset or use camera.orbit"),
			RadiusAfterMerge, Request.bFramingRadiusSet ? 1 : 0, Request.bOffsetSet ? 1 : 0, *Request.Offset.ToString(),
			*Shot.RigidOffset.ToString());
		return false;
	}
	return true;
}

bool UPlayCheckCameraDirectorSubsystem::OrbitSubject(double Radius, double ArcDegrees,
	double ElevationDegrees, int32 Frames, float Seconds)
{
	// Every parameter of a reflected call is supplied, and an orbit is defined by its radius, so
	// all three orbit fields are named on this path, and so is a zero aim offset: the lens looks
	// straight at the anchor, as this verb always has. That keeps the reflected verb's measured
	// behaviour byte-for-byte: a zero arc still arms an aim-only gimbal rather than being mistaken
	// for an absent field. Only the start bearing carries over from the staged lens.
	FPlayCheckCameraOrbitRequest Request;
	Request.Radius = Radius;
	Request.bRadiusSet = true;
	Request.ArcDegrees = ArcDegrees;
	Request.bArcSet = true;
	Request.ElevationDegrees = ElevationDegrees;
	Request.bElevationSet = true;
	Request.AimOffset = FRotator::ZeroRotator;
	Request.bAimOffsetSet = true;
	Request.Frames = Frames;
	Request.Seconds = Seconds;
	return OrbitSubjectFromRequest(Request);
}

bool UPlayCheckCameraDirectorSubsystem::OrbitSubjectFromRequest(
	const FPlayCheckCameraOrbitRequest& Request)
{
	if (!bShotArmed)
	{
		UE_LOGF(LogPlayCheck, Error,
			"OrbitSubject: rejected -- no shot is staged, so there is no camera to orbit; stage one first");
		return false;
	}

	// Arming an orbit measures the staged lens, so an orbit landing between the camera's destruction
	// and the next tick would reach the camera through a check().
	if (EndShotIfStagedCameraDestroyed(TEXT("OrbitSubject"), TEXT("arming an orbit on nothing")))
	{
		return false;
	}

	FString Refusal;
	if (!CanOrbitSubject(Request, Refusal))
	{
		UE_LOGF(LogPlayCheck, Error, "OrbitSubject: rejected -- %ls", *Refusal);
		return false;
	}

	const int32 ClampedFrames = FMath::Clamp(Request.Frames, 0, MaxShotFrames);
	const double ClampedSeconds = FMath::Clamp(static_cast<double>(Request.Seconds), 0.0, MaxShotSeconds);

	FPlayCheckShotState IncomingState;
	IncomingState.OrbitRadius = Request.Radius;
	IncomingState.bOrbitRadiusSet = Request.bRadiusSet;
	IncomingState.OrbitTotalArcDegrees = Request.ArcDegrees;
	IncomingState.bOrbitArcSet = Request.bArcSet;
	IncomingState.OrbitElevationDegrees = Request.ElevationDegrees;
	IncomingState.bOrbitElevationSet = Request.bElevationSet;
	IncomingState.OrbitAimOffset = Request.AimOffset;
	IncomingState.bOrbitAimOffsetSet = Request.bAimOffsetSet;
	IncomingState.BudgetFrames = ClampedFrames;
	IncomingState.BudgetSeconds = ClampedSeconds;

	// The orbit that first arms a shot starts where the staged lens already is, not at world +X, and
	// takes every field the caller left out from it too: the distance, the elevation and the aim
	// relative to the anchor. Before, only the bearing carried over, and the lens jumped to the
	// orbit's own radius and elevation on the next tick -- a hard cut on film when a capture was
	// already running. A later amendment keeps what the orbit already had.
	if (!IsOrbitArmed())
	{
		ACameraActor* const Camera = StagedCamera.Get();
		check(Camera);
		const FVector LensLocation = Camera->GetActorLocation();
		const FRotator LensRotation = Camera->GetActorRotation();
		FVector AnchorLocation = FVector::ZeroVector;
		if (TryResolveAnchorLocation(AnchorLocation))
		{
			const FVector AnchorToLens = LensLocation - AnchorLocation;
			const double LensDistanceUu = AnchorToLens.Size();
			IncomingState.OrbitStartBearingDegrees = AnchorToLens.SizeSquared2D() > UE_KINDA_SMALL_NUMBER
				? FMath::RadiansToDegrees(FMath::Atan2(AnchorToLens.Y, AnchorToLens.X))
				: 0.0;
			// CanOrbitSubject has refused a lens too close to carry a radius, or too steep to carry an elevation.
			if (!Request.bRadiusSet)
			{
				IncomingState.OrbitRadius = LensDistanceUu;
				IncomingState.bOrbitRadiusSet = true;
			}
			if (!Request.bElevationSet)
			{
				IncomingState.OrbitElevationDegrees = FMath::RadiansToDegrees(FMath::Atan2(AnchorToLens.Z, AnchorToLens.Size2D()));
				IncomingState.bOrbitElevationSet = true;
			}
			// The aim carries only while the lens keeps its place. A named radius or elevation moves the
			// lens -- a cut the caller asked for -- and the orbit then looks straight at the anchor, as
			// it always has: carrying a staged lens's aim to a new position would frame the subject
			// off-centre, or out of frame for a lens staged beside it looking past it.
			if (!Request.bAimOffsetSet && !Request.bRadiusSet && !Request.bElevationSet)
			{
				const FQuat LookAtAnchor = FRotationMatrix::MakeFromX(AnchorLocation - LensLocation).ToQuat();
				IncomingState.OrbitAimOffset = (LookAtAnchor.Inverse() * LensRotation.Quaternion()).Rotator();
				IncomingState.bOrbitAimOffsetSet = true;
			}
			UE_LOGF(LogPlayCheck, Log,
				"OrbitSubject: first orbit on this shot -- the lens at %ls (rotation %ls) against the anchor at %ls gives bearing %.3f deg, radius %.3f uu (%ls), elevation %.3f deg (%ls), aim offset %ls (%ls)",
				*LensLocation.ToString(), *LensRotation.ToString(), *AnchorLocation.ToString(),
				IncomingState.OrbitStartBearingDegrees,
				IncomingState.OrbitRadius, Request.bRadiusSet ? TEXT("named") : TEXT("carried"),
				IncomingState.OrbitElevationDegrees, Request.bElevationSet ? TEXT("named") : TEXT("carried"),
				*IncomingState.OrbitAimOffset.ToString(),
				Request.bAimOffsetSet ? TEXT("named")
					: (IncomingState.bOrbitAimOffsetSet ? TEXT("carried") : TEXT("zero, the lens moves")));
		}
		else
		{
			// CanOrbitSubject has refused an unnamed radius with nothing to measure it from.
			IncomingState.OrbitStartBearingDegrees = 0.0;
			UE_LOGF(LogPlayCheck, Warning,
				"OrbitSubject: orbit armed with no resolvable subject to measure the lens against -- it starts at world bearing 0, and an unnamed elevation or aim offset is 0");
		}
		IncomingState.bOrbitStartBearingSet = true;
	}

	UE_LOGF(LogPlayCheck, Log,
		"OrbitSubject: arming -- radius_uu=%f(named=%d) total_arc_deg=%f(named=%d) elevation_deg=%f(named=%d) aim_offset=%ls(named=%d) frames=%d seconds=%.3f",
		IncomingState.OrbitRadius, Request.bRadiusSet ? 1 : 0, Request.ArcDegrees, Request.bArcSet ? 1 : 0,
		IncomingState.OrbitElevationDegrees, Request.bElevationSet ? 1 : 0,
		*IncomingState.OrbitAimOffset.ToString(), Request.bAimOffsetSet ? 1 : 0, ClampedFrames, ClampedSeconds);

	MergeShotState(IncomingState);
	return true;
}

bool UPlayCheckCameraDirectorSubsystem::CanOrbitSubject(const FPlayCheckCameraOrbitRequest& Request, FString& OutRefusal) const
{
	check(bShotArmed);
	if (!FMath::IsFinite(Request.Radius) || !FMath::IsFinite(Request.ArcDegrees)
		|| !FMath::IsFinite(Request.ElevationDegrees) || !FMath::IsFinite(Request.Seconds)
		|| Request.AimOffset.ContainsNaN())
	{
		OutRefusal = FString::Printf(TEXT("a non-finite value (radius=%f arc=%f elevation=%f aim_offset=%s seconds=%f)"),
			Request.Radius, Request.ArcDegrees, Request.ElevationDegrees, *Request.AimOffset.ToString(), Request.Seconds);
		return false;
	}
	if (Request.bRadiusSet && Request.Radius <= 0.0)
	{
		OutRefusal = FString::Printf(TEXT("radius must be strictly positive, got %f; a zero-radius orbit puts the lens inside the anchor"), Request.Radius);
		return false;
	}
	if (Request.bElevationSet && FMath::Abs(Request.ElevationDegrees) > MaxOrbitElevationDegrees)
	{
		OutRefusal = FString::Printf(
			TEXT("elevation must be within +/-%.1f degrees, got %f; at the pole the aim has no roll reference and the framing rolls unpredictably between ticks"),
			MaxOrbitElevationDegrees, Request.ElevationDegrees);
		return false;
	}

	// Only the orbit that first arms a shot takes what it leaves out from the staged lens, which then has to give it.
	if (IsOrbitArmed() || (Request.bRadiusSet && Request.bElevationSet))
	{
		return true;
	}
	FVector AnchorLocation = FVector::ZeroVector;
	if (!TryResolveAnchorLocation(AnchorLocation))
	{
		if (!Request.bRadiusSet)
		{
			OutRefusal = TEXT("no radius named, and the shot has no resolvable subject to measure the staged lens against; name radius");
			return false;
		}
		return true;
	}
	const ACameraActor* const Camera = StagedCamera.Get();
	check(Camera);
	const FVector AnchorToLens = Camera->GetActorLocation() - AnchorLocation;
	const double LensDistanceUu = AnchorToLens.Size();
	if (!Request.bRadiusSet && LensDistanceUu < MinCarriedOrbitRadiusUu)
	{
		OutRefusal = FString::Printf(TEXT("no radius named, and the staged lens is %.3f uu from the anchor, too close to carry over as one; name radius"),
			LensDistanceUu);
		return false;
	}
	const double LensElevationDegrees = FMath::RadiansToDegrees(FMath::Atan2(AnchorToLens.Z, AnchorToLens.Size2D()));
	if (!Request.bElevationSet && FMath::Abs(LensElevationDegrees) > MaxOrbitElevationDegrees)
	{
		OutRefusal = FString::Printf(
			TEXT("no elevation named, and the staged lens sits %.3f degrees from the anchor's horizontal plane, beyond the +/-%.1f an orbit accepts; name elevation"),
			LensElevationDegrees, MaxOrbitElevationDegrees);
		return false;
	}
	return true;
}

bool UPlayCheckCameraDirectorSubsystem::SetSubjectLostPolicy(
	EPlayCheckSubjectLostPolicy Policy, bool bFallbackTransformSupplied, FVector FallbackLocation,
	FRotator FallbackRotation)
{
	if (!bShotArmed)
	{
		UE_LOGF(LogPlayCheck, Error,
			"SetSubjectLostPolicy: rejected -- no shot is staged, so there is no shot whose subject can be lost");
		return false;
	}

	if (Policy == EPlayCheckSubjectLostPolicy::FallbackTransform && !bFallbackTransformSupplied)
	{
		UE_LOGF(LogPlayCheck, Error,
			"SetSubjectLostPolicy: rejected -- the 'fallback' policy needs a fallback transform and none was supplied; pass fallback_location (and optionally fallback_rotation)");
		return false;
	}

	if (bFallbackTransformSupplied && (FallbackLocation.ContainsNaN() || FallbackRotation.ContainsNaN()))
	{
		UE_LOGF(LogPlayCheck, Error,
			"SetSubjectLostPolicy: rejected -- a non-finite fallback transform (location=%ls rotation=%ls)",
			*FallbackLocation.ToString(), *FallbackRotation.ToString());
		return false;
	}

	Shot.SubjectLostPolicy = Policy;
	Shot.bFallbackTransformSupplied = bFallbackTransformSupplied;
	Shot.FallbackWorldTransform = FTransform(FallbackRotation, FallbackLocation);

	UE_LOGF(LogPlayCheck, Log,
		"SetSubjectLostPolicy: on subject loss this shot will %ls -- fallback_supplied=%d location=%ls rotation=%ls",
		Policy == EPlayCheckSubjectLostPolicy::Hold ? TEXT("HOLD the last good relationship and keep filming")
			: Policy == EPlayCheckSubjectLostPolicy::End ? TEXT("END and run teardown")
			: TEXT("switch to the supplied FALLBACK world transform and carry on"),
		bFallbackTransformSupplied ? 1 : 0, *FallbackLocation.ToString(), *FallbackRotation.ToString());
	return true;
}

void UPlayCheckCameraDirectorSubsystem::RecordSubjectIdentityDrift()
{
	if (Subject.bUseWorldTransform || Shot.bSubjectIdentityChanged)
	{
		return;
	}

	const USceneComponent* const LiveComponent = Subject.Component.Get();
	check(LiveComponent);

	// The socket half only. The component cannot change behind the weak pointer: it resolves only to
	// the exact object it was bound to, and goes invalid -- the subject-lost policy's case -- otherwise.
	// A socket that stopped existing means the pose being filmed is no longer the pose that was asked
	// for, and the engine's own fallback for that is SILENT.
	const bool bSocketGone =
		Subject.SocketName != NAME_None && !LiveComponent->DoesSocketExist(Subject.SocketName);
	if (!bSocketGone)
	{
		return;
	}

	// RECORDED, not acted on. Every framing measurement is a diagnostic, surfaced through the
	// shot diagnostics and the frame telemetry.
	Shot.bSubjectIdentityChanged = true;
	Shot.SubjectIdentityChangedAtFrame = Shot.FramesElapsed;
	UE_LOGF(LogPlayCheck, Warning,
		"RecordSubjectIdentityDrift: the subject bound as '%ls' lost its socket '%ls' at frame %d; recorded as a diagnostic, the shot continues",
		*Subject.SubjectId, *Subject.SocketName.ToString(), Shot.FramesElapsed);
}

bool UPlayCheckCameraDirectorSubsystem::TryResolveAnchorLocation(FVector& OutAnchorLocation) const
{
	OutAnchorLocation = FVector::ZeroVector;

	// Not a guard: a shot with neither a bare world transform nor a live component has no point
	// in the world to call "the subject", so there is nothing to measure against and the caller
	// records that as the answer.
	const bool bSubjectResolvable = bShotArmed
		&& (Subject.bUseWorldTransform || Subject.Component.IsValid());
	if (bSubjectResolvable)
	{
		const FTransform SubjectPose = ResolveSubjectPose();
		OutAnchorLocation = ResolveFramingAnchor(SubjectPose);
	}
	return bSubjectResolvable;
}

bool UPlayCheckCameraDirectorSubsystem::TryReadReportedLens(FVector& OutLensLocation,
	FRotator& OutLensRotation, double& OutFieldOfViewDegrees) const
{
	OutLensLocation = FVector::ZeroVector;
	OutLensRotation = FRotator::ZeroRotator;
	OutFieldOfViewDegrees = -1.0;

	const APlayerController* const PlayerController = OwningController.Get();
	const bool bCameraManagerReachable =
		PlayerController != nullptr && PlayerController->PlayerCameraManager != nullptr;
	if (bCameraManagerReachable)
	{
		// ONE cache-view read, and all three values come out of it together, so the position, the
		// orientation and the field of view cannot disagree by having sampled different frames.
		// Never the rig component: a project camera component writes its mode-stack result back
		// onto its own transform every frame, so a component read returns last frame's output --
		// and no static property has ever predicted a camera defect in this pipeline. The qualified
		// call reads the engine cache directly; a project override may restrict who can call it.
		const FMinimalViewInfo& CachedView =
			PlayerController->PlayerCameraManager->APlayerCameraManager::GetCameraCacheView();
		OutLensLocation = CachedView.Location;
		OutLensRotation = CachedView.Rotation;
		OutFieldOfViewDegrees = CachedView.FOV;
	}
	return bCameraManagerReachable;
}

double UPlayCheckCameraDirectorSubsystem::ResolveRequestedDistanceUu() const
{
	// Exactly the precedence UpdateStagedCameraTransform composes with, so the band describes the
	// distance the shot actually commanded rather than a second opinion about it.
	if (IsOrbitArmed())
	{
		return Shot.OrbitRadius;
	}
	if (Shot.FramingRadius > 0.0 && !Shot.RigidOffset.IsNearlyZero())
	{
		return Shot.FramingRadius;
	}
	return Shot.RigidOffset.Size();
}

bool UPlayCheckCameraDirectorSubsystem::GetActiveSubjectTelemetry(FString& OutSubjectId,
	double& OutSubjectDistanceUu, double& OutSubjectBearingDegrees) const
{
	OutSubjectId.Reset();
	OutSubjectDistanceUu = -1.0;
	OutSubjectBearingDegrees = -1.0;

	FVector AnchorLocation = FVector::ZeroVector;
	FVector LensLocation = FVector::ZeroVector;
	FRotator LensRotation = FRotator::ZeroRotator;
	double FieldOfViewDegrees = -1.0;
	const bool bMeasurable = TryResolveAnchorLocation(AnchorLocation)
		&& TryReadReportedLens(LensLocation, LensRotation, FieldOfViewDegrees);
	if (bMeasurable)
	{
		OutSubjectId = Subject.SubjectId;
		OutSubjectDistanceUu = FVector::Dist(LensLocation, AnchorLocation);
		// A WORLD yaw from the anchor to the lens, in degrees -- the same quantity the orbit
		// primitive integrates and the same one an external probe can recompute independently, so a
		// manifest bearing and an orbit bearing are directly comparable.
		OutSubjectBearingDegrees = FMath::RadiansToDegrees(
			FMath::Atan2(LensLocation.Y - AnchorLocation.Y, LensLocation.X - AnchorLocation.X));
	}
	return bMeasurable;
}

FPlayCheckSubjectTelemetry UPlayCheckCameraDirectorSubsystem::GetSubjectTelemetry() const
{
	FPlayCheckSubjectTelemetry Telemetry;
	Telemetry.bMeasurable = GetActiveSubjectTelemetry(Telemetry.SubjectId, Telemetry.SubjectDistanceUu,
		Telemetry.SubjectBearingDegrees);
	return Telemetry;
}

FPlayCheckShotProgress UPlayCheckCameraDirectorSubsystem::MakeShotProgress() const
{
	FPlayCheckShotProgress Progress;
	Progress.SubjectId = Subject.SubjectId;
	Progress.FramesElapsed = Shot.FramesElapsed;
	Progress.ElapsedWorldSeconds = Shot.ElapsedWorldSeconds;
	Progress.BudgetFrames = Shot.BudgetFrames;
	Progress.BudgetSeconds = Shot.BudgetSeconds;
	return Progress;
}

TOptional<FPlayCheckShotProgress> UPlayCheckCameraDirectorSubsystem::GetArmedShotProgress() const
{
	return bShotArmed ? TOptional<FPlayCheckShotProgress>(MakeShotProgress()) : TOptional<FPlayCheckShotProgress>();
}

bool UPlayCheckCameraDirectorSubsystem::IsCameraUpdateStillToCome() const
{
	const UWorld& World = GetWorldRef();
	const APlayerController* const ViewingController = OwningController.Get();
	const APlayerCameraManager* const CameraManager = ViewingController != nullptr ? ViewingController->PlayerCameraManager.Get() : nullptr;
	// UWorld::Tick advances TimeSeconds before its tick groups (LevelTick.cpp), and APlayerCameraManager::FillCameraCache
	// stamps the cache with it, as a float, when UpdateCameraManager runs after the tickables. A paused world's time holds,
	// so its stamp matches whether or not the camera has updated.
	if (World.bInTick && !World.IsPaused() && CameraManager != nullptr)
	{
		return CameraManager->GetCameraCacheTime() != static_cast<float>(World.GetTimeSeconds());
	}
	return LastTickEngineFrame != GFrameCounter;
}

FBox UPlayCheckCameraDirectorSubsystem::ComputeSubjectBounds(const USceneComponent& SubjectComponent,
	const TCHAR*& OutBoundsSource)
{
	FBox RenderedBounds(ForceInit);
	FBox CollidingBounds(ForceInit);

	// The owners whose components ARE the subject. A UChildActorComponent's child actor is part of the
	// subject by construction -- its root is attached under the component, and the engine composes a
	// character from parts this way (Lyra's pawn mesh is only the animated skeleton its cosmetic child
	// actors follow). An actor that is merely attached, a carried weapon, has no ChildActorComponent in
	// the subject's tree and stays out.
	TArray<const AActor*, TInlineAllocator<8>> SubjectOwners = { SubjectComponent.GetOwner() };
	TArray<const USceneComponent*> PendingComponents = { &SubjectComponent };
	TArray<USceneComponent*> AttachedChildren;
	while (PendingComponents.Num() > 0)
	{
		const USceneComponent* const Component = PendingComponents.Pop(EAllowShrinking::No);
		// Whatever hangs off a lens moves with the lens, not the subject: a follow camera, the boom it
		// sits on, their editor-only proxy mesh and frustum, first-person arms. The whole subtree goes.
		if (Component->IsA<UCameraComponent>() || Component->IsA<USpringArmComponent>()
			|| !SubjectOwners.Contains(Component->GetOwner()))
		{
			continue;
		}
		// Added before this component's children are queued, so the child actor's root -- attached
		// right under it -- is walked with its owner already accepted. A component whose child actor
		// has not spawned yet simply contributes nothing.
		if (const UChildActorComponent* const ChildActorComponent = Cast<UChildActorComponent>(Component))
		{
			if (const AActor* const ChildActor = ChildActorComponent->GetChildActor())
			{
				SubjectOwners.AddUnique(ChildActor);
			}
		}

		// Particle and Niagara systems report loose, often fixed, bounds far larger than what they
		// draw; they are effects around the subject, not its extent.
		const UPrimitiveComponent* const Primitive = Cast<UPrimitiveComponent>(Component);
		if (Primitive != nullptr && !Primitive->IsA<UFXSystemComponent>() && Primitive->IsRegistered()
			&& !Primitive->IsEditorOnly())
		{
			// "rendered" means geometry the renderer has: visible in game (IsVisible folds in
			// bHiddenInGame), in an actor that is not hidden, and holding a scene proxy. A shape
			// component is a collision volume, drawn in game only as a debug outline, so it never
			// counts as the subject's drawn extent even when someone left it visible.
			const AActor* const PrimitiveOwner = Primitive->GetOwner();
			const bool bOwnerShown = PrimitiveOwner == nullptr || !PrimitiveOwner->IsHidden();
			if (Primitive->IsVisible() && bOwnerShown && Primitive->SceneProxy != nullptr
				&& !Primitive->IsA<UShapeComponent>())
			{
				RenderedBounds += Primitive->Bounds.GetBox();
			}
			if (Primitive->IsCollisionEnabled())
			{
				CollidingBounds += Primitive->Bounds.GetBox();
			}
		}
		Component->GetChildrenComponents(/*bIncludeAllDescendants=*/false, AttachedChildren);
		PendingComponents.Append(AttachedChildren);
	}

	if (RenderedBounds.IsValid)
	{
		OutBoundsSource = TEXT("rendered");
		return RenderedBounds;
	}
	if (CollidingBounds.IsValid)
	{
		OutBoundsSource = TEXT("colliding");
		return CollidingBounds;
	}
	OutBoundsSource = TEXT("none");
	return FBox(ForceInit);
}

FPlayCheckViewTargetPrimitives UPlayCheckCameraDirectorSubsystem::CollectViewTargetPrimitives(const AActor& PriorViewTarget,
	const AActor& NewViewTarget)
{
	FPlayCheckViewTargetPrimitives Primitives;
	// Every primitive PriorViewTarget's view depends on has PriorViewTarget in its owner chain, and so has the new view
	// target's when that owns PriorViewTarget: nothing changes then.
	if (PriorViewTarget.IsOwnedBy(&NewViewTarget))
	{
		return Primitives;
	}
	// An owner chain runs upward from each primitive's actor, so the primitives whose drawing depends on the old view
	// target are on it and on what it owns, at any depth; below the new view target, the new view's owner test passes
	// just as the old one did. The engine refuses an ownership loop, so the walk ends.
	TArray<const AActor*, TInlineAllocator<8>> PendingActors = { &PriorViewTarget };
	while (!PendingActors.IsEmpty())
	{
		const AActor* const Actor = PendingActors.Pop(EAllowShrinking::No);
		for (const AActor* const OwnedActor : Actor->Children)
		{
			if (IsValid(OwnedActor) && OwnedActor != &NewViewTarget)
			{
				PendingActors.Add(OwnedActor);
			}
		}
		if (Actor->IsHidden())
		{
			continue;
		}
		Actor->ForEachComponent<UPrimitiveComponent>(/*bIncludeFromChildActors=*/false,
			[Actor, &Primitives](const UPrimitiveComponent* const Primitive)
			{
				if (!Primitive->IsRegistered() || !Primitive->IsVisible() || Primitive->IsEditorOnly())
				{
					return;
				}
				const FString Name = FString::Printf(TEXT("%s.%s"), *Actor->GetName(), *Primitive->GetName());
				if (Primitive->bOnlyOwnerSee)
				{
					Primitives.OwnerOnly.Add(Name);
				}
				else if (Primitive->FirstPersonPrimitiveType == EFirstPersonPrimitiveType::FirstPerson)
				{
					Primitives.FirstPersonUnscaled.Add(Name);
				}
				else if (Primitive->bOwnerNoSee || Primitive->FirstPersonPrimitiveType == EFirstPersonPrimitiveType::WorldSpaceRepresentation)
				{
					Primitives.OwnerNoSee.Add(Name);
				}
			});
	}
	return Primitives;
}

void UPlayCheckCameraDirectorSubsystem::RecordFramingDiagnostics()
{
	// Runs after this tick's camera update, so the cache describes the staged camera from the
	// shot's first tick onwards and every tick counts. It used to run inside the director's tick,
	// one camera update early, and had to skip the first tick of every shot for that reason.

	// ---- Measurement 3: the subject handle stayed valid and unchanged.
	// Once the loss has been logged the binding is broken for good, even though Hold and
	// FallbackTransform have since switched the subject to a bare world transform and made the
	// weak pointer irrelevant. Reading only the live handle would make a held shot report that
	// nothing ever happened.
	Shot.bSubjectValid = !Shot.bSubjectLossLogged
		&& (Subject.bUseWorldTransform || Subject.Component.IsValid());
	Shot.bChangePermittedByPolicy =
		Shot.SubjectLostPolicy == EPlayCheckSubjectLostPolicy::Hold
		|| Shot.SubjectLostPolicy == EPlayCheckSubjectLostPolicy::FallbackTransform;
	if (!Shot.bSubjectValid)
	{
		++Shot.SubjectInvalidTickCount;
		if (Shot.FirstSubjectInvalidTick == INDEX_NONE)
		{
			Shot.FirstSubjectInvalidTick = Shot.FramesElapsed;
		}
		if (!Shot.bSubjectInvalidLogged)
		{
			Shot.bSubjectInvalidLogged = true;
			UE_LOGF(LogPlayCheck, Log,
				"RecordFramingDiagnostics: the subject handle for '%ls' stopped being valid at frame %d -- change_permitted_by_policy=%d identity_changed=%d; recorded as a diagnostic, the shot is untouched",
				*Subject.SubjectId, Shot.FramesElapsed, Shot.bChangePermittedByPolicy ? 1 : 0,
				Shot.bSubjectIdentityChanged ? 1 : 0);
		}
	}

	FVector AnchorLocation = FVector::ZeroVector;
	const bool bAnchorResolved = TryResolveAnchorLocation(AnchorLocation);

	FVector LensLocation = FVector::ZeroVector;
	FRotator LensRotation = FRotator::ZeroRotator;
	double ReportedFieldOfViewDegrees = -1.0;
	const bool bLensRead = TryReadReportedLens(LensLocation, LensRotation, ReportedFieldOfViewDegrees);

	// ---- Measurement 2: the lens-to-subject distance held within the requested band.
	Shot.bDistanceMeasurable = bAnchorResolved && bLensRead;
	Shot.RequestedDistanceUu = ResolveRequestedDistanceUu();
	const double BandTolerance = FMath::Max(DistanceBandToleranceFloorUu,
		Shot.RequestedDistanceUu * DistanceBandToleranceFraction);
	Shot.RequestedDistanceBandMinUu = FMath::Max(0.0, Shot.RequestedDistanceUu - BandTolerance);
	Shot.RequestedDistanceBandMaxUu = Shot.RequestedDistanceUu + BandTolerance;
	if (Shot.bDistanceMeasurable)
	{
		Shot.LensToSubjectDistanceUu = FVector::Dist(LensLocation, AnchorLocation);
		Shot.LensToSubjectBearingDegrees = FMath::RadiansToDegrees(
			FMath::Atan2(LensLocation.Y - AnchorLocation.Y, LensLocation.X - AnchorLocation.X));

		// A shot that never named a distance -- a bare stage with a zero offset -- has no band to
		// be inside or outside of, so it is recorded as in band rather than invented as a miss.
		const bool bBandRequested = Shot.RequestedDistanceUu > 0.0;
		Shot.bDistanceInBand = !bBandRequested
			|| (Shot.LensToSubjectDistanceUu >= Shot.RequestedDistanceBandMinUu
				&& Shot.LensToSubjectDistanceUu <= Shot.RequestedDistanceBandMaxUu);

		const double DeviationUu = FMath::Abs(Shot.LensToSubjectDistanceUu - Shot.RequestedDistanceUu);
		if (bBandRequested && DeviationUu > Shot.WorstDistanceDeviationUu)
		{
			Shot.WorstDistanceDeviationUu = DeviationUu;
			Shot.WorstLensToSubjectDistanceUu = Shot.LensToSubjectDistanceUu;
		}
		if (bBandRequested && !Shot.bDistanceInBand)
		{
			++Shot.OutOfBandTickCount;
			Shot.LastOutOfBandTick = Shot.FramesElapsed;
			if (Shot.FirstOutOfBandTick == INDEX_NONE)
			{
				Shot.FirstOutOfBandTick = Shot.FramesElapsed;
			}
			if (!Shot.bOutOfBandLogged)
			{
				Shot.bOutOfBandLogged = true;
				UE_LOGF(LogPlayCheck, Log,
					"RecordFramingDiagnostics: lens-to-subject distance left the requested band at frame %d -- %.4f uu against %.4f uu requested, band %.4f..%.4f uu; recorded as a diagnostic, the shot is untouched",
					Shot.FramesElapsed, Shot.LensToSubjectDistanceUu, Shot.RequestedDistanceUu,
					Shot.RequestedDistanceBandMinUu, Shot.RequestedDistanceBandMaxUu);
			}
		}
	}

	// ---- Measurement 1: the subject projects inside the frame, through the ACTUAL view matrix.
	Shot.bInFrameMeasurable = false;
	Shot.bSubjectInFrame = false;
	Shot.bSubjectBehindLens = false;
	Shot.bSubjectPixelBoxResolved = false;
	Shot.SubjectCornersInFrame = 0;

	const APlayerController* const PlayerController = OwningController.Get();
	const ULocalPlayer* const LocalPlayer =
		PlayerController != nullptr ? PlayerController->GetLocalPlayer() : nullptr;
	FViewport* const Viewport = (LocalPlayer != nullptr && LocalPlayer->ViewportClient != nullptr)
		? LocalPlayer->ViewportClient->Viewport
		: nullptr;

	FSceneViewProjectionData ProjectionData;
	// ONE coherent snapshot for the whole measurement, so the view rect, the projection matrix and
	// the pixel box cannot disagree by having sampled different sources. GetProjectionData returns
	// false with no viewport or a zero-sized one (LocalPlayer.cpp:1150), which is a headless or
	// nullrhi run -- "not measurable this frame", recorded and carried past, never asserted.
	const bool bProjectionAvailable = bAnchorResolved && LocalPlayer != nullptr && Viewport != nullptr
		&& LocalPlayer->GetProjectionData(Viewport, ProjectionData);
	if (bProjectionAvailable)
	{
		Shot.bInFrameMeasurable = true;
		Shot.ConstrainedViewRect = ProjectionData.GetConstrainedViewRect();

		// The subject ITSELF, not its actor. The actor's non-colliding bounds include everything it
		// owns, and a third-person character owns its own spring arm and follow camera: that put a
		// 2020 uu cube around a 70x70x183 uu capsule, the staged lens at 250-500 uu sat INSIDE it,
		// corners_in_frame read 1 of 8 on footage where the character was centred and whole, and the
		// pixel box was the whole view. The box is now the subject's own drawn primitives.
		FBox SubjectBounds(ForceInit);
		const USceneComponent* const SubjectComponent =
			Subject.bUseWorldTransform ? nullptr : Subject.Component.Get();
		if (SubjectComponent != nullptr)
		{
			SubjectBounds = ComputeSubjectBounds(*SubjectComponent, Shot.SubjectBoundsSource);
		}
		if (!SubjectBounds.IsValid)
		{
			// A bare world transform, or a subject with nothing drawn or colliding beneath it, has no
			// extent of its own. A fixed box around the anchor keeps the measurement meaning the same
			// thing in every case rather than silently becoming a point test in one of them.
			SubjectBounds = FBox::BuildAABB(AnchorLocation,
				FVector(SubjectBoundsFallbackExtentUu, SubjectBoundsFallbackExtentUu,
					SubjectBoundsFallbackExtentUu));
			Shot.SubjectBoundsSource = TEXT("fixed_box");
		}
		Shot.SubjectBoundsExtentUu = SubjectBounds.GetExtent();

		// The pixel box is RECORDED but is deliberately not what decides the in-frame answer.
		// GetPixelBoundingBox clamps every projected point into the view rect
		// (LocalPlayer.cpp:1078-1079), so a subject entirely off the left edge still reports a box
		// that lies inside it; the clip-space corner test below is what actually answers the
		// question. The box is worth keeping anyway -- it is what tells a reader WHERE in the
		// frame the subject landed.
		Shot.bSubjectPixelBoxResolved = ULocalPlayer::GetPixelBoundingBox(
			ProjectionData, SubjectBounds, Shot.SubjectPixelLowerLeft, Shot.SubjectPixelUpperRight);

		// The ACTUAL view matrix, corner by corner. A single-point screen projection would not do:
		// that helper collapses to a 2D point and throws the depth sign away, so a subject BEHIND
		// the lens lands on screen-looking coordinates.
		const FMatrix ViewProjectionMatrix = ProjectionData.ComputeViewProjectionMatrix();
		const bool bPerspective = ProjectionData.IsPerspectiveProjection();
		const FVector BoundsMin = SubjectBounds.Min;
		const FVector BoundsMax = SubjectBounds.Max;
		const FVector BoundsCorners[8] = {
			FVector(BoundsMin.X, BoundsMin.Y, BoundsMin.Z),
			FVector(BoundsMin.X, BoundsMin.Y, BoundsMax.Z),
			FVector(BoundsMin.X, BoundsMax.Y, BoundsMin.Z),
			FVector(BoundsMin.X, BoundsMax.Y, BoundsMax.Z),
			FVector(BoundsMax.X, BoundsMin.Y, BoundsMin.Z),
			FVector(BoundsMax.X, BoundsMin.Y, BoundsMax.Z),
			FVector(BoundsMax.X, BoundsMax.Y, BoundsMin.Z),
			FVector(BoundsMax.X, BoundsMax.Y, BoundsMax.Z)
		};
		for (const FVector& BoundsCorner : BoundsCorners)
		{
			const FVector4 ClipSpacePoint =
				ViewProjectionMatrix.TransformFVector4(FVector4(BoundsCorner, 1.0));
			// In an orthographic projection W is 1 for every point and X/Y are already normalised
			// device coordinates, so the same comparison serves both projection modes.
			const bool bCornerInFront = !bPerspective || ClipSpacePoint.W > 0.0;
			const double LateralBound = FMath::Abs(ClipSpacePoint.W);
			if (bCornerInFront && FMath::Abs(ClipSpacePoint.X) <= LateralBound
				&& FMath::Abs(ClipSpacePoint.Y) <= LateralBound)
			{
				++Shot.SubjectCornersInFrame;
			}
		}
		// In frame means the bounds overlap the view frustum, near plane included. Counting corners alone
		// called a wall that fills the frame out of it, since none of its corners is in view, and called a
		// subject wholly in front of the near plane in it, though nothing of it is drawn.
		FConvexVolume ViewFrustum;
		GetViewFrustumBounds(ViewFrustum, ViewProjectionMatrix, /*bUseNearPlane=*/true);
		Shot.bSubjectInFrame = ViewFrustum.IntersectBox(SubjectBounds.GetCenter(), SubjectBounds.GetExtent());

		// Recorded as its own flag rather than folded into the in-frame answer, because "aimed
		// somewhere else" and "aimed through the back of the lens" are different mistakes and the
		// second one is staged deliberately often enough to be worth naming.
		const FVector AnchorInViewSpace =
			ProjectionData.ViewRotationMatrix.TransformPosition(AnchorLocation - ProjectionData.ViewOrigin);
		Shot.bSubjectBehindLens = AnchorInViewSpace.Z <= 0.0;

		if (Shot.WorstSubjectCornersInFrame < 0 || Shot.SubjectCornersInFrame < Shot.WorstSubjectCornersInFrame)
		{
			Shot.WorstSubjectCornersInFrame = Shot.SubjectCornersInFrame;
		}
		if (Shot.bSubjectBehindLens)
		{
			++Shot.BehindLensTickCount;
		}
		if (!Shot.bSubjectInFrame)
		{
			++Shot.OutOfFrameTickCount;
			Shot.LastOutOfFrameTick = Shot.FramesElapsed;
			if (Shot.FirstOutOfFrameTick == INDEX_NONE)
			{
				Shot.FirstOutOfFrameTick = Shot.FramesElapsed;
			}
			if (!Shot.bOutOfFrameLogged)
			{
				Shot.bOutOfFrameLogged = true;
				UE_LOGF(LogPlayCheck, Log,
					"RecordFramingDiagnostics: the subject's bounds left the view frustum at frame %d -- corners_in_frame=%d behind_lens=%d view_rect=%dx%d; recorded as a diagnostic, the shot is untouched",
					Shot.FramesElapsed, Shot.SubjectCornersInFrame, Shot.bSubjectBehindLens ? 1 : 0,
					Shot.ConstrainedViewRect.Width(), Shot.ConstrainedViewRect.Height());
			}
		}
	}
	else
	{
		++Shot.NotMeasurableTickCount;
	}
}

bool UPlayCheckCameraDirectorSubsystem::HandleSubjectLost()
{
	// Exactly once per shot, not once per tick. The flag also guarantees the branch below runs
	// once, because every surviving policy switches the subject to a bare world transform and
	// the caller's validity guard therefore stops firing.
	if (!Shot.bSubjectLossLogged)
	{
		Shot.bSubjectLossLogged = true;
		++Shot.SubjectLossLogCount;
		UE_LOGF(LogPlayCheck, Warning,
			"HandleSubjectLost: subject '%ls' stopped existing after %d frames / %.3f world seconds -- policy=%ls",
			*Subject.SubjectId, Shot.FramesElapsed, Shot.ElapsedWorldSeconds,
			Shot.SubjectLostPolicy == EPlayCheckSubjectLostPolicy::Hold ? TEXT("hold")
				: Shot.SubjectLostPolicy == EPlayCheckSubjectLostPolicy::End ? TEXT("end")
				: TEXT("fallback"));
	}

	switch (Shot.SubjectLostPolicy)
	{
	case EPlayCheckSubjectLostPolicy::Hold:
		// Freeze the relationship on the last values resolved while the subject WAS valid. Both
		// halves are frozen: a bounds anchor and a socket-origin anchor are not the same point,
		// so freezing only the pose would jump the lens on the loss frame.
		Subject.bUseWorldTransform = true;
		Subject.WorldTransform = Shot.LastGoodSubjectTransform;
		Shot.bAnchorFrozen = true;
		UE_LOGF(LogPlayCheck, Log,
			"HandleSubjectLost: holding on the last good subject pose %ls and anchor %ls -- the shot keeps filming, which is what lets a camera outlive its own subject and record the impact",
			*Shot.LastGoodSubjectTransform.GetLocation().ToString(),
			*Shot.LastGoodAnchorLocation.ToString());
		return true;

	case EPlayCheckSubjectLostPolicy::FallbackTransform:
		Subject.bUseWorldTransform = true;
		Subject.WorldTransform = Shot.FallbackWorldTransform;
		Shot.bAnchorFrozen = false;
		UE_LOGF(LogPlayCheck, Log,
			"HandleSubjectLost: switched to the fallback world transform %ls -- the shot carries on",
			*Shot.FallbackWorldTransform.GetLocation().ToString());
		return true;

	case EPlayCheckSubjectLostPolicy::End:
	default:
		RestoreRecordedBaselines(TEXT("subject lost"));
		return false;
	}
}

bool UPlayCheckCameraDirectorSubsystem::EndShotIfStagedCameraDestroyed(const TCHAR* const VerbName,
	const TCHAR* const RefusedAction)
{
	// Treated as the teardown case it already is rather than as an invariant: the next tick would end
	// the shot for the same reason, and the verb says so now instead of taking the editor down.
	if (StagedCamera.IsValid())
	{
		return false;
	}
	UE_LOGF(LogPlayCheck, Warning,
		"%ls: the staged camera actor no longer exists after %d frames -- ending the shot instead of %ls",
		VerbName, Shot.FramesElapsed, RefusedAction);
	RestoreRecordedBaselines(*FString::Printf(TEXT("staged camera destroyed before %s"), VerbName));
	return true;
}

bool UPlayCheckCameraDirectorSubsystem::SetLens(double FieldOfViewDegrees, double AspectRatio,
	bool bSetProjectionMode, bool bProjectionIsOrthographic, double OrthoWidthUu, double NearClipUu,
	bool bSetAspectConstraint, bool bConstrainAspectRatio)
{
	// The refusal is logged where it is made; a caller with nowhere to show it needs nothing more.
	FString Refusal;
	return SetLensWithReason(FieldOfViewDegrees, AspectRatio, bSetProjectionMode, bProjectionIsOrthographic, OrthoWidthUu,
		NearClipUu, bSetAspectConstraint, bConstrainAspectRatio, Refusal);
}

bool UPlayCheckCameraDirectorSubsystem::SetLensWithReason(double FieldOfViewDegrees, double AspectRatio,
	bool bSetProjectionMode, bool bProjectionIsOrthographic, double OrthoWidthUu, double NearClipUu,
	bool bSetAspectConstraint, bool bConstrainAspectRatio, FString& OutRefusal,
	const TConstArrayView<const UPlayCheckCameraDirectorSubsystem*> SameCallDirectors)
{
	OutRefusal.Reset();
	if (!bShotArmed)
	{
		UE_LOGF(LogPlayCheck, Error,
			"SetLens: rejected -- no shot is staged, so there is no camera to configure; stage one first");
		return false;
	}

	// ApplyLensToStagedCamera opens with check(Camera), and a camera.lens landing between the camera's
	// destruction and the next tick took the editor down.
	if (EndShotIfStagedCameraDestroyed(TEXT("SetLens"), TEXT("writing a lens onto nothing")))
	{
		return false;
	}

	// A not-a-number compares false against every bound, so it would pass every check below and
	// then reach the renderer as a broken projection.
	if (!FMath::IsFinite(FieldOfViewDegrees) || !FMath::IsFinite(AspectRatio)
		|| !FMath::IsFinite(OrthoWidthUu) || !FMath::IsFinite(NearClipUu))
	{
		UE_LOGF(LogPlayCheck, Error,
			"SetLens: rejected -- a non-finite value (fov=%f aspect=%f ortho_width=%f near=%f)",
			FieldOfViewDegrees, AspectRatio, OrthoWidthUu, NearClipUu);
		return false;
	}
	// The camera and the near-plane globals hold floats. A finite double past the float range narrows to
	// infinity, and the restore cannot recognise an infinite near plane as its own, so the whole process
	// kept it; one too small narrows to zero. Values at or below zero go on to their own checks below.
	const auto SurvivesNarrowing = [](const double Value)
	{
		return Value <= 0.0 || (Value <= static_cast<double>(TNumericLimits<float>::Max())
			&& static_cast<float>(Value) >= TNumericLimits<float>::Min());
	};
	if (!SurvivesNarrowing(FieldOfViewDegrees) || !SurvivesNarrowing(AspectRatio) || !SurvivesNarrowing(OrthoWidthUu)
		|| !SurvivesNarrowing(NearClipUu))
	{
		UE_LOGF(LogPlayCheck, Error,
			"SetLens: rejected -- a value outside the float range the camera holds (fov=%g aspect=%g ortho_width=%g near=%g)",
			FieldOfViewDegrees, AspectRatio, OrthoWidthUu, NearClipUu);
		return false;
	}

	FPlayCheckShotState IncomingState;

	// A negative value means "leave this one alone". A deliberate zero therefore still reaches
	// its own bound and is rejected by name, rather than being mistaken for absence.
	if (FieldOfViewDegrees >= 0.0)
	{
		if (FieldOfViewDegrees <= 0.0 || FieldOfViewDegrees >= 180.0)
		{
			UE_LOGF(LogPlayCheck, Error,
				"SetLens: rejected -- fov must be strictly between 0 and 180 degrees, got %f",
				FieldOfViewDegrees);
			return false;
		}
		IncomingState.FieldOfViewDegrees = FieldOfViewDegrees;
		IncomingState.bFieldOfViewSet = true;
	}

	if (AspectRatio >= 0.0)
	{
		if (AspectRatio <= 0.0)
		{
			UE_LOGF(LogPlayCheck, Error,
				"SetLens: rejected -- aspect must be strictly positive, got %f", AspectRatio);
			return false;
		}
		IncomingState.AspectRatio = AspectRatio;
		IncomingState.bAspectRatioSet = true;
		// The engine honours AspectRatio only when the constrain flag is true, so an explicit
		// aspect sets both in the same code path. The black bars that follow on a viewport of a
		// different shape are what a caller who names an aspect asked for: framing identical
		// whatever the PIE window size. A caller who names none gets the unconstrained camera.
		IncomingState.bConstrainAspectRatio = true;
		IncomingState.bConstrainAspectRatioSet = true;
	}

	// AFTER the aspect block on purpose: `aspect=2 constrain_aspect=0` in one call names an aspect
	// and still lifts the constraint. The named aspect then shapes nothing: with the axis pinned to
	// MaintainXFOV the unconstrained projection never reads AspectRatio (CameraStackTypes.cpp:326),
	// so it is only the ratio a later constrain_aspect=1 constrains at. With no aspect ever named, a
	// constrain request constrains at the component's own ratio -- the ACameraActor class default
	// of 16:9.
	if (bSetAspectConstraint)
	{
		IncomingState.bConstrainAspectRatio = bConstrainAspectRatio;
		IncomingState.bConstrainAspectRatioSet = true;
	}

	if (bSetProjectionMode)
	{
		IncomingState.bProjectionIsOrthographic = bProjectionIsOrthographic;
		IncomingState.bProjectionModeSet = true;
	}

	if (OrthoWidthUu >= 0.0)
	{
		if (OrthoWidthUu <= 0.0)
		{
			UE_LOGF(LogPlayCheck, Error,
				"SetLens: rejected -- ortho_width must be strictly positive, got %f", OrthoWidthUu);
			return false;
		}
		IncomingState.OrthoWidthUu = OrthoWidthUu;
		IncomingState.bOrthoWidthSet = true;
	}

	if (NearClipUu >= 0.0)
	{
		if (NearClipUu <= 0.0)
		{
			UE_LOGF(LogPlayCheck, Error,
				"SetLens: rejected -- near must be strictly positive, got %f", NearClipUu);
			return false;
		}
		IncomingState.NearClipUu = NearClipUu;
		IncomingState.bNearClipSet = true;
	}

	UE_LOGF(LogPlayCheck, Log,
		"SetLens: arming -- fov_deg=%ls aspect=%ls constrain_aspect=%ls projection=%ls ortho_width_uu=%ls near_uu=%ls",
		IncomingState.bFieldOfViewSet ? *FString::Printf(TEXT("%.4f"), IncomingState.FieldOfViewDegrees) : TEXT("unchanged"),
		IncomingState.bAspectRatioSet ? *FString::Printf(TEXT("%.4f"), IncomingState.AspectRatio) : TEXT("unchanged"),
		IncomingState.bConstrainAspectRatioSet
			? (IncomingState.bConstrainAspectRatio ? TEXT("1") : TEXT("0"))
			: TEXT("unchanged"),
		IncomingState.bProjectionModeSet
			? (IncomingState.bProjectionIsOrthographic ? TEXT("orthographic") : TEXT("perspective"))
			: TEXT("unchanged"),
		IncomingState.bOrthoWidthSet ? *FString::Printf(TEXT("%.4f"), IncomingState.OrthoWidthUu) : TEXT("unchanged"),
		IncomingState.bNearClipSet ? *FString::Printf(TEXT("%.4f"), IncomingState.NearClipUu) : TEXT("unchanged"));

	// The near plane is taken BEFORE anything merges, so a refusal leaves the whole lens as it was. Every
	// player's shot shares the one engine-wide value through the arbiter, which records the baseline once
	// and refuses a value different from the one another player's shot holds.
	if (IncomingState.bNearClipSet)
	{
		FPlayCheckPlayer FilmingPlayer;
		const int32 PlayerNumber = UE::PlayCheck::FindPlayerForWorld(*GetWorld(), FilmingPlayer) ? FilmingPlayer.Number : INDEX_NONE;
		if (!FPlayCheckModule::GetNearClipArbiter().Acquire(*this, PlayerNumber, static_cast<float>(IncomingState.NearClipUu), SameCallDirectors, OutRefusal))
		{
			UE_LOGF(LogPlayCheck, Error, "SetLens: rejected -- %ls", *OutRefusal);
			return false;
		}
		bHoldsNearClip = true;
	}

	MergeShotState(IncomingState);

	// Write it now, so the lens is correct on the frame it was armed rather than on the frame
	// after it. The camera manager's cached view still refreshes on the next world tick, which
	// is why a readback has to poll.
	ApplyLensToStagedCamera();
	return true;
}

void UPlayCheckCameraDirectorSubsystem::ApplyLensToStagedCamera()
{
	ACameraActor* const Camera = StagedCamera.Get();
	check(Camera);
	UCameraComponent* const CameraComponent = Camera->GetCameraComponent();
	check(CameraComponent);

	// Every write goes through the component's own setter where one exists, so any internal
	// invalidation the engine attaches to it runs. Nothing here touches the component's
	// orthographic FAR clip property: there is deliberately no far knob, so that property keeps
	// whatever the engine default gives it and is never named.
	if (Shot.bFieldOfViewSet)
	{
		CameraComponent->SetFieldOfView(static_cast<float>(Shot.FieldOfViewDegrees));
	}
	if (Shot.bAspectRatioSet)
	{
		CameraComponent->SetAspectRatio(static_cast<float>(Shot.AspectRatio));
	}
	if (Shot.bConstrainAspectRatioSet)
	{
		// Note the engine's own typo in this setter's name; it is matched exactly on purpose.
		CameraComponent->SetConstraintAspectRatio(Shot.bConstrainAspectRatio);
	}
	if (Shot.bProjectionModeSet)
	{
		CameraComponent->SetProjectionMode(Shot.bProjectionIsOrthographic
			? ECameraProjectionMode::Orthographic
			: ECameraProjectionMode::Perspective);
	}
	if (Shot.bOrthoWidthSet)
	{
		CameraComponent->SetOrthoWidth(static_cast<float>(Shot.OrthoWidthUu));
	}

	// There is no far PARAMETER, but that does NOT remove the engine's habit of recalculating
	// the orthographic clip planes underneath the harness. Both flags default true
	// (CameraComponent.cpp:83, :85) and are acted on inside GetCameraView (:482-484), recomputing
	// the planes from the owner's position and discarding whatever was assigned. Staging
	// forced both false; assert that here rather than assume it, and force them
	// false again after every projection-mode change. Without this, SetOrthoNearClipPlane is a
	// no-op and the orthographic near plane silently does nothing.
	ensureMsgf(!CameraComponent->bAutoCalculateOrthoPlanes && !CameraComponent->bUpdateOrthoPlanes,
		TEXT("ApplyLensToStagedCamera: the staged component reported auto_calculate_ortho_planes=%d update_ortho_planes=%d, so something re-enabled the engine's ortho plane recomputation after stage time"),
		CameraComponent->bAutoCalculateOrthoPlanes ? 1 : 0, CameraComponent->bUpdateOrthoPlanes ? 1 : 0);
	CameraComponent->SetAutoCalculateOrthoPlanes(false);
	CameraComponent->SetUpdateOrthoPlanes(false);

	// ConfigureStagedCameraComponent pinned the field-of-view axis so an unconstrained fov= is the
	// horizontal angle every readback labels it. Nothing in this subsystem writes the pair again,
	// so a mismatch here means something outside it did -- and every FOV the shot reports would be
	// wrong from then on.
	ensureMsgf(CameraComponent->bOverrideAspectRatioAxisConstraint
			&& CameraComponent->AspectRatioAxisConstraint.GetValue() == EAspectRatioAxisConstraint::AspectRatio_MaintainXFOV,
		TEXT("ApplyLensToStagedCamera: the staged component reported override_axis_constraint=%d axis_constraint=%d, not 1 and MaintainXFOV (%d), so something un-pinned the field-of-view axis after stage time and an unconstrained fov= is no longer horizontal"),
		CameraComponent->bOverrideAspectRatioAxisConstraint ? 1 : 0,
		static_cast<int32>(CameraComponent->AspectRatioAxisConstraint.GetValue()),
		static_cast<int32>(EAspectRatioAxisConstraint::AspectRatio_MaintainXFOV));

	if (Shot.bNearClipSet)
	{
		const float RequestedNearClip = static_cast<float>(Shot.NearClipUu);

		// The engine-wide global itself was taken by SetLens through the near clip arbiter, once per
		// request, never here every tick: a per-tick rewrite would stomp a third-party writer continuously
		// and make the restore's ownership check meaningless.

		// Unconditionally, rather than branching on the current projection mode.
		// GetFinalPerspectiveNearClipPlane is perspective-only and OrthoNearClipPlane is the
		// orthographic equivalent, so one near= value has two consumers; setting both means a
		// mid-shot projection switch cannot silently drop the harness's near plane.
		CameraComponent->SetOrthoNearClipPlane(RequestedNearClip);
	}

	if (!Shot.bLensApplicationLogged)
	{
		Shot.bLensApplicationLogged = true;

		// The component's own axis field reaches the view only under
		// bOverrideAspectRatioAxisConstraint (CameraComponent.cpp:490-493); without it the local
		// player's resolves an unconstrained field of view (CameraStackTypes.cpp:283-284). Resolved
		// the engine's way, so the log names the axis the renderer actually uses rather than a field
		// it may never read. A constrained view reads no axis at all: its field of view is
		// horizontal at the constrained aspect (:263-272).
		const APlayerController* const PlayerController = OwningController.Get();
		const ULocalPlayer* const LocalPlayer =
			PlayerController != nullptr ? PlayerController->GetLocalPlayer() : nullptr;
		const EAspectRatioAxisConstraint EffectiveAxisConstraint = CameraComponent->bOverrideAspectRatioAxisConstraint
			? CameraComponent->AspectRatioAxisConstraint.GetValue()
			: (LocalPlayer != nullptr
				? LocalPlayer->AspectRatioAxisConstraint.GetValue()
				: EAspectRatioAxisConstraint::AspectRatio_MAX);
		const FString EffectiveAxisConstraintName = EffectiveAxisConstraint == EAspectRatioAxisConstraint::AspectRatio_MAX
			? FString(TEXT("unresolved (no local player)"))
			: StaticEnum<EAspectRatioAxisConstraint>()->GetNameStringByValue(static_cast<int64>(EffectiveAxisConstraint));
		UE_LOGF(LogPlayCheck, Log,
			"ApplyLensToStagedCamera: applied -- fov_deg=%.4f (fov_axis_constraint=%ls from %ls, which an unconstrained field of view is measured against; override_axis_constraint=%d) aspect=%.4f constrain_aspect=%d projection=%ls ortho_width_uu=%.4f near_uu=%.4f consumed_by=%ls",
			CameraComponent->FieldOfView, *EffectiveAxisConstraintName,
			CameraComponent->bOverrideAspectRatioAxisConstraint ? TEXT("the staged component") : TEXT("the local player"),
			CameraComponent->bOverrideAspectRatioAxisConstraint ? 1 : 0,
			CameraComponent->AspectRatio, CameraComponent->bConstrainAspectRatio ? 1 : 0,
			CameraComponent->ProjectionMode == ECameraProjectionMode::Orthographic
				? TEXT("orthographic") : TEXT("perspective"),
			CameraComponent->OrthoWidth, Shot.bNearClipSet ? Shot.NearClipUu : 0.0,
			// Say which of the two near-plane consumers is load-bearing THIS frame, rather than
			// only which values were written.
			CameraComponent->ProjectionMode == ECameraProjectionMode::Orthographic
				? TEXT("OrthoNearClipPlane on the component")
				: TEXT("the engine near-clipping-plane global, resolved by GetFinalPerspectiveNearClipPlane"));
	}
}

void UPlayCheckCameraDirectorSubsystem::MergeShotState(const FPlayCheckShotState& IncomingState)
{
	UWorld* const World = GetWorld();
	check(World);

	if (!bShotArmed)
	{
		// First arm: adopt the incoming state wholesale and stamp the armed world.
		Shot = IncomingState;
		Shot.ArmedWorld = World;
		bShotArmed = true;
		UE_LOGF(LogPlayCheck, Log,
			"MergeShotState: first arm -- adopted the incoming state wholesale in world '%ls' (frames=%d seconds=%.3f)",
			*World->GetName(), Shot.BudgetFrames, Shot.BudgetSeconds);
		return;
	}

	TArray<FString> GroupsTaken;
	TArray<FString> GroupsKept;

	// EVERY group merges FIELD BY FIELD, under each field's own "was this named" companion. A
	// wholesale group copy is the defect this rule exists to prevent, and it bites at two grains:
	// a neutral GROUP copied over an armed one would cancel a running orbit, and a named group with
	// unnamed FIELDS copied the caller struct's defaults over the armed anchor, anchor offset and
	// framing radius -- silently reframing a staged shot onto a different point. A group is still
	// reported as "taken" or "kept" as a whole, because that is the granularity a reader scans.
	if (IncomingState.bRigidOffsetSet)
	{
		Shot.RigidOffset = IncomingState.RigidOffset;
		Shot.bRigidOffsetSet = true;
	}
	if (IncomingState.bRigidRotationSet)
	{
		Shot.RigidRotation = IncomingState.RigidRotation;
		Shot.bRigidRotationSet = true;
	}
	const bool bRigidGroupIncoming = IncomingState.bRigidOffsetSet || IncomingState.bRigidRotationSet;
	(bRigidGroupIncoming ? GroupsTaken : GroupsKept).Add(TEXT("rigid"));

	if (IncomingState.bAnchorSet)
	{
		Shot.Anchor = IncomingState.Anchor;
		Shot.bAnchorSet = true;
	}
	if (IncomingState.bAnchorOffsetSet)
	{
		Shot.AnchorOffset = IncomingState.AnchorOffset;
		Shot.bAnchorOffsetSet = true;
	}
	if (IncomingState.bAnchorOffsetSpaceSet)
	{
		Shot.bAnchorOffsetIsWorldSpace = IncomingState.bAnchorOffsetIsWorldSpace;
		Shot.bAnchorOffsetSpaceSet = true;
	}
	if (IncomingState.bFramingRadiusSet)
	{
		Shot.FramingRadius = IncomingState.FramingRadius;
		Shot.bFramingRadiusSet = true;
	}
	const bool bFramingGroupIncoming = IncomingState.bAnchorSet || IncomingState.bAnchorOffsetSet
		|| IncomingState.bAnchorOffsetSpaceSet || IncomingState.bFramingRadiusSet;
	(bFramingGroupIncoming ? GroupsTaken : GroupsKept).Add(TEXT("framing"));

	// The radius half is load-bearing: an aim-only gimbal is this same orbit at a ZERO arc, so an
	// orbit that named only its radius is a real request and must not be refused.
	if (IncomingState.bOrbitRadiusSet)
	{
		Shot.OrbitRadius = IncomingState.OrbitRadius;
		Shot.bOrbitRadiusSet = true;
	}
	if (IncomingState.bOrbitArcSet)
	{
		Shot.OrbitTotalArcDegrees = IncomingState.OrbitTotalArcDegrees;
		Shot.bOrbitArcSet = true;
	}
	if (IncomingState.bOrbitElevationSet)
	{
		Shot.OrbitElevationDegrees = IncomingState.OrbitElevationDegrees;
		Shot.bOrbitElevationSet = true;
	}
	if (IncomingState.bOrbitAimOffsetSet)
	{
		Shot.OrbitAimOffset = IncomingState.OrbitAimOffset;
		Shot.bOrbitAimOffsetSet = true;
	}
	// Named only by the verb arming the orbit, from the staged lens; a later amendment keeps it.
	if (IncomingState.bOrbitStartBearingSet)
	{
		Shot.OrbitStartBearingDegrees = IncomingState.OrbitStartBearingDegrees;
		Shot.bOrbitStartBearingSet = true;
	}
	const bool bOrbitGroupIncoming = IncomingState.bOrbitRadiusSet || IncomingState.bOrbitArcSet
		|| IncomingState.bOrbitElevationSet || IncomingState.bOrbitAimOffsetSet
		|| IncomingState.bOrbitStartBearingSet;
	(bOrbitGroupIncoming ? GroupsTaken : GroupsKept).Add(TEXT("orbit"));

	// The lens group merges FIELD BY FIELD under each field's own "was this set" companion,
	// rather than wholesale. Copying the whole group would let a lens call that names only a
	// field of view silently drop an armed near clip plane, which is the same defect at a finer
	// grain as a neutral group cancelling a running orbit.
	const bool bLensGroupIncoming = IncomingState.bFieldOfViewSet || IncomingState.bAspectRatioSet
		|| IncomingState.bConstrainAspectRatioSet || IncomingState.bProjectionModeSet
		|| IncomingState.bOrthoWidthSet || IncomingState.bNearClipSet;
	if (bLensGroupIncoming)
	{
		if (IncomingState.bFieldOfViewSet)
		{
			Shot.FieldOfViewDegrees = IncomingState.FieldOfViewDegrees;
			Shot.bFieldOfViewSet = true;
		}
		if (IncomingState.bAspectRatioSet)
		{
			Shot.AspectRatio = IncomingState.AspectRatio;
			Shot.bAspectRatioSet = true;
		}
		if (IncomingState.bConstrainAspectRatioSet)
		{
			Shot.bConstrainAspectRatio = IncomingState.bConstrainAspectRatio;
			Shot.bConstrainAspectRatioSet = true;
		}
		if (IncomingState.bProjectionModeSet)
		{
			Shot.bProjectionIsOrthographic = IncomingState.bProjectionIsOrthographic;
			Shot.bProjectionModeSet = true;
		}
		if (IncomingState.bOrthoWidthSet)
		{
			Shot.OrthoWidthUu = IncomingState.OrthoWidthUu;
			Shot.bOrthoWidthSet = true;
		}
		if (IncomingState.bNearClipSet)
		{
			Shot.NearClipUu = IncomingState.NearClipUu;
			Shot.bNearClipSet = true;
		}
		// A changed lens earns exactly one application log line, and no more.
		Shot.bLensApplicationLogged = false;
		GroupsTaken.Add(TEXT("lens"));
	}
	else
	{
		GroupsKept.Add(TEXT("lens"));
	}

	// The ceiling bounds a SHOT, not a call: each arm is capped, but elapsed + incoming is not,
	// so re-arming near expiry would extend one shot without bound.
	//
	// Only a REAL incoming budget merges, on this clock exactly as on the frame clock below. A
	// zero merges to max(armed, elapsed + 0), which on a frames-only shot -- where the armed
	// seconds budget is the "no seconds budget" zero -- resolves to the seconds already elapsed
	// and ends the shot on its very next tick. That is the same defect as merging a zero frame
	// budget, on the other clock, and it is reachable from any track / orbit / lens call that
	// does not name a seconds budget.
	// The CLAMP to the ceiling is the other half of the same defect as merging a zero, and it is
	// reachable from any long shot: once the elapsed count has passed the ceiling -- a
	// `camera.stage frames=7200` at fixed_fps=30 runs 240 world seconds against a 120 second
	// ceiling -- clamping writes a budget SMALLER than the elapsed time, the budget-spent test is
	// immediately true and the shot tears down on its very next tick. The only line it used to emit
	// read like a harmless clamp. A budget the shot has already outrun is refused by name instead,
	// and the armed budget is left exactly as it was: a merge amends a shot, it never shortens one.
	//
	// For the same reason a budget only extends a clock the shot already runs on. The shot ends on
	// whichever clock is spent first, so a frames-only shot handed seconds=2 would gain a seconds clock
	// that ends it 2 world seconds later. A shot with no budget on either clock takes both.
	const bool bShotRunsOnSeconds = Shot.BudgetSeconds > 0.0;
	const bool bShotRunsOnFrames = Shot.BudgetFrames > 0;
	if (IncomingState.BudgetSeconds > 0.0 && !bShotRunsOnSeconds && bShotRunsOnFrames)
	{
		UE_LOGF(LogPlayCheck, Warning,
			"MergeShotState: this shot runs on a %d frame budget, not on world seconds, so the incoming %.3f second budget is ignored -- pass frames= to extend it",
			Shot.BudgetFrames, IncomingState.BudgetSeconds);
	}
	else if (IncomingState.BudgetSeconds > 0.0)
	{
		const double MergedSeconds =
			FMath::Max(Shot.BudgetSeconds, Shot.ElapsedWorldSeconds + IncomingState.BudgetSeconds);
		const double CappedSeconds = FMath::Min(MaxShotSeconds, MergedSeconds);
		if (CappedSeconds <= Shot.ElapsedWorldSeconds)
		{
			UE_LOGF(LogPlayCheck, Warning,
				"MergeShotState: this shot has already run %.3f world seconds against the %.3f second ceiling, so the incoming %.3f second budget cannot extend it -- the seconds budget is left at %.3f and the shot is NOT shortened",
				Shot.ElapsedWorldSeconds, MaxShotSeconds, IncomingState.BudgetSeconds, Shot.BudgetSeconds);
		}
		else
		{
			if (MergedSeconds > MaxShotSeconds)
			{
				UE_LOGF(LogPlayCheck, Warning,
					"MergeShotState: the merged budget of %.3f seconds exceeds the %.3f second ceiling and was clamped to it",
					MergedSeconds, MaxShotSeconds);
			}
			Shot.BudgetSeconds = CappedSeconds;
		}
	}

	// Only a real incoming budget merges. Merging a zero would resolve to frames-already-elapsed
	// and end the running shot on its very next tick. The frame clock has the identical
	// already-outrun hole as the seconds clock above -- 120 seconds at fixed_fps=120 is 14,400
	// ticks against a 7200 frame ceiling -- and refuses it the same way.
	if (IncomingState.BudgetFrames > 0 && !bShotRunsOnFrames && bShotRunsOnSeconds)
	{
		UE_LOGF(LogPlayCheck, Warning,
			"MergeShotState: this shot runs on a %.3f world second budget, not on frames, so the incoming %d frame budget is ignored -- pass seconds= to extend it",
			Shot.BudgetSeconds, IncomingState.BudgetFrames);
	}
	else if (IncomingState.BudgetFrames > 0)
	{
		const int32 MergedFrames =
			FMath::Max(Shot.BudgetFrames, Shot.FramesElapsed + IncomingState.BudgetFrames);
		const int32 CappedFrames = FMath::Min(MaxShotFrames, MergedFrames);
		if (CappedFrames <= Shot.FramesElapsed)
		{
			UE_LOGF(LogPlayCheck, Warning,
				"MergeShotState: this shot has already ticked %d frames against the %d frame ceiling, so the incoming %d frame budget cannot extend it -- the frame budget is left at %d and the shot is NOT shortened",
				Shot.FramesElapsed, MaxShotFrames, IncomingState.BudgetFrames, Shot.BudgetFrames);
		}
		else
		{
			if (MergedFrames > MaxShotFrames)
			{
				UE_LOGF(LogPlayCheck, Warning,
					"MergeShotState: the merged budget of %d frames exceeds the %d frame ceiling and was clamped to it",
					MergedFrames, MaxShotFrames);
			}
			Shot.BudgetFrames = CappedFrames;
		}
	}

	UE_LOGF(LogPlayCheck, Log,
		"MergeShotState: merged -- took [%ls] kept [%ls]; budgets now frames=%d seconds=%.3f against elapsed frames=%d seconds=%.3f, travelled arc %.3f deg preserved",
		*FString::Join(GroupsTaken, TEXT(",")), *FString::Join(GroupsKept, TEXT(",")),
		Shot.BudgetFrames, Shot.BudgetSeconds, Shot.FramesElapsed, Shot.ElapsedWorldSeconds,
		Shot.OrbitArcTravelledDegrees);
}

FTransform UPlayCheckCameraDirectorSubsystem::ResolveSubjectPose() const
{
	FTransform SubjectWorldTransform = Subject.WorldTransform;
	if (!Subject.bUseWorldTransform)
	{
		const USceneComponent* const SubjectComponent = Subject.Component.Get();
		check(SubjectComponent);
		// One virtual call resolves an actor root, a named component, a socket and a bone
		// identically (SceneComponent.h:801; SkinnedMeshComponent.h:1360).
		SubjectWorldTransform = SubjectComponent->GetSocketTransform(Subject.SocketName, RTS_World);
	}

	// Drop the subject's scale. A skeletal socket can carry one, and composing against it would
	// scale the offset -- moving the lens by an amount the caller never asked for, in units that
	// are supposed to be unconditionally Unreal centimetres.
	return FTransform(SubjectWorldTransform.GetRotation(), SubjectWorldTransform.GetLocation());
}

FVector UPlayCheckCameraDirectorSubsystem::ResolveFramingAnchor(const FTransform& SubjectPose) const
{
	// A Hold shot froze its anchor on the loss frame, and the frozen value already carries the
	// composed anchor offset. Recomputing would move the lens, which is precisely what holding
	// the last relationship means not doing.
	if (Shot.bAnchorFrozen)
	{
		return Shot.LastGoodAnchorLocation;
	}

	// ActorOrigin resolves to the subject's own socket transform location and needs no bounds
	// API at all, so it is also the correct answer for a bare world transform.
	FVector AnchorLocation = SubjectPose.GetLocation();

	if (Shot.Anchor == EPlayCheckFramingAnchor::StableBounds && !Subject.bUseWorldTransform)
	{
		const USceneComponent* const SubjectComponent = Subject.Component.Get();
		check(SubjectComponent);
		const AActor* const SubjectOwner = SubjectComponent->GetOwner();
		if (SubjectOwner != nullptr)
		{
			FVector BoundsOrigin = FVector::ZeroVector;
			FVector BoundsExtent = FVector::ZeroVector;
			SubjectOwner->GetActorBounds(/*bOnlyCollidingComponents=*/true, BoundsOrigin, BoundsExtent);

			// A degenerate extent means every component's collision is disabled -- a purely
			// decorative mesh, or an FX-only actor. Warn with a stated fallback rather than frame
			// silently on a zero extent, which would look like a correct shot of nothing. Not an
			// ensure: the subject is the caller's choice, not a fault in this code.
			//
			// The fallback is the subject's own drawn extent, the same box the in-frame test projects,
			// never the actor's render bounds: those include the actor's follow camera and its editor
			// proxies (a 2020 uu cube around a 183 uu character), which pulled the anchor toward the
			// rig and left the anchor and the in-frame box disagreeing on what the subject is.
			//
			// Said ONCE per shot. This function is reached from the transform write, the framing
			// diagnostics, the capture manager's per-captured-frame telemetry read and every status
			// poll, so an ungated warning emitted 3+ lines per tick for the whole shot -- a log an
			// agent has to read is exactly what that floods.
			if (BoundsExtent.IsNearlyZero())
			{
				const TCHAR* FallbackSource = TEXT("none");
				const FBox SubjectBounds = ComputeSubjectBounds(*SubjectComponent, FallbackSource);
				BoundsOrigin = SubjectBounds.IsValid ? SubjectBounds.GetCenter() : SubjectPose.GetLocation();
				BoundsExtent = SubjectBounds.IsValid ? SubjectBounds.GetExtent() : FVector::ZeroVector;
				if (!Shot.bDegenerateBoundsLogged)
				{
					Shot.bDegenerateBoundsLogged = true;
					UE_LOGF(LogPlayCheck, Warning,
						"ResolveFramingAnchor: actor '%ls' has no colliding components, so the stable-bounds anchor fell back to the subject's own %ls extent (the in-frame box; 'none' means the subject's origin) -- origin=%ls extent=%ls. Said once per shot.",
						*SubjectOwner->GetName(), FallbackSource, *BoundsOrigin.ToString(), *BoundsExtent.ToString());
				}
			}
			AnchorLocation = BoundsOrigin;
		}
		else
		{
			// A bare component with no owning actor has no actor-bounds path at all, so use the
			// component's own bounds and say which source was used.
			const FBoxSphereBounds ComponentBounds = SubjectComponent->Bounds;
			AnchorLocation = ComponentBounds.Origin;
			if (!Shot.bOwnerlessBoundsLogged)
			{
				Shot.bOwnerlessBoundsLogged = true;
				UE_LOGF(LogPlayCheck, Log,
					"ResolveFramingAnchor: subject component '%ls' has no owning actor, so the stable-bounds anchor came from USceneComponent::Bounds -- origin=%ls extent=%ls. Said once per shot.",
					*SubjectComponent->GetName(), *ComponentBounds.Origin.ToString(),
					*ComponentBounds.BoxExtent.ToString());
			}
		}
	}

	const FVector ComposedAnchorOffset = Shot.bAnchorOffsetIsWorldSpace
		? Shot.AnchorOffset
		: SubjectPose.GetRotation().RotateVector(Shot.AnchorOffset);
	return AnchorLocation + ComposedAnchorOffset;
}

bool UPlayCheckCameraDirectorSubsystem::IsOrbitArmed() const
{
	return Shot.OrbitRadius > 0.0;
}

void UPlayCheckCameraDirectorSubsystem::AdvanceOrbitArc(const double WorldDeltaSeconds)
{
	if (!IsOrbitArmed())
	{
		return;
	}

	// Integrated against the arc that is LEFT over the budget that is LEFT, never against the total
	// over the current budget. The old form re-derived the per-tick share from the live budget every
	// tick, so amending the budget mid-shot -- an explicitly supported operation -- overshot the
	// published TOTAL: arc=90 over frames=30, amended to frames=60 at frame 10, travelled
	// 10*(90/30) + 50*(90/60) = 105 degrees.
	const double ArcRemaining = Shot.OrbitTotalArcDegrees - Shot.OrbitArcTravelledDegrees;
	double ArcThisTick = 0.0;

	// Whichever budget is nearer to ending takes the larger share, which is what makes the arc
	// complete on the budget that actually ends the shot -- the promise OrbitSubject makes (the arc
	// is a total over the shot). The old frames-first branch won whenever a frame budget existed at
	// all and truncated the arc when the seconds budget was the one that expired.
	//
	// Both clocks finish on the last DRAWN tick, the one that spends the budget: the shot retires at the
	// top of the next. FramesElapsed and ElapsedWorldSeconds already count this tick, so the frames left
	// include it, and the seconds left are measured from before its delta.
	if (Shot.BudgetFrames > 0)
	{
		const int32 FramesRemaining = FMath::Max(1, Shot.BudgetFrames - Shot.FramesElapsed + 1);
		ArcThisTick = ArcRemaining / static_cast<double>(FramesRemaining);
	}
	if (Shot.BudgetSeconds > 0.0)
	{
		const double SecondsRemaining = FMath::Max(KINDA_SMALL_NUMBER,
			Shot.BudgetSeconds - ShotSecondsTolerance - (Shot.ElapsedWorldSeconds - WorldDeltaSeconds));
		const double ArcThisTickOnTheSecondsClock =
			ArcRemaining * FMath::Min(1.0, WorldDeltaSeconds / SecondsRemaining);
		ArcThisTick = FMath::Abs(ArcThisTickOnTheSecondsClock) > FMath::Abs(ArcThisTick)
			? ArcThisTickOnTheSecondsClock
			: ArcThisTick;
	}

	// Clamped to the requested total, in whichever direction the arc runs. Without this the
	// integration could carry the shot past the total the verb publishes even with the shares above
	// correct, because the last tick's delta is whatever the world handed it.
	Shot.OrbitArcTravelledDegrees = FMath::Clamp(Shot.OrbitArcTravelledDegrees + ArcThisTick,
		FMath::Min(0.0, Shot.OrbitTotalArcDegrees), FMath::Max(0.0, Shot.OrbitTotalArcDegrees));
}

void UPlayCheckCameraDirectorSubsystem::UpdateStagedCameraTransform()
{
	ACameraActor* const Camera = StagedCamera.Get();
	check(Camera);

	const FTransform SubjectPose = ResolveSubjectPose();
	const FVector AnchorLocation = ResolveFramingAnchor(SubjectPose);

	// Cache the last relationship resolved while the subject is still a real component, so the
	// Hold subject-loss policy freezes on the last GOOD value rather than on a default. This is
	// the one place both halves are computed, so it is the only correct place to cache them.
	if (!Subject.bUseWorldTransform)
	{
		Shot.LastGoodSubjectTransform = SubjectPose;
		Shot.LastGoodAnchorLocation = AnchorLocation;
	}

	// FOUR MODES NEED NO CODE OF THEIR OWN, and adding a verb, parameter or branch for any of
	// them would be duplication rather than capability:
	//   * AIM-ONLY GIMBAL is this same orbit at a ZERO arc against a MOVING subject -- the camera
	//     stays put in the anchor's frame while the subject travels through it.
	//   * LOCKED WORLD POSE is a bare-world-transform subject at a zero arc; nothing moves.
	//   * DOLLY and CRANE are a rigid offset whose value the caller AMENDS between arming calls,
	//     so they fall out of MergeShotState above rather than needing a primitive.
	if (IsOrbitArmed())
	{
		const double BearingDegrees = Shot.OrbitStartBearingDegrees + Shot.OrbitArcTravelledDegrees;
		const double BearingRadians = FMath::DegreesToRadians(BearingDegrees);
		const double ElevationRadians = FMath::DegreesToRadians(Shot.OrbitElevationDegrees);

		// The radius is FIXED by construction: the swung vector's length is OrbitRadius exactly,
		// for every bearing and every elevation. That is the whole point of the primitive, and it
		// is the shot a project camera with penetration avoidance makes impossible, because that
		// system pulls the lens in when its feelers meet geometry (measured: a 274 uu shot
		// collapsing to 69.3 uu).
		const double HorizontalRadius = Shot.OrbitRadius * FMath::Cos(ElevationRadians);
		const FVector OrbitOffset(
			HorizontalRadius * FMath::Cos(BearingRadians),
			HorizontalRadius * FMath::Sin(BearingRadians),
			Shot.OrbitRadius * FMath::Sin(ElevationRadians));

		// The bearing is a WORLD yaw, never the subject's or the controller's. Nothing is ever
		// written back onto either: a project that couples controller rotation to character yaw
		// is exactly what this avoids, and a 12 deg/s orbit once put 44.57 degrees of
		// unwanted turn into a run that was supposed to be straight.
		// The aim offset is composed in the look-at's own frame, so the lens keeps the same aim relative
		// to the anchor at every bearing. A zero offset -- the reflected verb, or a lens staged looking
		// straight at the subject -- takes the look-at exactly as it always has.
		const FVector OrbitCameraLocation = AnchorLocation + OrbitOffset;
		const FMatrix LookAtAnchor = FRotationMatrix::MakeFromX(AnchorLocation - OrbitCameraLocation);
		const FRotator OrbitCameraRotation = Shot.OrbitAimOffset.IsZero()
			? LookAtAnchor.Rotator()
			: (LookAtAnchor.ToQuat() * Shot.OrbitAimOffset.Quaternion()).Rotator();
		Camera->SetActorLocationAndRotation(OrbitCameraLocation, OrbitCameraRotation);
		return;
	}

	// A rigid offset cannot drift by construction, which is the direct fix for the drift a
	// project camera shows during a run cycle.
	FVector ResolvedRigidOffset = Shot.RigidOffset;
	if (Shot.FramingRadius > 0.0 && !ResolvedRigidOffset.IsNearlyZero())
	{
		// Frame the lens at the requested distance regardless of the offset's magnitude; the
		// offset then means a DIRECTION and the radius means the distance.
		ResolvedRigidOffset = ResolvedRigidOffset.GetSafeNormal() * Shot.FramingRadius;
	}

	// Compose against the subject pose exactly as a plain rigid follow does, then shift the whole
	// result onto the resolved anchor. When the anchor is the subject's own origin with no offset the
	// shift is zero and this is bit-identical to the plain rigid-offset composition.
	const FTransform ComposedTransform = FTransform(Shot.RigidRotation, ResolvedRigidOffset) * SubjectPose;
	const FVector AnchorShift = AnchorLocation - SubjectPose.GetLocation();

	Camera->SetActorLocationAndRotation(
		ComposedTransform.GetLocation() + AnchorShift, ComposedTransform.Rotator());
}

void UPlayCheckCameraDirectorSubsystem::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);

	// Every world tick, armed or not and paused or not, so an end outside the world's tick in this engine frame is known to
	// have come after its camera update.
	LastTickEngineFrame = GFrameCounter;

	if (!bShotArmed)
	{
		return;
	}

	UWorld* const World = GetWorld();

	// World IDENTITY, not a null check. A restarted Play In Editor session tears the old world
	// down and stands the new one up inside a single engine tick, so a null check never sees a
	// world-less frame in between and a shot walks straight into the replacement world -- the
	// same defect the drive loop measured and fixed the same way.
	if (World == nullptr || Shot.ArmedWorld.Get() != World)
	{
		UE_LOGF(LogPlayCheck, Warning,
			"UPlayCheckCameraDirectorSubsystem: the play world the shot was armed in was replaced after %d frames -- ending the shot",
			Shot.FramesElapsed);
		// The world the shot was armed in is gone, so everything it owned went with it.
		RestoreRecordedBaselines(TEXT("play world replaced"), /*bOwningWorldStillLive=*/false);
		return;
	}

	// A paused world's shot holds: its budget does not run and nothing below is due until play resumes.
	if (World->IsPaused())
	{
		return;
	}

	// Weak-pointer polling, every frame, for both the camera and the subject. The world's
	// actor-destroyed delegate is deliberately NOT subscribed to: polling detects destruction and
	// garbage-marking alike, it is sufficient for a per-frame diagnostic, and skipping the
	// subscription avoids both the 5.5-deprecated misspelled remover and the classic
	// un-removed-handle crash on a Play In Editor restart.
	if (!StagedCamera.IsValid())
	{
		UE_LOGF(LogPlayCheck, Warning,
			"UPlayCheckCameraDirectorSubsystem: the staged camera actor was destroyed after %d frames -- ending the shot",
			Shot.FramesElapsed);
		RestoreRecordedBaselines(TEXT("staged camera destroyed"));
		return;
	}
	// Code that calls SetViewTarget directly passes both flags StageCamera set. The shot is then not
	// what the player sees, and reporting it armed would pass off the project camera's footage as its.
	const APlayerController* const Controller = OwningController.Get();
	if (Controller != nullptr && Controller->GetViewTarget() != StagedCamera.Get())
	{
		UE_LOGF(LogPlayCheck, Warning,
			"UPlayCheckCameraDirectorSubsystem: the view target was taken by '%ls' after %d frames -- ending the shot and leaving the view there",
			*GetNameSafe(Controller->GetViewTarget()), Shot.FramesElapsed);
		// A blend away from the staged camera (SetViewTargetWithBlend, FrameActor) still reads it as the
		// outgoing view, and the teardown below destroys it; unlocked, the camera manager would then swap
		// the pawn in and start the blend from the gameplay camera. Locked, it blends from the staged
		// camera's last view.
		APlayerCameraManager* const CameraManager = Controller->PlayerCameraManager;
		if (ensure(CameraManager != nullptr) && CameraManager->PendingViewTarget.Target != nullptr
			&& CameraManager->ViewTarget.Target == StagedCamera.Get())
		{
			CameraManager->BlendParams.bLockOutgoing = true;
			UE_LOGF(LogPlayCheck, Log,
				"UPlayCheckCameraDirectorSubsystem: '%ls' is blending in from the staged camera, so the blend keeps the staged camera's last view as it goes",
				*GetNameSafe(CameraManager->PendingViewTarget.Target));
		}
		RestoreRecordedBaselines(TEXT("view target taken"));
		return;
	}
	// Two clocks. The frame budget counts ticks; the seconds budget advances on the WORLD clock,
	// not the wall clock. Under a fixed-timestep capture the two diverge by roughly 6.7x
	// (measured), and a wall-clock budget ends a shot long before the capture does,
	// leaving a static tail.
	// The previous director tick of this shot wrote a transform the measurement should have followed;
	// a world tick that skipped its actors skipped the measurement too, and says so here.
	if (Shot.FramesElapsed > 0 && LastMeasuredFrame != LastDirectorTickFrame)
	{
		++Shot.UnmeasuredTickCount;
	}

	// A budget is spent by the ticks already DRAWN, so the shot retires here, at the top of the tick after
	// its last one. The director ticks before the camera manager consumes its transform, and retiring
	// in the tick that spent the budget removed that tick's pose before it was drawn: Frames=1 filmed
	// nothing and Frames=N filmed N-1, cutting a shot budgeted to match a capture back to the gameplay
	// camera on the capture's last frame. World seconds are summed one delta at a time and land a hair
	// short of an exact budget, hence the tolerance; an accepted shot draws at least one frame, however
	// small its seconds budget. Ahead of the subject checks below, which describe a tick that will be
	// drawn and this one will not be.
	const bool bFrameBudgetSpent = Shot.BudgetFrames > 0 && Shot.FramesElapsed >= Shot.BudgetFrames;
	const bool bSecondsBudgetSpent = Shot.BudgetSeconds > 0.0 && Shot.FramesElapsed > 0
		&& Shot.ElapsedWorldSeconds >= Shot.BudgetSeconds - ShotSecondsTolerance;
	if (bFrameBudgetSpent || bSecondsBudgetSpent)
	{
		UE_LOGF(LogPlayCheck, Log,
			"UPlayCheckCameraDirectorSubsystem: shot budget spent -- frames=%d/%d world_seconds=%.3f/%.3f orbit_arc_travelled_deg=%.3f/%.3f",
			Shot.FramesElapsed, Shot.BudgetFrames, Shot.ElapsedWorldSeconds, Shot.BudgetSeconds,
			Shot.OrbitArcTravelledDegrees, Shot.OrbitTotalArcDegrees);
		RestoreRecordedBaselines(TEXT("budget spent"));
		return;
	}

	if (!Subject.bUseWorldTransform && !Subject.Component.IsValid())
	{
		// The three-way subject-loss policy, keyed on the weak pointer failing its validity poll. Hold
		// and FallbackTransform both keep filming; only End tears the shot down, and when it
		// does there is nothing left of this shot to touch.
		if (!HandleSubjectLost())
		{
			return;
		}
	}
	else
	{
		// The weak pointer answers "valid"; it does not answer "unchanged".
		RecordSubjectIdentityDrift();
	}

	const double WorldDeltaSeconds = World->GetDeltaSeconds();
	Shot.ElapsedWorldSeconds += WorldDeltaSeconds;
	++Shot.FramesElapsed;

	AdvanceOrbitArc(WorldDeltaSeconds);
	UpdateStagedCameraTransform();
	ApplyLensToStagedCamera();
	LastDirectorTickFrame = GFrameCounter;

	// The framing diagnostics are NOT recorded here: the camera manager has not consumed this
	// transform yet, so its cache still describes the previous tick while the subject has already
	// moved. OnWorldPostActorTick records them after the camera update, on every tick of an armed
	// shot. Nothing reads them, so a tripped measurement cannot shorten, fail or alter this shot.
}

bool UPlayCheckCameraDirectorSubsystem::StopShot()
{
	const bool bHadSomethingToStop = bShotArmed || bViewTargetTaken;
	RestoreRecordedBaselines(TEXT("stop requested"));
	return bHadSomethingToStop;
}

void UPlayCheckCameraDirectorSubsystem::RestoreRecordedBaselines(const TCHAR* const Reason,
	const bool bOwningWorldStillLive)
{
	if (!bShotArmed && !bViewTargetTaken)
	{
		return;
	}

	const int32 FramesHeld = Shot.FramesElapsed;
	const double WorldSecondsHeld = Shot.ElapsedWorldSeconds;

	// Where the end falls against the camera, read while the shot still holds its controller.
	const UWorld& World = GetWorldRef();
	const APlayerController* const ViewingController = OwningController.Get();
	const bool bCameraUpdateStillToCome = IsCameraUpdateStillToCome();
	const bool bCameraHeldByPause = World.IsPaused()
		&& (ViewingController == nullptr || !ViewingController->ShouldPerformFullTickWhenPaused());

	// The measurement gate belongs to the shot that set it. Left set, a shot staged later in the same
	// frame would be measured before its own director tick had placed its camera.
	LastDirectorTickFrame = MAX_uint64;
	LastMeasuredFrame = MAX_uint64;

	if (bViewTargetTaken)
	{
		APlayerController* const PlayerController = OwningController.Get();
		// Warned only where the world is still live. When it is not, the controller died WITH the
		// world and its absence is the expected outcome. Never an ensure: gameplay and scripts
		// destroy, respawn and re-possess pawns and controllers under a shot as a matter of course.
		const bool bControllerReachable = PlayerController != nullptr;
		if (!bControllerReachable && bOwningWorldStillLive)
		{
			UE_LOGF(LogPlayCheck, Warning,
				"RestoreRecordedBaselines: the controller that owned the shot is gone while its world lives, so its auto-manage flag and view target cannot be handed back (reason=%ls)",
				Reason);
		}
		if (bControllerReachable)
		{
			// The flag goes back FIRST, so the view-target restore below cannot itself be
			// re-stolen. It is restored to the value RECORDED at acquire time:
			// PlayerController.cpp:231 defaults it true, but a project may have set it false for
			// its own reasons, and clobbering that is the same class of defect as restoring a
			// time dilation to a hardcoded 1.0.
			PlayerController->bAutoManageActiveCameraTarget = bPriorAutoManageActiveCameraTarget;
			if (ensure(PlayerController->PlayerCameraManager))
			{
				PlayerController->PlayerCameraManager->bClientSimulatingViewTarget = bPriorClientSimulatingViewTarget;
			}

			// Same rule as the controller above: the prior view target belonged to the world that
			// went away, so on that path its absence is expected rather than assertable.
			AActor* const RestoredViewTarget = PriorViewTarget.Get();
			const bool bViewTargetReachable = RestoredViewTarget != nullptr;
			if (!bViewTargetReachable && bOwningWorldStillLive)
			{
				UE_LOGF(LogPlayCheck, Warning,
					"RestoreRecordedBaselines: the pre-stage view target no longer exists (a pawn that died or respawned under the shot), so the project's camera cannot be handed back (reason=%ls)",
					Reason);
			}
			// Not when another live actor took the view since: it chose where the player looks, and
			// handing back the pre-stage target would take that away again. A destroyed staged camera
			// leaves GetViewTarget on the dead camera or on the controller itself, which still hands back.
			const AActor* const LiveViewTarget = PlayerController->GetViewTarget();
			const bool bAnotherActorHoldsView = IsValid(LiveViewTarget) && LiveViewTarget != StagedCamera.Get()
				&& LiveViewTarget != PlayerController;
			if (bViewTargetReachable && !bAnotherActorHoldsView)
			{
				PlayerController->SetViewTarget(RestoredViewTarget);
			}

			UE_LOGF(LogPlayCheck, Log,
				"RestoreRecordedBaselines: handed back auto_manage=%d view_target='%ls'",
				bPriorAutoManageActiveCameraTarget ? 1 : 0,
				RestoredViewTarget != nullptr ? *RestoredViewTarget->GetName() : TEXT("none"));
		}
		else
		{
			UE_LOGF(LogPlayCheck, Log,
				"RestoreRecordedBaselines: the controller that owned the shot is gone (reason=%ls owning_world_still_live=%d), so its auto-manage flag and view target die with it -- there is nothing left to hand back to",
				Reason, bOwningWorldStillLive ? 1 : 0);
		}
	}

	ACameraActor* const Camera = StagedCamera.Get();
	if (Camera != nullptr)
	{
		const FString DestroyedCameraName = Camera->GetName();
		Camera->Destroy();
		UE_LOGF(LogPlayCheck, Log,
			"RestoreRecordedBaselines: destroyed staged camera '%ls'", *DestroyedCameraName);
	}

	// The engine near-clipping-plane global is process-wide and shared by every player's shot, so this
	// shot only releases its hold. The arbiter restores the baseline it recorded once the last holder
	// releases, and only while the live global still equals what PlayCheck applied: a restore to a
	// HARDCODED constant would clobber a project that configured its own near plane, and an UNCHECKED
	// restore would overwrite a live third-party writer mid-run. It goes in THIS function -- a second
	// release path beside it is the defect this single funnel exists to prevent.
	if (bHoldsNearClip)
	{
		FPlayCheckModule::GetNearClipArbiter().Release(*this);
		bHoldsNearClip = false;
	}

	// Keep the shot as it stood at teardown: the arc actually travelled at termination -- the one
	// number the orbit primitive exists to produce -- is readable while armed for one frame at most.
	LastCompletedShot = Shot;
	FPlayCheckShotEnd& ShotEnd = LastShotEnd.Emplace();
	ShotEnd.Reason = Reason;
	ShotEnd.Progress = MakeShotProgress();
	ShotEnd.EngineFrame = static_cast<int64>(GFrameCounter);
	ShotEnd.WorldTimeSeconds = World.GetTimeSeconds();
	ShotEnd.WallClockSeconds = FPlatformTime::Seconds();
	ShotEnd.bEndedBeforeCameraUpdate = bCameraUpdateStillToCome;
	ShotEnd.bCameraHeldByPause = bCameraHeldByPause;

	bShotArmed = false;
	bViewTargetTaken = false;
	StagedCamera.Reset();
	PriorViewTarget.Reset();
	OwningController.Reset();
	Subject = FPlayCheckCameraSubject();
	Shot = FPlayCheckShotState();

	UE_LOGF(LogPlayCheck, Log,
		"RestoreRecordedBaselines: teardown complete after %d frames / %.3f world seconds (reason=%ls, before_camera_update=%d)",
		FramesHeld, WorldSecondsHeld, Reason, ShotEnd.bEndedBeforeCameraUpdate ? 1 : 0);
	OnShotEnded().Broadcast(*this, ShotEnd);
}

FOnPlayCheckShotEnded& UPlayCheckCameraDirectorSubsystem::OnShotEnded()
{
	static FOnPlayCheckShotEnded ShotEndedDelegate;
	return ShotEndedDelegate;
}

FString UPlayCheckCameraDirectorSubsystem::GetShotDiagnostics() const
{
	// Facts only. Every key below names a measurement or a count; not one of them names a pass, a
	// score, a quality or a safety, and none may ever be added. A verdict computed from these
	// numbers would be a guess wearing a boolean's clothes -- the drive toolset shipped exactly
	// such a boolean and measuring two projects refuted the theory behind it.
	return FString::Printf(
		TEXT("{\"frames_elapsed\":%d,\"subject_id\":\"%s\",\"in_frame\":{\"measurable\":%s,\"subject_in_frame\":%s,\"subject_behind_lens\":%s,\"corners_in_frame\":%d,\"bounds_source\":\"%s\",\"subject_bounds_extent_uu\":[%.2f,%.2f,%.2f],\"pixel_box_resolved\":%s,\"pixel_lower_left\":[%.2f,%.2f],\"pixel_upper_right\":[%.2f,%.2f],\"view_rect\":[%d,%d,%d,%d],\"out_of_frame_tick_count\":%d,\"first_out_of_frame_tick\":%d,\"last_out_of_frame_tick\":%d,\"worst_corners_in_frame\":%d,\"behind_lens_tick_count\":%d,\"not_measurable_tick_count\":%d,\"unmeasured_tick_count\":%d},\"distance\":{\"measurable\":%s,\"lens_to_subject_distance_uu\":%.4f,\"lens_to_subject_bearing_deg\":%.4f,\"requested_distance_uu\":%.4f,\"requested_band_min_uu\":%.4f,\"requested_band_max_uu\":%.4f,\"distance_in_band\":%s,\"out_of_band_tick_count\":%d,\"first_out_of_band_tick\":%d,\"last_out_of_band_tick\":%d,\"worst_deviation_uu\":%.4f,\"worst_distance_uu\":%.4f},\"subject_handle\":{\"subject_valid\":%s,\"subject_identity_changed\":%s,\"subject_identity_changed_at_frame\":%d,\"change_permitted_by_policy\":%s,\"subject_lost_policy\":\"%s\",\"subject_invalid_tick_count\":%d,\"first_subject_invalid_tick\":%d,\"subject_loss_log_count\":%d}}"),
		Shot.FramesElapsed,
		*Subject.SubjectId,
		Shot.bInFrameMeasurable ? TEXT("true") : TEXT("false"),
		Shot.bSubjectInFrame ? TEXT("true") : TEXT("false"),
		Shot.bSubjectBehindLens ? TEXT("true") : TEXT("false"),
		Shot.SubjectCornersInFrame,
		Shot.SubjectBoundsSource,
		Shot.SubjectBoundsExtentUu.X, Shot.SubjectBoundsExtentUu.Y, Shot.SubjectBoundsExtentUu.Z,
		Shot.bSubjectPixelBoxResolved ? TEXT("true") : TEXT("false"),
		Shot.SubjectPixelLowerLeft.X, Shot.SubjectPixelLowerLeft.Y,
		Shot.SubjectPixelUpperRight.X, Shot.SubjectPixelUpperRight.Y,
		Shot.ConstrainedViewRect.Min.X, Shot.ConstrainedViewRect.Min.Y,
		Shot.ConstrainedViewRect.Max.X, Shot.ConstrainedViewRect.Max.Y,
		Shot.OutOfFrameTickCount, Shot.FirstOutOfFrameTick, Shot.LastOutOfFrameTick,
		Shot.WorstSubjectCornersInFrame, Shot.BehindLensTickCount, Shot.NotMeasurableTickCount,
		Shot.UnmeasuredTickCount,
		Shot.bDistanceMeasurable ? TEXT("true") : TEXT("false"),
		Shot.LensToSubjectDistanceUu, Shot.LensToSubjectBearingDegrees,
		Shot.RequestedDistanceUu, Shot.RequestedDistanceBandMinUu, Shot.RequestedDistanceBandMaxUu,
		Shot.bDistanceInBand ? TEXT("true") : TEXT("false"),
		Shot.OutOfBandTickCount, Shot.FirstOutOfBandTick, Shot.LastOutOfBandTick,
		Shot.WorstDistanceDeviationUu, Shot.WorstLensToSubjectDistanceUu,
		Shot.bSubjectValid ? TEXT("true") : TEXT("false"),
		Shot.bSubjectIdentityChanged ? TEXT("true") : TEXT("false"),
		Shot.SubjectIdentityChangedAtFrame,
		Shot.bChangePermittedByPolicy ? TEXT("true") : TEXT("false"),
		Shot.SubjectLostPolicy == EPlayCheckSubjectLostPolicy::Hold ? TEXT("hold")
			: Shot.SubjectLostPolicy == EPlayCheckSubjectLostPolicy::End ? TEXT("end")
			: TEXT("fallback"),
		Shot.SubjectInvalidTickCount, Shot.FirstSubjectInvalidTick, Shot.SubjectLossLogCount);
}

FString UPlayCheckCameraDirectorSubsystem::GetShotStatus() const
{
	const ACameraActor* const Camera = StagedCamera.Get();
	const USceneComponent* const SubjectComponent = Subject.Component.Get();
	const APlayerController* const PlayerController = OwningController.Get();
	const AActor* const PriorTarget = PriorViewTarget.Get();
	const UWorld* const World = GetWorld();

	const FVector CameraLocation = Camera != nullptr ? Camera->GetActorLocation() : FVector::ZeroVector;
	const FRotator CameraRotation = Camera != nullptr ? Camera->GetActorRotation() : FRotator::ZeroRotator;

	FVector ReportedLensLocation = FVector::ZeroVector;

	// The lens readback is taken from the camera manager's CACHED VIEW, never off the rig
	// component: a project camera component writes its mode-stack result back onto itself every
	// frame, so a component read returns last frame's output. It is computed here in C++ because
	// APlayerCameraManager::GetCameraCacheView is NOT a UFUNCTION (PlayerCameraManager.h:331) and
	// no probe can reach it from Python -- GetFOVAngle, GetCameraLocation and GetCameraRotation
	// are the only reflected accessors, and one of them serves as an independent cross-check.
	double ReportedFieldOfViewDegrees = 0.0;
	double ReportedAspectRatio = 0.0;
	bool bReportedConstrainAspectRatio = false;
	bool bReportedProjectionIsOrthographic = false;
	double ReportedOrthoWidthUu = 0.0;
	double ReportedOrthoNearUu = 0.0;
	double ReportedNearClipEffectiveUu = 0.0;
	if (PlayerController != nullptr && PlayerController->PlayerCameraManager != nullptr)
	{
		ReportedLensLocation = PlayerController->PlayerCameraManager->GetCameraLocation();

		// Qualified for the same reason as in TryReadReportedLens.
		const FMinimalViewInfo& CachedView =
			PlayerController->PlayerCameraManager->APlayerCameraManager::GetCameraCacheView();
		ReportedFieldOfViewDegrees = CachedView.FOV;
		// AspectRatio describes the frame only while the constraint is in force. Unconstrained, it
		// stays at the 16:9 class default and the renderer ignores it; the shape actually drawn is
		// framing_diagnostics.in_frame.view_rect. So the flag is published beside the ratio, read
		// from the same view.
		ReportedAspectRatio = CachedView.AspectRatio;
		bReportedConstrainAspectRatio = CachedView.bConstrainAspectRatio;
		bReportedProjectionIsOrthographic = CachedView.ProjectionMode == ECameraProjectionMode::Orthographic;
		ReportedOrthoWidthUu = CachedView.OrthoWidth;
		ReportedOrthoNearUu = CachedView.OrthoNearClipPlane;
		// The engine's OWN resolution rule applied to the ACTUAL view. Reading the global back
		// would prove only that the harness can read its own variable; this number is what
		// proves the near plane reached the renderer.
		ReportedNearClipEffectiveUu = CachedView.GetFinalPerspectiveNearClipPlane();
	}

	// The anchor is recomputed here rather than cached from the last tick, so the number a probe
	// reads is the one this frame's transform would be measured against. It needs a live subject,
	// which a shot that is not armed does not have.
	FVector AnchorLocation = FVector::ZeroVector;
	if (bShotArmed && (Subject.bUseWorldTransform || SubjectComponent != nullptr))
	{
		const FTransform SubjectPose = ResolveSubjectPose();
		AnchorLocation = ResolveFramingAnchor(SubjectPose);
	}

	// The same three framing measurements GetShotDiagnostics returns, nested below as one object
	// so camera.status prints exactly the numbers the reflected verb does and the two cannot
	// drift apart. Held in a local because the format string takes it by TCHAR*.
	const FString FramingDiagnostics = GetShotDiagnostics();

	// No shot ended yet reads as an empty subject and reason.
	const FPlayCheckShotEnd LastEnd = LastShotEnd.Get(FPlayCheckShotEnd());

	// Facts only, no verdict. The caller judges.
	return FString::Printf(
		TEXT("{\"armed\":%s,\"world\":\"%s\",\"staged_camera\":\"%s\",\"staged_camera_location_uu\":[%.3f,%.3f,%.3f],\"staged_camera_rotation_deg\":[%.3f,%.3f,%.3f],\"reported_lens_location_uu\":[%.3f,%.3f,%.3f],\"subject_id\":\"%s\",\"subject_component\":\"%s\",\"socket\":\"%s\",\"use_world_transform\":%s,\"offset_uu\":[%.3f,%.3f,%.3f],\"offset_rotation_deg\":[%.3f,%.3f,%.3f],\"frames_elapsed\":%d,\"frames_budget\":%d,\"world_seconds_elapsed\":%.3f,\"seconds_budget\":%.3f,\"anchor\":\"%s\",\"anchor_location_uu\":[%.3f,%.3f,%.3f],\"anchor_offset_uu\":[%.3f,%.3f,%.3f],\"anchor_offset_is_world_space\":%s,\"framing_radius_uu\":%.4f,\"orbit_radius_uu\":%.4f,\"orbit_arc_requested_deg\":%.4f,\"orbit_arc_travelled_deg\":%.4f,\"orbit_elevation_deg\":%.4f,\"orbit_bearing_deg\":%.4f,\"orbit_aim_offset_deg\":[%.4f,%.4f,%.4f],\"fov_deg\":%.4f,\"aspect_ratio\":%.4f,\"constrain_aspect\":%s,\"projection_is_orthographic\":%s,\"ortho_width_uu\":%.4f,\"ortho_near_uu\":%.4f,\"near_clip_effective_uu\":%.4f,\"near_clip_global_uu\":%.4f,\"near_clip_baseline_recorded\":%s,\"near_clip_prior_uu\":%.4f,\"near_clip_applied_uu\":%.4f,\"subject_lost_policy\":\"%s\",\"subject_loss_log_count\":%d,\"subject_identity_changed\":%s,\"subject_identity_changed_at_frame\":%d,\"anchor_frozen\":%s,\"last_shot\":{\"present\":%s,\"subject_id\":\"%s\",\"frames_elapsed\":%d,\"world_seconds_elapsed\":%.3f,\"orbit_radius_uu\":%.4f,\"orbit_arc_requested_deg\":%.4f,\"orbit_arc_travelled_deg\":%.4f,\"subject_loss_log_count\":%d,\"end_reason\":\"%s\"},\"framing_diagnostics\":%s,\"view_target_taken\":%s,\"prior_auto_manage\":%s,\"prior_view_target\":\"%s\"}"),
		bShotArmed ? TEXT("true") : TEXT("false"),
		World != nullptr ? *World->GetName() : TEXT(""),
		Camera != nullptr ? *Camera->GetName() : TEXT(""),
		CameraLocation.X, CameraLocation.Y, CameraLocation.Z,
		CameraRotation.Pitch, CameraRotation.Yaw, CameraRotation.Roll,
		ReportedLensLocation.X, ReportedLensLocation.Y, ReportedLensLocation.Z,
		*Subject.SubjectId,
		SubjectComponent != nullptr ? *SubjectComponent->GetName() : TEXT(""),
		*Subject.SocketName.ToString(),
		Subject.bUseWorldTransform ? TEXT("true") : TEXT("false"),
		Shot.RigidOffset.X, Shot.RigidOffset.Y, Shot.RigidOffset.Z,
		Shot.RigidRotation.Pitch, Shot.RigidRotation.Yaw, Shot.RigidRotation.Roll,
		Shot.FramesElapsed, Shot.BudgetFrames,
		Shot.ElapsedWorldSeconds, Shot.BudgetSeconds,
		Shot.Anchor == EPlayCheckFramingAnchor::StableBounds ? TEXT("bounds") : TEXT("origin"),
		AnchorLocation.X, AnchorLocation.Y, AnchorLocation.Z,
		Shot.AnchorOffset.X, Shot.AnchorOffset.Y, Shot.AnchorOffset.Z,
		Shot.bAnchorOffsetIsWorldSpace ? TEXT("true") : TEXT("false"),
		Shot.FramingRadius,
		Shot.OrbitRadius, Shot.OrbitTotalArcDegrees, Shot.OrbitArcTravelledDegrees,
		Shot.OrbitElevationDegrees, Shot.OrbitStartBearingDegrees + Shot.OrbitArcTravelledDegrees,
		Shot.OrbitAimOffset.Pitch, Shot.OrbitAimOffset.Yaw, Shot.OrbitAimOffset.Roll,
		ReportedFieldOfViewDegrees, ReportedAspectRatio,
		bReportedConstrainAspectRatio ? TEXT("true") : TEXT("false"),
		bReportedProjectionIsOrthographic ? TEXT("true") : TEXT("false"),
		ReportedOrthoWidthUu, ReportedOrthoNearUu, ReportedNearClipEffectiveUu,
		// The live global is reported as a plain FACT alongside the resolved view, because the
		// probe needs it before and after the shot to prove the near plane is handed back. It
		// is never the number that proves the near plane reached the renderer.
		static_cast<double>(GNearClippingPlane),
		bHoldsNearClip ? TEXT("true") : TEXT("false"),
		bHoldsNearClip ? static_cast<double>(FPlayCheckModule::GetNearClipArbiter().GetBaseline()) : 0.0,
		bHoldsNearClip ? static_cast<double>(FPlayCheckModule::GetNearClipArbiter().GetApplied()) : 0.0,
		Shot.SubjectLostPolicy == EPlayCheckSubjectLostPolicy::Hold ? TEXT("hold")
			: Shot.SubjectLostPolicy == EPlayCheckSubjectLostPolicy::End ? TEXT("end")
			: TEXT("fallback"),
		Shot.SubjectLossLogCount,
		Shot.bSubjectIdentityChanged ? TEXT("true") : TEXT("false"),
		Shot.SubjectIdentityChangedAtFrame,
		Shot.bAnchorFrozen ? TEXT("true") : TEXT("false"),
		LastShotEnd.IsSet() ? TEXT("true") : TEXT("false"),
		*LastEnd.Progress.SubjectId,
		LastCompletedShot.FramesElapsed, LastCompletedShot.ElapsedWorldSeconds,
		LastCompletedShot.OrbitRadius, LastCompletedShot.OrbitTotalArcDegrees,
		LastCompletedShot.OrbitArcTravelledDegrees, LastCompletedShot.SubjectLossLogCount, *LastEnd.Reason,
		*FramingDiagnostics,
		bViewTargetTaken ? TEXT("true") : TEXT("false"),
		bPriorAutoManageActiveCameraTarget ? TEXT("true") : TEXT("false"),
		PriorTarget != nullptr ? *PriorTarget->GetName() : TEXT(""));
}
