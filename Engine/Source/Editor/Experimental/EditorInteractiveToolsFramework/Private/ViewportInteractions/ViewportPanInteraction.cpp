// Copyright Epic Games, Inc. All Rights Reserved.

#include "ViewportInteractions/ViewportPanInteraction.h"
#include "BaseBehaviors/ClickDragBehavior.h"
#include "Behaviors/ViewportClickDragBehavior.h"
#include "EditorViewportClient.h"
#include "Settings/LevelEditorViewportSettings.h"
#include "ViewportClientNavigationHelper.h"
#include "ViewportInteractions/ViewportInteractionsBehaviorSource.h"
#include "Framework/Application/SlateApplication.h"

UViewportPanInteraction::UViewportPanInteraction()
{
	ToolType = UE::Editor::ViewportInteractions::CameraDrag;

	InteractionName = TEXT("Perspective Panning");

	EnableButton(EKeys::MiddleMouseButton);
}

FInputRayHit UViewportPanInteraction::CanBeginClickDragSequence(const FInputDeviceRay& InPressPos)
{
	bool bSuccess = CanBeActivated();

	if (FEditorViewportClient* EditorViewportClient = GetEditorViewportClient())
	{
		bSuccess &= EditorViewportClient->IsPerspective();
	}

	return bSuccess ? FInputRayHit(TNumericLimits<float>::Max()) : FInputRayHit();
}

void UViewportPanInteraction::OnDragStart(const FInputDeviceRay& InDragStartPos)
{
	UE::Editor::ViewportInteractions::LOG(TEXT("PAN 1"));

	UViewportDragInteraction::OnDragStart(InDragStartPos);

	if (UViewportInteractionsBehaviorSource* BehaviorSource = GetViewportInteractionsBehaviorSource())
	{
		BehaviorSource->SetIsMouseLooking(true);
	}
}

void UViewportPanInteraction::OnDragEnd(const FInputDeviceRay& InDragEndPos)
{
	UE::Editor::ViewportInteractions::LOG(TEXT("PAN 0"));

	UViewportDragInteraction::OnDragEnd(InDragEndPos);

	if (UViewportInteractionsBehaviorSource* BehaviorSource = GetViewportInteractionsBehaviorSource())
	{
		BehaviorSource->SetIsMouseLooking(false);
	}
}

void UViewportPanInteraction::OnDragDelta(float InMouseDeltaX, float InMouseDeltaY)
{
	if (FEditorViewportClient* const EditorViewportClient = GetEditorViewportClient())
	{
		// TODO: In legacy, invert would also occur when using the trackpad - possibly need to handle this in a different way with ITF?
		const ULevelEditorViewportSettings* Settings = GetDefault<ULevelEditorViewportSettings>();
		PanCamera(*EditorViewportClient,
			InMouseDeltaX, InMouseDeltaY,
			Settings->bInvertMiddleMousePan,
			// Alt should always make the pan relative to the camera
			!IsAltDown() && Settings->bWorldSpaceVerticalPan
		);
	}
}
	
void UViewportPanInteraction::PanCamera(FEditorViewportClient& Client, float MouseDeltaX, float MouseDeltaY, bool bInvert, bool bUseWorldSpaceUp)
{
	FVector LocationDelta;

	const FRotator& ViewRotation = Client.GetViewRotation();
	if (bUseWorldSpaceUp)
	{
		const float Direction = bInvert ? 1.0f : -1.0f;
		const double YawRadians = FMath::DegreesToRadians(ViewRotation.Yaw);
		LocationDelta.X = MouseDeltaX * Direction * FMath::Sin(YawRadians);
		LocationDelta.Y = MouseDeltaX * -Direction * FMath::Cos(YawRadians);
		LocationDelta.Z = Direction * MouseDeltaY;
	}
	else
	{
		LocationDelta = FQuat(ViewRotation) * FVector( 0.0f, MouseDeltaX, -MouseDeltaY) * (bInvert ? -1.0f : 1.0f);
	}

	FVector& ViewportLocationDelta = Client.GetViewportNavigationHelper()->LocationDelta;
	ViewportLocationDelta += LocationDelta;
}

UViewportMovePanInteraction::UViewportMovePanInteraction()
{
	InteractionName = TEXT("Perspective Move/Pan");
	
	ViewportClickDragBehavior->DisableButton(EKeys::MiddleMouseButton);
	EnableButton(EKeys::LeftMouseButton);
	EnableButton(EKeys::RightMouseButton);
	
	// TODO: Make behaviors with more buttons automatically have higher priority
	ViewportClickDragBehavior->SetDefaultPriority(UE::Editor::ViewportInteractions::MULTIBUTTON_DRAG_PRIORITY);
	ViewportClickDragBehavior->SetDragConfirmedPriority(UE::Editor::ViewportInteractions::MULTIBUTTON_DRAG_CONFIRMED_PRIORITY);
}

void UViewportMovePanInteraction::OnDragDelta(float InMouseDeltaX, float InMouseDeltaY)
{
	if (FEditorViewportClient* const EditorViewportClient = GetEditorViewportClient())
	{
		PanCamera(*EditorViewportClient, InMouseDeltaX, InMouseDeltaY, /* Invert */ false, /* World Space up */ true);
	}
}

UViewportTrackpadPanInteraction::UViewportTrackpadPanInteraction()
{
	InteractionName = TEXT("Perpsective Trackpad Pan");
	
	ViewportClickDragBehavior->DisableButton(EKeys::LeftMouseButton);
	
	// TODO: Make behaviors with more buttons automatically have higher priority
	ViewportClickDragBehavior->SetDefaultPriority(UE::Editor::ViewportInteractions::DRAG_PRIORITY);
	ViewportClickDragBehavior->SetDragConfirmedPriority(UE::Editor::ViewportInteractions::DRAG_CONFIRMED_PRIORITY);
}

bool UViewportTrackpadPanInteraction::CanBeActivated(const FInputDeviceState& InInputDeviceState) const
{
	return IsEnabled() && FSlateApplication::Get().IsUsingTrackpad();	
}
