// Copyright Epic Games, Inc. All Rights Reserved.

#include "ViewportInteractions/ViewportPanInteraction.h"
#include "BaseBehaviors/ClickDragBehavior.h"
#include "Behaviors/ViewportClickDragBehavior.h"
#include "EditorViewportClient.h"
#include "Settings/LevelEditorViewportSettings.h"
#include "ViewportClientNavigationHelper.h"
#include "ViewportInteractions/ViewportInteractionsBehaviorSource.h"

UViewportPanInteraction::UViewportPanInteraction()
{
	ToolType = UE::Editor::ViewportInteractions::CameraDrag;

	InteractionName = TEXT("Perspective Panning");

	EnableButton(EKeys::MiddleMouseButton);

	// LMB + RMB + Drag to Pan
	ULocalViewportClickDragBehavior* MultiButtonClickDragBehavior = NewObject<ULocalViewportClickDragBehavior>();
	MultiButtonClickDragBehavior->Initialize();
	MultiButtonClickDragBehavior->EnableButton(EKeys::LeftMouseButton);
	MultiButtonClickDragBehavior->EnableButton(EKeys::RightMouseButton);
	MultiButtonClickDragBehavior->SetRequireAllButtons(true);
	MultiButtonClickDragBehavior->SetTriggerMode(UViewportClickDragBehavior::ETriggerMode::Down);
	MultiButtonClickDragBehavior->SetModifierMode(UViewportClickDragBehavior::EModifierMode::Continuous);

	MultiButtonClickDragBehavior->CanBeginClickDragFunc = [this](const FInputDeviceRay& InPressPos)
	{
		bool bSuccess = CanBeActivated();
		if (FEditorViewportClient* EditorViewportClient = GetEditorViewportClient())
		{
			bSuccess &= EditorViewportClient->IsPerspective();
		}

		return bSuccess ? FInputRayHit(TNumericLimits<float>::Max()) : FInputRayHit();
	};

	MultiButtonClickDragBehavior->OnDragStartFunc = [this](const FInputDeviceRay& InDragStartPos)
	{
		OnDragStart(InDragStartPos);
		bMultiButtonPanInteraction = true;
	};

	MultiButtonClickDragBehavior->OnDragEndFunc = [this](const FInputDeviceRay& InDragEndPos)
	{
		OnDragEnd(InDragEndPos);
	};

	MultiButtonClickDragBehavior->OnClickDragFunc = [this](const FInputDeviceRay& InDragPos)
	{
		OnDrag(InDragPos);
	};

	MultiButtonClickDragBehavior->SetDefaultPriority(UE::Editor::ViewportInteractions::MULTIBUTTON_DRAG_PRIORITY);
	MultiButtonClickDragBehavior->SetDragConfirmedPriority(UE::Editor::ViewportInteractions::MULTIBUTTON_DRAG_CONFIRMED_PRIORITY);
	MultiButtonClickDragBehavior->SetAllowsCaptureStealing(true);

	RegisterInputBehavior(MultiButtonClickDragBehavior);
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

	bMultiButtonPanInteraction = false;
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
		// Pan left/right/up/down
		// TODO: In legacy, this bool will also consider if using trackpad or not - possibly need to handle this in a different way with ITF?

		bool bInvert = GetDefault<ULevelEditorViewportSettings>()->bInvertMiddleMousePan;

		FVector LocationDelta;

		const FRotator& ViewRotation = EditorViewportClient->GetViewRotation();
		if (bMultiButtonPanInteraction)
		{
			float Direction = bInvert ? 1.0f : -1.0f;
			LocationDelta.X = -InMouseDeltaX * Direction * FMath::Sin( ViewRotation.Yaw * PI / 180.0f );
			LocationDelta.Y = -InMouseDeltaX * -Direction * FMath::Cos( ViewRotation.Yaw * PI / 180.0f );
			LocationDelta.Z = -Direction * InMouseDeltaY;
		}
		else
		{
			LocationDelta = FQuat(ViewRotation) * FVector( 0.0f, InMouseDeltaX, -InMouseDeltaY) * (bInvert ? 1.0f : -1.0f);
		}

		FVector& ViewportLocationDelta = EditorViewportClient->GetViewportNavigationHelper()->LocationDelta;
		ViewportLocationDelta += LocationDelta;
	}
}

FDeviceButtonState UViewportPanInteraction::GetActiveMouseButtonState(const FInputDeviceState& Input)
{
	return Input.Mouse.Middle;
}
