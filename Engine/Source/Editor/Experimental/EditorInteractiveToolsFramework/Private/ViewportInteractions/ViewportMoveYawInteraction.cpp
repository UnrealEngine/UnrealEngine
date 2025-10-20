// Copyright Epic Games, Inc. All Rights Reserved.

#include "ViewportInteractions/ViewportMoveYawInteraction.h"

#include "EditorModes.h"
#include "BaseBehaviors/ClickDragBehavior.h"
#include "EditorViewportClient.h"
#include "Settings/LevelEditorViewportSettings.h"
#include "ViewportClientNavigationHelper.h"
#include "ViewportInteractions/ViewportInteractionsBehaviorSource.h"

UViewportMoveYawInteraction::UViewportMoveYawInteraction()
{
	ToolType = UE::Editor::ViewportInteractions::CameraDrag;

	InteractionName = TEXT("Move-Yaw");

	EnableButton(EKeys::LeftMouseButton);
}

FInputRayHit UViewportMoveYawInteraction::CanBeginClickDragSequence(const FInputDeviceRay& InPressPos)
{
	bool bSuccess = CanBeActivated();
	if (FEditorViewportClient* EditorViewportClient = GetEditorViewportClient())
	{
		bSuccess &= EditorViewportClient->IsPerspective();
	}

	return bSuccess ? FInputRayHit(TNumericLimits<float>::Max()) : FInputRayHit();
}

void UViewportMoveYawInteraction::OnDragStart(const FInputDeviceRay& InDragStartPos)
{
	UE::Editor::ViewportInteractions::LOG(TEXT("MOVE YAW 1"));

	UViewportDragInteraction::OnDragStart(InDragStartPos);

	if (UViewportInteractionsBehaviorSource* BehaviorSource = GetViewportInteractionsBehaviorSource())
	{
		BehaviorSource->SetIsMouseLooking(true);
	}
}

void UViewportMoveYawInteraction::OnDragEnd(const FInputDeviceRay& InDragEndPos)
{
	UE::Editor::ViewportInteractions::LOG(TEXT("MOVE YAW 0"));

	UViewportDragInteraction::OnDragEnd(InDragEndPos);

	if (UViewportInteractionsBehaviorSource* BehaviorSource = GetViewportInteractionsBehaviorSource())
	{
		BehaviorSource->SetIsMouseLooking(false);
	}
}

void UViewportMoveYawInteraction::OnDragDelta(float InMouseDeltaX, float InMouseDeltaY)
{
	if (FEditorViewportClient* const EditorViewportClient = GetEditorViewportClient())
	{
		FVector LocationDelta = FVector::ZeroVector;
		FRotator RotDelta = FRotator::ZeroRotator;

		const double YawRadians = FMath::DegreesToRadians(EditorViewportClient->GetViewRotation().Yaw);
		LocationDelta.X = -InMouseDeltaY * FMath::Cos(YawRadians);
		LocationDelta.Y = -InMouseDeltaY * FMath::Sin(YawRadians);

		const ULevelEditorViewportSettings* ViewportSettings = GetDefault<ULevelEditorViewportSettings>();
		RotDelta.Yaw = InMouseDeltaX * ViewportSettings->MouseSensitivty;

		EditorViewportClient->GetViewportNavigationHelper()->LocationDelta += LocationDelta;
		EditorViewportClient->GetViewportNavigationHelper()->RotationDelta += RotDelta;
	}
}

bool UViewportMoveYawInteraction::CanBeActivated(const FInputDeviceState& InInputDeviceState) const
{
	if (const FEditorViewportClient* const EditorViewportClient = GetEditorViewportClient())
	{
		return EditorViewportClient->IsPerspective();
	}

	return false;
}

TArray<FEditorModeID> UViewportMoveYawInteraction::GetUnsupportedModes() const
{
	const TArray<FEditorModeID> UnsupportedModes = { FBuiltinEditorModes::EM_Landscape, FBuiltinEditorModes::EM_Foliage };
	return UnsupportedModes;
}
