// Copyright Epic Games, Inc. All Rights Reserved.

#include "ViewportInteractions/ViewportDragInteraction.h"
#include "BaseBehaviors/ClickDragBehavior.h"
#include "BaseBehaviors/SingleClickOrDragBehavior.h"
#include "Behaviors/ViewportClickDragBehavior.h"
#include "ViewportInteractions/ViewportInteractionsBehaviorSource.h"

UViewportDragInteraction::UViewportDragInteraction()
{
	bIsDragging = false;
	MouseX = 0;
	MouseY = 0;

	UViewportClickDragBehavior* ClickDragBehavior = NewObject<UViewportClickDragBehavior>();
	ClickDragBehavior->Initialize();
	ClickDragBehavior->SetTriggerMode(UViewportClickDragBehavior::ETriggerMode::Down);
	ClickDragBehavior->SetModifierMode(UViewportClickDragBehavior::EModifierMode::Continuous);
	ClickDragBehavior->SetRequireAllButtons(true);

	ClickDragBehavior->CanBeginClickDragFunc = [this](const FInputDeviceRay& InPressPos)
	{
		return CanBeginClickDragSequence(InPressPos);
	};

	ClickDragBehavior->OnClickPressFunc = [this](const FInputDeviceRay& InPressPos)
	{
		OnClickPress(InPressPos);
	};

	ClickDragBehavior->OnClickReleaseFunc = [this](const FInputDeviceRay& InReleasePos)
	{
		OnClickRelease(InReleasePos);
	};

	ClickDragBehavior->OnClickDragFunc = [this](const FInputDeviceRay& InDragPos)
	{
		OnClickDrag(InDragPos);
	};

	ClickDragBehavior->SetDefaultPriority(UE::Editor::ViewportInteractions::DRAG_PRIORITY);
	ClickDragBehavior->SetDragConfirmedPriority(UE::Editor::ViewportInteractions::DRAG_CONFIRMED_PRIORITY);

	// Other higher priority drag interactions might steal capture (e.g. Gizmo Indirect Manipulation)
	ClickDragBehavior->SetAllowsCaptureStealing(true);

	ViewportClickDragBehavior = ClickDragBehavior;

	RegisterInputBehavior(ClickDragBehavior);
}

FInputRayHit UViewportDragInteraction::CanBeginClickDragSequence(const FInputDeviceRay& InPressPos)
{
	return FInputRayHit();
}

void UViewportDragInteraction::OnClickPress(const FInputDeviceRay& InPressPos)
{
	if (!IsEnabled())
	{
		bIsDragging = false;
		return;
	}

	MouseX = static_cast<int32>(InPressPos.ScreenPosition.X);
	MouseY = static_cast<int32>(InPressPos.ScreenPosition.Y);

	bIsDragging = true;

	GetViewportInteractionsBehaviorSource()->SetMouseCursorOverride(EMouseCursor::None);
}

void UViewportDragInteraction::OnClickDrag(const FInputDeviceRay& InDragPos)
{
	if (!IsEnabled())
	{
		return;
	}

	const int32 ScreenPosX = static_cast<int32>(InDragPos.ScreenPosition.X);
	const int32 ScreenPosY = static_cast<int32>(InDragPos.ScreenPosition.Y);

	const int32 MouseDeltaX = ScreenPosX - MouseX;
	const int32 MouseDeltaY = ScreenPosY - MouseY;

	MouseX = ScreenPosX;
	MouseY = ScreenPosY;

	OnDragDelta(static_cast<float>(MouseDeltaX), static_cast<float>(MouseDeltaY));
}

void UViewportDragInteraction::OnClickRelease(const FInputDeviceRay& InReleasePos)
{
	MouseX = static_cast<int32>(InReleasePos.ScreenPosition.X);
	MouseY = static_cast<int32>(InReleasePos.ScreenPosition.Y);

	bIsDragging = false;
}

void UViewportDragInteraction::OnForceEndCapture()
{
	OnClickRelease(FInputDeviceRay());
}

void UViewportDragInteraction::Initialize(UViewportInteractionsBehaviorSource* const InViewportInteractionsBehaviorSource)
{
	UViewportInteraction::Initialize(InViewportInteractionsBehaviorSource);

	if (ViewportClickDragBehavior.IsValid())
	{
		ViewportClickDragBehavior->SetUseCustomMouseButton([this](const FInputDeviceState& InInputDeviceState)
		{
			return GetActiveMouseButtonState(InInputDeviceState);
		});

		ViewportClickDragBehavior->ModifierCheckFunc = [this](const FInputDeviceState& InInputDeviceState)
		{
			return CanBeActivated(InInputDeviceState);
		};
	}
}

FDeviceButtonState UViewportDragInteraction::GetActiveMouseButtonState(const FInputDeviceState& Input)
{
	return Input.Mouse.Left;
}

void UViewportDragInteraction::EnableButton(const FKey& InButton) const
{
	if (TStrongObjectPtr<UViewportClickDragBehavior> ClickDragBehavior = ViewportClickDragBehavior.Pin())
	{
		ClickDragBehavior->EnableButton(InButton);
	}
}
