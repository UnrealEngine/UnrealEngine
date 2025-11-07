// Copyright Epic Games, Inc. All Rights Reserved.

#include "ViewportInteractions/ViewportDragInteraction.h"
#include "BaseBehaviors/SingleClickOrDragBehavior.h"
#include "Behaviors/ViewportClickDragBehavior.h"
#include "ViewportInteractions/ViewportInteractionsBehaviorSource.h"

UViewportDragInteraction::UViewportDragInteraction()
{
	bIsDragging = false;
	MouseX = 0;
	MouseY = 0;

	const FName UniqueName = MakeUniqueObjectName(GetTransientPackageAsObject(), UViewportClickDragBehavior::StaticClass(), *FString::Printf(TEXT("%s_Behavior"), *GetClass()->GetName()));

	UViewportClickDragBehavior* ClickDragBehavior = NewObject<UViewportClickDragBehavior>(GetTransientPackageAsObject(), UniqueName);
	ClickDragBehavior->Initialize(this);

	// Other higher priority drag interactions might steal capture (e.g. Gizmo Indirect Manipulation)
	ClickDragBehavior->SetAllowsCaptureStealing(true);

	ViewportClickDragBehavior = ClickDragBehavior;

	RegisterInputBehavior(ClickDragBehavior);

	GroupName = UE::Editor::ViewportInteractions::CameraAndSelectionGroupName;
}

FInputRayHit UViewportDragInteraction::CanBeginClickDragSequence(const FInputDeviceRay& InPressPos)
{
	return CanBeActivated() ? FInputRayHit(TNumericLimits<double>::Max()) : FInputRayHit();
}

void UViewportDragInteraction::OnBeginCapture(const FInputDeviceRay& InClickPressPos)
{
	if (UViewportInteractionsBehaviorSource* BehaviorSource = GetViewportInteractionsBehaviorSource())
	{
		BehaviorSource->SetMouseCursorOverride(EMouseCursor::Crosshairs);
	}
}

void UViewportDragInteraction::OnDragStart(const FInputDeviceRay& InDragStartPos)
{
	if (!IsEnabled())
	{
		bIsDragging = false;
		return;
	}

	MouseX = static_cast<int32>(InDragStartPos.ScreenPosition.X);
	MouseY = static_cast<int32>(InDragStartPos.ScreenPosition.Y);

	bIsDragging = true;

	if (UViewportInteractionsBehaviorSource* BehaviorSource = GetViewportInteractionsBehaviorSource())
	{
		BehaviorSource->SetMouseCursorOverride(EMouseCursor::None);
	}
}

void UViewportDragInteraction::OnDrag(const FInputDeviceRay& InDragPos)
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

void UViewportDragInteraction::OnDragEnd(const FInputDeviceRay& InDragEndPos)
{
	MouseX = static_cast<int32>(InDragEndPos.ScreenPosition.X);
	MouseY = static_cast<int32>(InDragEndPos.ScreenPosition.Y);

	bIsDragging = false;
	
	if (UViewportInteractionsBehaviorSource* BehaviorSource = GetViewportInteractionsBehaviorSource())
	{
		BehaviorSource->ClearMouseCursorOverride();
	}
}

void UViewportDragInteraction::OnForceEndCapture()
{
	OnDragEnd(FInputDeviceRay());
}
