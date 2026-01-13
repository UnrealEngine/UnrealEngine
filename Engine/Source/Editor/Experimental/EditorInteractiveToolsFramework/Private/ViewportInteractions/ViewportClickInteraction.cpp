// Copyright Epic Games, Inc. All Rights Reserved.

#include "ViewportInteractions/ViewportClickInteraction.h"

#include "BaseBehaviors/DoubleClickBehavior.h"
#include "BaseBehaviors/SingleClickBehavior.h"
#include "EditorViewportClient.h"
#include "SceneView.h"
#include "ViewportInteractions/ViewportInteractionsBehaviorSource.h"

UViewportClickInteraction::UViewportClickInteraction()
{
	USingleClickInputBehavior* SingleClickBehavior = NewObject<USingleClickInputBehavior>();
	SingleClickBehavior->Initialize(this);

	SingleClickBehavior->SetDefaultPriority(UE::Editor::ViewportInteractions::CLICK_PRIORITY);
	SingleClickBehavior->SetAllowsCaptureStealing(true);
	RegisterInputBehavior(SingleClickBehavior);

	SingleClickInputBehaviorWeak = SingleClickBehavior;
}

FInputRayHit UViewportClickInteraction::IsHitByClick(const FInputDeviceRay& InClickPos)
{
	if (UViewportInteractionsBehaviorSource* const ViewportInteractionBehaviorSource = GetViewportInteractionsBehaviorSource())
	{
		if (!ViewportInteractionBehaviorSource->IsGizmoDragging())
		{
			ViewportInteractionBehaviorSource->SetMouseCursorOverride(EMouseCursor::Crosshairs);
		}
	}

	return FInputRayHit(0.0f);
}

void UViewportClickInteraction::OnClicked(const FInputDeviceRay& InClickPos)
{
	if (UViewportInteractionsBehaviorSource* const ViewportInteractionBehaviorSource = GetViewportInteractionsBehaviorSource())
	{
		ViewportInteractionBehaviorSource->ClearMouseCursorOverride();
	}

	if (IsMouseLooking())
	{
		if (UViewportInteractionsBehaviorSource* const ViewportInteractionBehaviorSource = GetViewportInteractionsBehaviorSource())
		{
			// Store info about camera movement locally, since SetIsMouseLooking call will reset it
			const bool bCameraHasMoved = ViewportInteractionBehaviorSource->HasCameraMoved();
			ViewportInteractionBehaviorSource->SetIsMouseLooking(false);

			// If camera has moved, this was definitely not a click
			if (bCameraHasMoved)
			{
				return;
			}
		}
	}

	const int32 CurrentClickPosX = static_cast<int32>(InClickPos.ScreenPosition.X);
	const int32 CurrentClickPosY = static_cast<int32>(InClickPos.ScreenPosition.Y);

	if (FEditorViewportClient* EditorViewportClient = GetEditorViewportClient())
	{
		if (FViewport* Viewport = EditorViewportClient->Viewport)
		{
			TRefCountPtr<HHitProxy> HitProxy = Viewport->GetHitProxy(CurrentClickPosX, CurrentClickPosY);

			// Compute a view.
			FSceneViewFamilyContext ViewFamily(
				FSceneViewFamily::ConstructionValues(Viewport, EditorViewportClient->GetScene(), EditorViewportClient->EngineShowFlags)
					.SetRealtimeUpdate(EditorViewportClient->IsRealtime())
			);

			if (FSceneView* View = EditorViewportClient->CalcSceneView(&ViewFamily))
			{
				const FViewportClick ViewportClick(
					View, EditorViewportClient, GetMouseKey(), GetMouseEvent(), CurrentClickPosX, CurrentClickPosY
				);

				ProcessClick_Internal(ViewportClick, HitProxy, *View);
			}
		}
	}
}

FDeviceButtonState UViewportClickInteraction::GetActiveMouseButtonState(const FInputDeviceState& Input)
{
	return Input.Mouse.Left;
}

FKey UViewportClickInteraction::GetMouseKey() const
{
	return MouseButton;
}

EInputEvent UViewportClickInteraction::GetMouseEvent() const
{
	return IE_Released;
}
