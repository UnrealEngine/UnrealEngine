// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TrackInstances/MovieSceneCameraCutEditorHandler.h"
#include "Engine/EngineTypes.h"

#if WITH_EDITOR

#include "Camera/CameraComponent.h"
#include "Evaluation/CameraCutPlaybackCapability.h"
#include "Evaluation/MovieSceneTracksEditorBridge.h"
#include "IMovieScenePlayer.h"
#include "MovieSceneTracksSettings.h"
#include "Systems/MovieSceneMotionVectorSimulationSystem.h"
#include "TrackInstances/MovieSceneCameraCutTrackInstance.h"
#include "TrackInstances/MovieSceneCameraCutViewportPreviewer.h"

namespace UE::MovieScene
{

bool FPreAnimatedCameraCutEditorTraits::ShouldHandleViewportCameraCuts(UWorld* ViewportWorld)
{
	const bool bSupportsSimulateWorlds = GetDefault<UMovieSceneTracksSettings>()->GetPreviewCameraCutsInSimulate();

	return ViewportWorld && 
		// We can handle editor worlds, and game worlds that don't have an active player controller/pawn,
		// such as PIE/SIE where the user has "ejected" out of the player controller, as long as the user
		// hasn't opt out of that in the settings.
		(ViewportWorld->WorldType == EWorldType::Editor || 
			ViewportWorld->WorldType == EWorldType::EditorPreview ||
			(
				bSupportsSimulateWorlds &&
				ViewportWorld->WorldType == EWorldType::PIE &&
				[]() { const IMovieSceneTracksEditorBridge* Bridge = GetMovieSceneTracksEditorBridge(); return Bridge && Bridge->IsSimulatingInEditor(); }()));
}

FPreAnimatedCameraCutEditorState FPreAnimatedCameraCutEditorTraits::CachePreAnimatedValue(
		FMovieSceneEditorViewportHandle InKey)
{
	IMovieSceneTracksEditorBridge* Bridge = GetMovieSceneTracksEditorBridge();
	FPreAnimatedCameraCutEditorState CachedValue = {};
	if (Bridge)
	{
		CachedValue.ViewportLocation = Bridge->GetViewLocation(InKey);
		CachedValue.ViewportRotation = Bridge->GetViewRotation(InKey);
	}
	return CachedValue;
}

void FPreAnimatedCameraCutEditorTraits::RestorePreAnimatedValue(
		FMovieSceneEditorViewportHandle InKey,
		const FPreAnimatedCameraCutEditorState& CachedValue,
		const FRestoreStateParams& Params)
{
	IMovieSceneTracksEditorBridge* Bridge = GetMovieSceneTracksEditorBridge();
	if (!Bridge || !InKey)
	{
		return;
	}

	// Check that our pointer is still valid by searching it in active viewports,
	// in case the user removed that viewport since we cached the pre-animated state.
	TArray<FMovieSceneEditorViewportHandle> Viewports;
	Bridge->GetLevelViewportClients(Viewports);
	if (Viewports.Find(InKey) == INDEX_NONE)
	{
		return;
	}

	// Check that we have an editor viewport.
	if (!ShouldHandleViewportCameraCuts(Bridge->GetViewportWorld(InKey)))
	{
		return;
	}

	// If the viewport wasn't locked to cinematics anyway, don't mess it up.
	// However, we don't call `IsLockedToCinematics` because we want to also consider the case
	// of a camera actor that is PendingKill after having been unspawned by sequencer in the
	// current update.
	if (Bridge->IsCinematicActorLockExplicitlyNull(InKey))
	{
		return;
	}

	// Restore pre-animated viewport position if needed. Then disable cinematic lock either way.
	FInstanceRegistry* InstanceRegistry = Params.Linker->GetInstanceRegistry();
	const FSequenceInstance& TerminalInstance = InstanceRegistry->GetInstance(Params.TerminalInstanceHandle);
	FCameraCutPlaybackCapabilityCompatibilityWrapper Wrapper(TerminalInstance);
	if (Wrapper.ShouldRestoreEditorViewports())
	{
		Bridge->SetViewLocation(InKey, CachedValue.ViewportLocation);
		Bridge->SetViewRotation(InKey, CachedValue.ViewportRotation);
		Bridge->SetViewFOV(InKey, Bridge->GetFOVAngle(InKey));
	}

	Bridge->SetCinematicActorLock(InKey, nullptr);
	Bridge->SetLockedCameraView(InKey, false);
	Bridge->RemoveCameraRoll(InKey);
	Bridge->UpdateViewForLockedActor(InKey);
	Bridge->Invalidate(InKey);
}

TAutoRegisterPreAnimatedStorageID<FPreAnimatedCameraCutEditorStorage> FPreAnimatedCameraCutEditorStorage::StorageID;

void FCameraCutEditorHandler::CachePreAnimatedValue(
		UMovieSceneEntitySystemLinker* Linker,
		const FSequenceInstance& SequenceInstance)
{
	IMovieSceneTracksEditorBridge* Bridge = GetMovieSceneTracksEditorBridge();
	if (!Bridge)
	{
		return;
	}

	UObject* PlaybackContext = SequenceInstance.GetSharedPlaybackState()->GetPlaybackContext();
	UWorld* ContextWorld = PlaybackContext ? PlaybackContext->GetWorld() : nullptr;

	// Only handle editor world/viewports.
	if (!FPreAnimatedCameraCutEditorTraits::ShouldHandleViewportCameraCuts(ContextWorld))
	{
		return;
	}

	TSharedPtr<FPreAnimatedCameraCutEditorStorage> PreAnimatedStorage = Linker->PreAnimatedState.GetOrCreateStorage<FPreAnimatedCameraCutEditorStorage>();

	TArray<FMovieSceneEditorViewportHandle> Viewports;
	Bridge->GetLevelViewportClients(Viewports);
	for (FMovieSceneEditorViewportHandle LevelVC : Viewports)
	{
		// Only handle the viewports that are tied to our playback context.
		if (!LevelVC || Bridge->GetViewportWorld(LevelVC) != ContextWorld)
		{
			continue;
		}

		PreAnimatedStorage->CachePreAnimatedValue(
				LevelVC,
				[](FMovieSceneEditorViewportHandle InKey) { return FPreAnimatedCameraCutEditorTraits::CachePreAnimatedValue(InKey); },
				EPreAnimatedCaptureSourceTracking::AlwaysCache);
	}
}

void FCameraCutEditorHandler::ForcePreAnimatedValueOperation(
		UMovieSceneEntitySystemLinker* Linker,
		const FSequenceInstance& SequenceInstance,
		EForcedCameraCutPreAnimatedStorageOperation Operation)
{
	IMovieSceneTracksEditorBridge* Bridge = GetMovieSceneTracksEditorBridge();
	if (!Bridge)
	{
		return;
	}

	TGuardValue<FEntityManager*> EntityManagerForDebugging(GEntityManagerForDebuggingVisualizers, &Linker->EntityManager);

	UObject* PlaybackContext = SequenceInstance.GetSharedPlaybackState()->GetPlaybackContext();
	UWorld* ContextWorld = PlaybackContext ? PlaybackContext->GetWorld() : nullptr;

	// Only handle editor world/viewports.
	if (!FPreAnimatedCameraCutEditorTraits::ShouldHandleViewportCameraCuts(ContextWorld))
	{
		return;
	}

	TSharedPtr<FPreAnimatedCameraCutEditorStorage> PreAnimatedStorage = Linker->PreAnimatedState.GetOrCreateStorage<FPreAnimatedCameraCutEditorStorage>();

	TArray<FMovieSceneEditorViewportHandle> Viewports;
	Bridge->GetLevelViewportClients(Viewports);
	for (FMovieSceneEditorViewportHandle LevelVC : Viewports)
	{
		// Only handle the viewports that are tied to our playback context.
		if (!LevelVC || Bridge->GetViewportWorld(LevelVC) != ContextWorld)
		{
			continue;
		}

		FPreAnimatedStorageIndex StorageIndex = PreAnimatedStorage->FindStorageIndex(LevelVC);
		if (StorageIndex.IsValid())
		{
			switch (Operation)
			{
				case EForcedCameraCutPreAnimatedStorageOperation::Cache:
					{
						PreAnimatedStorage->DiscardPreAnimatedStateStorage(StorageIndex, EPreAnimatedStorageRequirement::Transient);
						PreAnimatedStorage->DiscardPreAnimatedStateStorage(StorageIndex, EPreAnimatedStorageRequirement::Persistent);
						PreAnimatedStorage->CachePreAnimatedValue(
								LevelVC,
								[](FMovieSceneEditorViewportHandle InKey) { return FPreAnimatedCameraCutEditorTraits::CachePreAnimatedValue(InKey); },
								EPreAnimatedCaptureSourceTracking::AlwaysCache);
					}
					break;
				case EForcedCameraCutPreAnimatedStorageOperation::Restore:
					{
						FRestoreStateParams Params;
						Params.Linker = Linker;
						Params.TerminalInstanceHandle = SequenceInstance.GetRootInstanceHandle();
						PreAnimatedStorage->RestorePreAnimatedStateStorage(StorageIndex, EPreAnimatedStorageRequirement::Transient, EPreAnimatedStorageRequirement::Persistent, Params);
					}
					break;
				case EForcedCameraCutPreAnimatedStorageOperation::Discard:
					{
						Linker->PreAnimatedState.DiscardStateForStorage(FPreAnimatedCameraCutEditorStorage::StorageID, StorageIndex);
					}
					break;
			}
		}
	}
}

FCameraCutEditorHandler::FCameraCutEditorHandler(
		UMovieSceneEntitySystemLinker* InLinker,
		const FSequenceInstance& InSequenceInstance,
		FCameraCutViewportPreviewer& InViewportPreviewer)
	: Linker(InLinker)
	, SequenceInstance(InSequenceInstance)
	, ViewportPreviewer(InViewportPreviewer)
{
}

void FCameraCutEditorHandler::SetCameraCut(
		UObject* CameraObject, 
		const FMovieSceneCameraCutParams& CameraCutParams)
{
	IMovieSceneTracksEditorBridge* Bridge = GetMovieSceneTracksEditorBridge();
	if (!Bridge)
	{
		return;
	}

	UObject* PlaybackContext = SequenceInstance.GetSharedPlaybackState()->GetPlaybackContext();
	UWorld* ContextWorld = PlaybackContext ? PlaybackContext->GetWorld() : nullptr;

	// Only handle editor world/viewports.
	if (!FPreAnimatedCameraCutEditorTraits::ShouldHandleViewportCameraCuts(ContextWorld))
	{
		return;
	}

	FCameraCutPlaybackCapabilityCompatibilityWrapper Wrapper(SequenceInstance);

	// If we don't want to update camera cuts, let's remember it and release the viewports
	// in case they were still locked to cinematics.
	const bool bPreviewCameraCuts = Wrapper.ShouldUpdateCameraCut();

	// Make sure our viewport modifiers are correctly registered/unregistered.
	ViewportPreviewer.ToggleViewportPreviewModifiers(bPreviewCameraCuts);

	AActor* CameraActor = Cast<AActor>(CameraObject);
	AActor* UnlockIfCameraActor = Cast<AActor>(CameraCutParams.UnlockIfCameraObject);
	UCameraComponent* CameraComponent = MovieSceneHelpers::CameraComponentFromRuntimeObject(CameraObject);

	TArray<FMovieSceneEditorViewportHandle> Viewports;
	Bridge->GetLevelViewportClients(Viewports);
	for (FMovieSceneEditorViewportHandle LevelVC : Viewports)
	{
		// Only handle the viewports that are tied to our playback context.
		if (!LevelVC || Bridge->GetViewportWorld(LevelVC) != ContextWorld)
		{
			continue;
		}

		if (!bPreviewCameraCuts || !Bridge->AllowsCinematicControl(LevelVC))
		{
			ReleaseCameraCutForViewport(LevelVC);
			continue;
		}

		if (CameraActor == nullptr &&
				UnlockIfCameraActor != nullptr &&
				!Bridge->IsLockedToActor(LevelVC, UnlockIfCameraActor))
		{
			continue;
		}

		SetCameraCutForViewport(LevelVC, CameraActor, CameraComponent, CameraCutParams);
	}

	// Trigger any callback.
	FOnCameraCutUpdatedParams CameraCutUpdatedParams;
	CameraCutUpdatedParams.ViewTarget = CameraActor;
	CameraCutUpdatedParams.ViewTargetCamera = CameraComponent;
	CameraCutUpdatedParams.bIsJumpCut = true;
	Wrapper.OnCameraCutUpdated(CameraCutUpdatedParams);
}

void FCameraCutEditorHandler::SetCameraCutForViewport(
		FMovieSceneEditorViewportHandle ViewportClient,
		AActor* CameraActor,
		UCameraComponent* CameraComponent,
		const FMovieSceneCameraCutParams& CameraCutParams)
{
	IMovieSceneTracksEditorBridge* Bridge = GetMovieSceneTracksEditorBridge();
	if (!Bridge)
	{
		return;
	}

	FVector ViewLocation = Bridge->GetViewLocation(ViewportClient);
	FRotator ViewRotation = Bridge->GetViewRotation(ViewportClient);
	float ViewFOV = Bridge->GetViewFOV(ViewportClient);
	bool bCameraHasBeenCut = CameraCutParams.bJumpCut;

	TSharedPtr<FPreAnimatedCameraCutEditorStorage> PreAnimatedStorage = Linker->PreAnimatedState.GetOrCreateStorage(
			FPreAnimatedCameraCutEditorStorage::StorageID);

	// If that viewport wasn't locked to cinematics, see if we need to re-cache pre-animated state.
	// This is necessary if the user released control with the camera button on the camera cut track.
	// (see ReleaseCameraCutForViewport)
	//
	// Note that storage index can be invalid here if we never cached any pre-animated state, which
	// is possible if the option to restore viewports on unlock is off.
	if (!Bridge->IsLockedToCinematic(ViewportClient))
	{
		FPreAnimatedStorageIndex StorageIndex = PreAnimatedStorage->FindStorageIndex(ViewportClient);
		if (!StorageIndex.IsValid())
		{
			PreAnimatedStorage->CachePreAnimatedValue(
					ViewportClient,
					[](FMovieSceneEditorViewportHandle InKey) { return FPreAnimatedCameraCutEditorTraits::CachePreAnimatedValue(InKey); },
					EPreAnimatedCaptureSourceTracking::AlwaysCache);
		}
	}

	if (CameraActor)
	{
		// When possible, let's get values from the camera components instead of the actor itself.
		ViewLocation = CameraComponent ? CameraComponent->GetComponentLocation() : CameraActor->GetActorLocation();
		ViewRotation = CameraComponent ? CameraComponent->GetComponentRotation() : CameraActor->GetActorRotation();
		ViewFOV = CameraComponent ? CameraComponent->FieldOfView : Bridge->GetFOVAngle(ViewportClient);
		bCameraHasBeenCut = bCameraHasBeenCut || !Bridge->IsLockedToActor(ViewportClient, CameraActor);
	}
	else
	{
		// If CameraActor is null, we are releasing camera control. This can happen here instead of
		// inside pre-animated state if we are *blending* out of the cinematic. In this case, let's
		// restore the pre-animated viewport location ourselves and enable blending.
		FPreAnimatedStorageIndex StorageIndex = PreAnimatedStorage->FindStorageIndex(ViewportClient);
		if (StorageIndex.IsValid())
		{
			FPreAnimatedCameraCutEditorState CachedValue = PreAnimatedStorage->GetCachedValue(StorageIndex);
			ViewLocation = CachedValue.ViewportLocation;
			ViewRotation = CachedValue.ViewportRotation;
			ViewFOV = Bridge->GetFOVAngle(ViewportClient);
		}
	}

	// Set viewport properties.
	Bridge->SetViewLocation(ViewportClient, ViewLocation);
	Bridge->SetViewRotation(ViewportClient, ViewRotation);
	Bridge->SetViewFOV(ViewportClient, ViewFOV);

	if (bCameraHasBeenCut)
	{
		Bridge->SetIsCameraCut(ViewportClient);

		if (UMovieSceneMotionVectorSimulationSystem* MotionVectorSim = Linker->FindSystem<UMovieSceneMotionVectorSimulationSystem>())
		{
			MotionVectorSim->SimulateAllTransforms();
		}
	}

	// Set the actor lock.
	Bridge->SetCinematicActorLock(ViewportClient, CameraActor);
	Bridge->SetActorLock(ViewportClient, nullptr);
	Bridge->SetLockedCameraView(ViewportClient, CameraActor != nullptr);
	Bridge->RemoveCameraRoll(ViewportClient);

	// Deal with extra camera properties.
	if (CameraComponent)
	{
		if (bCameraHasBeenCut)
		{
			// tell the camera we cut
			CameraComponent->NotifyCameraCut();
		}

		// enforce aspect ratio.
		if (CameraComponent->AspectRatio == 0)
		{
			Bridge->SetAspectRatio(ViewportClient, 1.7f);
		}
		else
		{
			Bridge->SetAspectRatio(ViewportClient, CameraComponent->AspectRatio);
		}

		// enforce viewport type.
		if (CameraComponent->ProjectionMode == ECameraProjectionMode::Type::Perspective)
		{
			Bridge->EnsurePerspectiveViewportType(ViewportClient);
		}

		// If there are selected actors, invalidate the viewports hit proxies, otherwise they won't be selectable afterwards
		if (Bridge->HasSelectedActors())
		{
			Bridge->InvalidateHitProxy(ViewportClient);
		}
	}

	// Setup blending preview.
	const bool bIsBlending = (
			(CameraCutParams.bCanBlend) &&
			(CameraCutParams.BlendTime > 0.f) &&
			(CameraCutParams.PreviewBlendFactor < 1.f - SMALL_NUMBER));
	if (bIsBlending)
	{
		AActor* PreviousCameraActor = Cast<AActor>(CameraCutParams.PreviousCameraObject);
		UCameraComponent* PreviousCameraComponent = MovieSceneHelpers::CameraComponentFromRuntimeObject(CameraCutParams.PreviousCameraObject);

		FCameraCutViewportPreviewerTarget FromPreviewTarget;
		if (PreviousCameraActor)
		{
			FromPreviewTarget.CameraActor = PreviousCameraActor;
			FromPreviewTarget.CameraComponent = PreviousCameraComponent;
		}
		else
		{
			// We have no "from" camera, so let's blend from the original viewport position.
			FromPreviewTarget.PreAnimatedStorage = PreAnimatedStorage;
		}

		FCameraCutViewportPreviewerTarget ToPreviewTarget;
		if (CameraActor)
		{
			ToPreviewTarget.CameraActor = CameraActor;
			ToPreviewTarget.CameraComponent = CameraComponent;
		}
		else
		{
			// We have no "to" camera, so let's blend back to the original viewport position.
			ToPreviewTarget.PreAnimatedStorage = PreAnimatedStorage;
		}

		ViewportPreviewer.SetupBlend(FromPreviewTarget, ToPreviewTarget, CameraCutParams.PreviewBlendFactor);
	}
	else
	{
		ViewportPreviewer.TeardownBlend();
	}

	// Update ControllingActorViewInfo, so it is in sync with the updated viewport
	Bridge->UpdateViewForLockedActor(ViewportClient);
	Bridge->Invalidate(ViewportClient);
}

void FCameraCutEditorHandler::ReleaseCameraCutForViewport(
		FMovieSceneEditorViewportHandle ViewportClient)
{
	IMovieSceneTracksEditorBridge* Bridge = GetMovieSceneTracksEditorBridge();
	if (!Bridge)
	{
		return;
	}

	// If the viewport was already released, we have nothing to do.
	if (!Bridge->IsLockedToCinematic(ViewportClient))
	{
		return;
	}

	// Restore the viewport to its pre-animated state.
	//
	// Note that PreAnimatedStorage can be null here if we never cached any pre-animated state, which
	// is possible if the option to restore viewports on unlock is off.
	FPreAnimatedStorageIndex StorageIndex;
	TSharedPtr<FPreAnimatedCameraCutEditorStorage> PreAnimatedStorage = Linker->PreAnimatedState.FindStorage(FPreAnimatedCameraCutEditorStorage::StorageID);
	if (PreAnimatedStorage.IsValid())
	{
		StorageIndex = PreAnimatedStorage->FindStorageIndex(ViewportClient);
	}
	if (StorageIndex.IsValid())
	{
		FPreAnimatedCameraCutEditorState CachedValue = PreAnimatedStorage->GetCachedValue(StorageIndex);
		Bridge->SetViewLocation(ViewportClient, CachedValue.ViewportLocation);
		Bridge->SetViewRotation(ViewportClient, CachedValue.ViewportRotation);
		Bridge->SetViewFOV(ViewportClient, Bridge->GetFOVAngle(ViewportClient));
	}

	// Actually release control.
	Bridge->SetCinematicActorLock(ViewportClient, nullptr);
	Bridge->SetLockedCameraView(ViewportClient, false);
	Bridge->RemoveCameraRoll(ViewportClient);
	Bridge->UpdateViewForLockedActor(ViewportClient);
	Bridge->Invalidate(ViewportClient);
}

}  // namespace UE::MovieScene
 
#endif  // WITH_EDITOR

