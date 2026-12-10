// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "TrackInstances/MovieSceneCameraCutViewportPreviewer.h"

#if WITH_EDITOR

#include "Camera/CameraComponent.h"
#include "Engine/PostProcessUtils.h"
#include "Evaluation/CameraCutPlaybackCapability.h"
#include "Evaluation/MovieSceneTracksEditorBridge.h"
#include "MovieSceneCommonHelpers.h"
#include "TrackInstances/MovieSceneCameraCutEditorHandler.h"

namespace UE::MovieScene
{

void FCameraCutViewportPreviewerTarget::Get(FMovieSceneEditorViewportHandle InClient, FVector& OutLocation, FRotator& OutRotation, float& OutFOV, FPostProcessSettings& OutPP, float& OutPPWeight) const
{
	if (CameraComponent)
	{
		FMinimalViewInfo CameraView;
		CameraComponent->GetCameraView(0.f, CameraView);

		OutLocation = CameraView.Location;
		OutRotation = CameraView.Rotation;
		OutFOV = CameraView.FOV;
		OutPP = CameraView.PostProcessSettings;
		OutPPWeight = CameraView.PostProcessBlendWeight;
		return;
	}

	if (CameraActor)
	{
		OutLocation = CameraActor->GetActorLocation();
		OutRotation = CameraActor->GetActorRotation();
		OutFOV = -1.f;
		OutPPWeight = 0.f;
		return;
	}

	IMovieSceneTracksEditorBridge* Bridge = GetMovieSceneTracksEditorBridge();

	if (PreAnimatedStorage)
	{
		FPreAnimatedStorageIndex StorageIndex = PreAnimatedStorage->FindStorageIndex(InClient);
		if (ensureMsgf(StorageIndex.IsValid(), TEXT("Blending camera to or from editor but can't find pre-animated viewport info!")))
		{
			FPreAnimatedCameraCutEditorState CachedValue = PreAnimatedStorage->GetCachedValue(StorageIndex);
			OutLocation = CachedValue.ViewportLocation;
			OutRotation = CachedValue.ViewportRotation;
			OutFOV = Bridge ? Bridge->GetFOVAngle(InClient) : 0.f;
			OutPPWeight = 0.f;
			return;
		}
	}

	// Provide sensible defaults even if we somehow have incorrect data.
	ensureMsgf(CameraComponent || CameraActor || PreAnimatedStorage, TEXT("Invalid viewport preview target: nothing was set!"));
	OutLocation = Bridge ? Bridge->GetViewLocation(InClient) : FVector::ZeroVector;
	OutRotation = Bridge ? Bridge->GetViewRotation(InClient) : FRotator::ZeroRotator;
	OutFOV = Bridge ? Bridge->GetViewFOV(InClient) : 0.f;
	OutPPWeight = 0.f;
}

FCameraCutViewportPreviewer::FCameraCutViewportPreviewer()
{
}

FCameraCutViewportPreviewer::~FCameraCutViewportPreviewer()
{
	if (bViewportModifiersRegistered)
	{
		ToggleViewportPreviewModifiers(false);
	}
}

void FCameraCutViewportPreviewer::ToggleViewportPreviewModifiers(bool bEnabled)
{
	IMovieSceneTracksEditorBridge* Bridge = GetMovieSceneTracksEditorBridge();
	if (Bridge == nullptr || bViewportModifiersRegistered == bEnabled)
	{
		return;
	}

	bViewportModifiersRegistered = bEnabled;

	if (bEnabled)
	{
		// We aren't registered with any viewport client, let's grab them all.
		Bridge->GetLevelViewportClients(RegisteredViewportClients);
		for (FMovieSceneEditorViewportHandle LevelVC : RegisteredViewportClients)
		{
			Bridge->RegisterViewModifier(LevelVC, this, [this](FMovieSceneEditorViewModifierParams& Params) { ModifyViewportClientView(Params); });
		}

		// Also listen to viewports changing.
		ViewportListChangedHandle = Bridge->AddLevelViewportClientListChanged([this]() { OnLevelViewportClientListChanged(); });
	}
	else
	{
		// Unregister from all the viewport clients we know of.
		for (FMovieSceneEditorViewportHandle LevelVC : RegisteredViewportClients)
		{
			Bridge->UnregisterViewModifier(LevelVC, this);
		}
		RegisteredViewportClients.Reset();

		// Stop listening to viewports changing.
		Bridge->RemoveLevelViewportClientListChanged(ViewportListChangedHandle);
		ViewportListChangedHandle.Reset();
	}
}

void FCameraCutViewportPreviewer::SetupBlend(const FCameraCutViewportPreviewerTarget& From, const FCameraCutViewportPreviewerTarget& To, float InBlendFactor)
{
	FromTarget = From;
	ToTarget = To;
	BlendFactor = InBlendFactor;
	bApplyViewModifier = true;
}

void FCameraCutViewportPreviewer::TeardownBlend()
{
	bApplyViewModifier = false;
}

void FCameraCutViewportPreviewer::ModifyViewportClientView(FMovieSceneEditorViewModifierParams& Params)
{
	if (!bApplyViewModifier)
	{
		return;
	}

	IMovieSceneTracksEditorBridge* Bridge = GetMovieSceneTracksEditorBridge();
	if (!Bridge || !Bridge->AllowsCinematicControl(Params.Viewport) || !Bridge->HasValidViewMode(Params.Viewport))
	{
		return;
	}

	FVector FromViewLocation, ToViewLocation;
	FRotator FromViewRotation, ToViewRotation;
	float FromViewFOV, ToViewFOV;
	FPostProcessSettings FromPP; FPostProcessSettings ToPP;
	float FromPPWeight, ToPPWeight;
	FMovieSceneEditorViewportHandle ViewportClient = Params.Viewport;

	FromTarget.Get(ViewportClient, FromViewLocation, FromViewRotation, FromViewFOV, FromPP, FromPPWeight);
	ToTarget.Get(ViewportClient, ToViewLocation, ToViewRotation, ToViewFOV, ToPP, ToPPWeight);

	const FVector BlendedLocation = FMath::Lerp(FromViewLocation, ToViewLocation, BlendFactor);
	const FRotator BlendedRotation = FMath::Lerp(FromViewRotation, ToViewRotation, BlendFactor);
	const float BlendedFOV = FMath::Lerp(FromViewFOV, ToViewFOV, BlendFactor);

	Params.ViewInfo.Location = BlendedLocation;
	Params.ViewInfo.Rotation = BlendedRotation;
	Params.ViewInfo.FOV = BlendedFOV;

	const bool bHasFromPP = (FromPPWeight > 0.f);
	const bool bHasToPP = (ToPPWeight > 0.f);

	if (bHasFromPP)
	{
		FPostProcessUtils::OverridePostProcessSettings(Params.ViewInfo.PostProcessSettings, FromPP);
	}
	if (bHasToPP)
	{
		FPostProcessUtils::BlendPostProcessSettings(Params.ViewInfo.PostProcessSettings, ToPP, BlendFactor);
	}

	if (bHasFromPP && !bHasToPP)
	{
		Params.ViewInfo.PostProcessBlendWeight = (1.f - BlendFactor);
	}
	else if (!bHasFromPP && bHasToPP)
	{
		Params.ViewInfo.PostProcessBlendWeight = BlendFactor;
	}
	else if (bHasFromPP && bHasToPP)
	{
		Params.ViewInfo.PostProcessBlendWeight = 1.f;
	}
}

void FCameraCutViewportPreviewer::OnLevelViewportClientListChanged()
{
	IMovieSceneTracksEditorBridge* Bridge = GetMovieSceneTracksEditorBridge();
	if (!Bridge)
	{
		return;
	}

	TArray<FMovieSceneEditorViewportHandle> CurrentViewports;
	Bridge->GetLevelViewportClients(CurrentViewports);
	TSet<FMovieSceneEditorViewportHandle> NewVCs(CurrentViewports);
	TSet<FMovieSceneEditorViewportHandle> OldVCs(RegisteredViewportClients);

	// Register our callback on the new clients, remove it from the retired clients.
	for (FMovieSceneEditorViewportHandle NewVC : NewVCs.Difference(OldVCs))
	{
		Bridge->RegisterViewModifier(NewVC, this, [this](FMovieSceneEditorViewModifierParams& Params) { ModifyViewportClientView(Params); });
	}
	for (FMovieSceneEditorViewportHandle OldVC : OldVCs.Difference(NewVCs))
	{
		Bridge->UnregisterViewModifier(OldVC, this);
	}

	RegisteredViewportClients = NewVCs.Array();
}

}  // namespace UE::MovieScene

#endif  // WITH_EDITOR

