// Copyright Epic Games, Inc. All Rights Reserved.

#include "ViewportInteractions/ViewportOrbitInteraction.h"
#include "BaseBehaviors/ClickDragBehavior.h"
#include "EditorViewportClient.h"
#include "ViewportClientNavigationHelper.h"
#include "Behaviors/ViewportClickDragBehavior.h"
#include "Settings/LevelEditorViewportSettings.h"
#include "ViewportInteractions/ViewportInteractionsBehaviorSource.h"

UViewportOrbitInteraction::UViewportOrbitInteraction()
{
	ToolType = UE::Editor::ViewportInteractions::Orbit;

	InteractionName = TEXT("Orbit");
	
	// TODO: Make behaviors with more buttons automatically have higher priority
	ViewportClickDragBehavior->SetDefaultPriority(UE::Editor::ViewportInteractions::MULTIBUTTON_DRAG_PRIORITY);
	ViewportClickDragBehavior->SetDragConfirmedPriority(UE::Editor::ViewportInteractions::MULTIBUTTON_DRAG_CONFIRMED_PRIORITY);

	EnableButton(EKeys::LeftMouseButton);
}

FInputRayHit UViewportOrbitInteraction::CanBeginClickDragSequence(const FInputDeviceRay& InPressPos)
{
	if (CanBeActivated())
	{
		if (FEditorViewportClient* EditorViewportClient = GetEditorViewportClient())
		{
			return EditorViewportClient->IsPerspective() ? FInputRayHit(TNumericLimits<float>::Max()) : FInputRayHit();
		}
	}

	return FInputRayHit();
}

void UViewportOrbitInteraction::OnDragStart(const FInputDeviceRay& InDragStartPos)
{
	UE::Editor::ViewportInteractions::LOG(TEXT("ORBIT 1"));

	if (UViewportInteractionsBehaviorSource* BehaviorSource = GetViewportInteractionsBehaviorSource())
	{
		BehaviorSource->SetIsMouseLooking(true);
	}

	UViewportDragInteraction::OnDragStart(InDragStartPos);
}

void UViewportOrbitInteraction::OnDragEnd(const FInputDeviceRay& InDragEndPos)
{
	UE::Editor::ViewportInteractions::LOG(TEXT("ORBIT 0"));

	if (UViewportInteractionsBehaviorSource* BehaviorSource = GetViewportInteractionsBehaviorSource())
	{
		BehaviorSource->SetIsMouseLooking(false);
	}

	UViewportDragInteraction::OnDragEnd(InDragEndPos);
}

void UViewportOrbitInteraction::OnDragDelta(float InMouseDeltaX, float InMouseDeltaY)
{
	if (FEditorViewportClient* const EditorViewportClient = GetEditorViewportClient())
	{
		const ULevelEditorViewportSettings* ViewportSettings = GetDefault<ULevelEditorViewportSettings>();
		const float Direction = ViewportSettings->bInvertOrbitYAxis ? -1.0f : 1.0f;

		// Change the viewing angle
		FVector OrbitDelta = FVector::ZeroVector;
		OrbitDelta.X = InMouseDeltaX * ViewportSettings->MouseSensitivty;
		OrbitDelta.Y = -InMouseDeltaY * ViewportSettings->MouseSensitivty * Direction;
	
		EditorViewportClient->GetViewportNavigationHelper()->OrbitDelta += OrbitDelta;
	}
}

bool UViewportOrbitInteraction::CanBeActivated(const FInputDeviceState& InInputDeviceState) const
{
	return IsEnabled() && IsAltDown();
}
