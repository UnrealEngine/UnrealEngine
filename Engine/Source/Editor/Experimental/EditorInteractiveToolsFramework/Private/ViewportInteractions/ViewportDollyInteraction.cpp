// Copyright Epic Games, Inc. All Rights Reserved.

#include "ViewportInteractions/ViewportDollyInteraction.h"

#include "ViewportClientNavigationHelper.h"
#include "ViewportInteractions/ViewportInteractionsBehaviorSource.h"
#include "Settings/LevelEditorViewportSettings.h"
#include "EditorViewportClient.h"

UViewportDollyInteraction::UViewportDollyInteraction()
{
	ToolType = UE::Editor::ViewportInteractions::CameraDrag;

	InteractionName = TEXT("Perspective Dolly");
	
	// TODO: Make behaviors with more buttons automatically have higher priority
	ViewportClickDragBehavior->SetDefaultPriority(UE::Editor::ViewportInteractions::MULTIBUTTON_DRAG_PRIORITY);
	ViewportClickDragBehavior->SetDragConfirmedPriority(UE::Editor::ViewportInteractions::MULTIBUTTON_DRAG_CONFIRMED_PRIORITY);

	EnableButton(EKeys::RightMouseButton);
}

FInputRayHit UViewportDollyInteraction::CanBeginClickDragSequence(const FInputDeviceRay& InPressPos)
{
	return FInputRayHit(TNumericLimits<float>::Max());
}

bool UViewportDollyInteraction::CanBeActivated(const FInputDeviceState& InInputDeviceState) const
{
	if (IsEnabled() && InInputDeviceState.bAltKeyDown)
	{
		if (FEditorViewportClient* Client = GetEditorViewportClient())
		{
			return Client->IsPerspective();
		}
	}
	return false;
}

void UViewportDollyInteraction::OnDragStart(const FInputDeviceRay& InDragStartPos)
{
	UViewportDragInteraction::OnDragStart(InDragStartPos);
	
	if (UViewportInteractionsBehaviorSource* BehaviorSource = GetViewportInteractionsBehaviorSource())
	{
		BehaviorSource->SetIsMouseLooking(true);
	}
}

void UViewportDollyInteraction::OnDragEnd(const FInputDeviceRay& InDragEndPos)
{
	UViewportDragInteraction::OnDragEnd(InDragEndPos);
	
	if (UViewportInteractionsBehaviorSource* BehaviorSource = GetViewportInteractionsBehaviorSource())
	{
		BehaviorSource->SetIsMouseLooking(false);
	}
}

void UViewportDollyInteraction::OnDragDelta(float InMouseDeltaX, float InMouseDeltaY)
{
	if (FEditorViewportClient* Client = GetEditorViewportClient())
	{
		if (FViewportClientNavigationHelper* Helper = Client->GetViewportNavigationHelper())
		{
			const ULevelEditorViewportSettings* Settings = GetDefault<ULevelEditorViewportSettings>(); 
			const float Direction = Settings->bInvertRightMouseDollyYAxis ? -1.0f : 1.0f;
			// TODO: Switch to using Settings->MouseSensitivty?
			Helper->OrbitDelta.Z += (InMouseDeltaX + InMouseDeltaY * Direction);
		}
	}
}
