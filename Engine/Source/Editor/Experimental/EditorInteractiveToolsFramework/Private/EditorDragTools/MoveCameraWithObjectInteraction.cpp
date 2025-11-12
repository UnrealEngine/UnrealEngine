// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorDragTools/MoveCameraWithObjectInteraction.h"

#include "EditorDragTools/DragToolInteraction.h"
#include "EditorGizmos/EditorTransformGizmo.h"
#include "EditorViewportClient.h"
#include "ViewportClientNavigationHelper.h"
#include "ViewportInteractions/ViewportInteractionsBehaviorSource.h"

UMoveCameraWithObjectInteraction::UMoveCameraWithObjectInteraction()
{
	ToolType = UE::Editor::ViewportInteractions::DragMovesCamera;
	InteractionName = TEXT("Drag Moves Camera");
	GroupName = UE::Editor::ViewportInteractions::DragToolsGroupName;
}

void UMoveCameraWithObjectInteraction::BeginDestroy()
{
	Super::BeginDestroy();

	Shutdown();
}


void UMoveCameraWithObjectInteraction::Initialize(UViewportInteractionsBehaviorSource* const InViewportInteractionsBehaviorSource)
{
	Super::Initialize(InViewportInteractionsBehaviorSource);

	GetViewportInteractionsBehaviorSource()->OnShiftKeyStateChanged().AddUObject(this, &UMoveCameraWithObjectInteraction::OnShiftKeyChanged);
}

void UMoveCameraWithObjectInteraction::Shutdown()
{
	if (UViewportInteractionsBehaviorSource* Source = GetViewportInteractionsBehaviorSource())
	{
		Source->OnShiftKeyStateChanged().RemoveAll(this);
	}

}

void UMoveCameraWithObjectInteraction::OnShiftKeyChanged(bool bDown)
{
	bIsModifierActive = bDown;
	UpdateCameraFollows();
}

void UMoveCameraWithObjectInteraction::OnGizmoMovementBegin(UTransformProxy* InTransformProxy)
{
	UpdateCameraFollows();
}

void UMoveCameraWithObjectInteraction::OnGizmoMovementEnd(UTransformProxy* InTransformProxy)
{
	UpdateCameraFollows();
}

void UMoveCameraWithObjectInteraction::UpdateCameraFollows() const
{
	if (FEditorViewportClient* ViewportClient = GetEditorViewportClient())
	{
		if (FViewportClientNavigationHelper* NavigationHelper = ViewportClient->GetViewportNavigationHelper())
		{
			NavigationHelper->bCameraFollowsGizmo = GetViewportInteractionsBehaviorSource()->IsGizmoDragging() && bIsModifierActive;
		}
	}
}

