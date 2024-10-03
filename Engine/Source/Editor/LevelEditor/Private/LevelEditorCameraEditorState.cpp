// Copyright Epic Games, Inc. All Rights Reserved.

#include "LevelEditorCameraEditorState.h"
#include "LevelEditorInternalTools.h"
#include "LevelEditorViewport.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(LevelEditorCameraEditorState)

#define LOCTEXT_NAMESPACE "LevelEditorCameraEditorState"

ULevelEditorCameraEditorState::ULevelEditorCameraEditorState(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
	, CameraFOVAngle(90.0f)
{
}

FText ULevelEditorCameraEditorState::GetCategoryText() const
{
	return FText(LOCTEXT("LevelEditorCameraEditorStateCategoryText", "Camera"));
}

bool ULevelEditorCameraEditorState::CaptureState()
{
	TSharedPtr<SLevelViewport> LevelViewport = InternalEditorLevelLibrary::GetActiveLevelViewport();
	if (LevelViewport.IsValid())
	{
		const FLevelEditorViewportClient& LevelViewportClient = LevelViewport->GetLevelViewportClient();
		CameraLocation = LevelViewportClient.GetViewLocation();
		CameraRotation = LevelViewportClient.GetViewRotation();
		CameraFOVAngle = LevelViewportClient.FOVAngle;
		return true;
	}
	else
	{
		return false;
	}
}

bool ULevelEditorCameraEditorState::RestoreState() const
{
	// Set all level editing cameras to this bookmark
	for (FLevelEditorViewportClient* LevelVC : GEditor->GetLevelViewportClients())
	{
		LevelVC->SetViewLocation(CameraLocation);
		if (!LevelVC->IsOrtho())
		{
			LevelVC->SetViewRotation(CameraRotation);
		}

		LevelVC->FOVAngle = CameraFOVAngle;
		LevelVC->ViewFOV = CameraFOVAngle;
		LevelVC->Invalidate();

		FEditorDelegates::OnEditorCameraMoved.Broadcast(CameraLocation, CameraRotation, LevelVC->ViewportType, LevelVC->ViewIndex);
	}

	return true;
}

#undef LOCTEXT_NAMESPACE
