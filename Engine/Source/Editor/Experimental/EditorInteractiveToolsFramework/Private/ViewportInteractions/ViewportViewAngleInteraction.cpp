// Copyright Epic Games, Inc. All Rights Reserved.

#include "ViewportInteractions/ViewportViewAngleInteraction.h"
#include "BaseBehaviors/ClickDragBehavior.h"
#include "EditorViewportClient.h"
#include "Settings/LevelEditorViewportSettings.h"
#include "ViewportClientNavigationHelper.h"
#include "Framework/Application/SlateApplication.h"
#include "ViewportInteractions/ViewportInteractionsBehaviorSource.h"

UViewportViewAngleInteraction::UViewportViewAngleInteraction()
{
	ToolType = UE::Editor::ViewportInteractions::CameraDrag;

	InteractionName = TEXT("View Angle");

	EnableButton(EKeys::RightMouseButton);
}

bool UViewportViewAngleInteraction::CanBeActivated(const FInputDeviceState& InInputDeviceState) const
{
	// TODO: Trackpad view angle adjustment is still driven by `FEditorViewportClient::InputGesture()`
	// Trackpad right click & drag is intended to be a pan and is handled by `UViewportTrackpadPanInteraction`
	return Super::CanBeActivated(InInputDeviceState) && !FSlateApplication::Get().IsUsingTrackpad();
}

FInputRayHit UViewportViewAngleInteraction::CanBeginClickDragSequence(const FInputDeviceRay& InPressPos)
{
	bool bSuccess = CanBeActivated();
	if (FEditorViewportClient* EditorViewportClient = GetEditorViewportClient())
	{
		bSuccess &= EditorViewportClient->IsPerspective();
	}

	return bSuccess ? FInputRayHit(TNumericLimits<float>::Max()) : FInputRayHit();
}

void UViewportViewAngleInteraction::OnDragStart(const FInputDeviceRay& InDragStartPos)
{
	UE::Editor::ViewportInteractions::LOG(TEXT("VIEW ANGLE 1"));

	UViewportDragInteraction::OnDragStart(InDragStartPos);

	if (UViewportInteractionsBehaviorSource* BehaviorSource = GetViewportInteractionsBehaviorSource())
	{
		BehaviorSource->SetIsMouseLooking(true);
	}
}

void UViewportViewAngleInteraction::OnDragEnd(const FInputDeviceRay& InDragEndPos)
{
	UE::Editor::ViewportInteractions::LOG(TEXT("VIEW ANGLE 0"));

	UViewportDragInteraction::OnDragEnd(InDragEndPos);

	if (UViewportInteractionsBehaviorSource* BehaviorSource = GetViewportInteractionsBehaviorSource())
	{
		BehaviorSource->SetIsMouseLooking(false);
	}
}

void UViewportViewAngleInteraction::OnDragDelta(float InMouseDeltaX, float InMouseDeltaY)
{
	if (FEditorViewportClient* const EditorViewportClient = GetEditorViewportClient())
	{
		// Change viewing angle

		// Inverting orbit axis is handled elsewhere
		const bool bInvertY = !EditorViewportClient->ShouldOrbitCamera()
						   && GetDefault<ULevelEditorViewportSettings>()->bInvertMouseLookYAxis;
		float Direction = bInvertY ? -1.0f : 1.0f;

		const ULevelEditorViewportSettings* ViewportSettings = GetDefault<ULevelEditorViewportSettings>();

		FRotator RotDelta;
		RotDelta.Yaw = InMouseDeltaX * ViewportSettings->MouseSensitivty;
		RotDelta.Pitch = -InMouseDeltaY * ViewportSettings->MouseSensitivty * Direction;
		RotDelta.Roll = 0.0f;

		FRotator& ViewportRotationDelta = EditorViewportClient->GetViewportNavigationHelper()->RotationDelta;
		ViewportRotationDelta += RotDelta;
	}
}
