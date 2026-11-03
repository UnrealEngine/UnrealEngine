// Copyright Epic Games, Inc. All Rights Reserved.

#include "ViewportInteractions/SKMModelingToolsGeometryRectangleMarqueeSelection.h"

#include "InteractiveToolManager.h"
#include "InteractiveToolsContext.h"
#include "Selection/GeometrySelectionManager.h"
#include "ViewportInteractions/ViewportInteractionsBehaviorSource.h"

USkeletalMeshModelingToolsGeometryRectangleMarqueeSelection::USkeletalMeshModelingToolsGeometryRectangleMarqueeSelection()
{
	InteractionName = TEXT("Skeletal Mesh Modeling Tools Geometry Rectangle Marquee Selection");
	Groups = { UE::Editor::ViewportInteractions::BoxSelect, UE::Editor::ViewportInteractions::FrustumSelect };

	if (UViewportClickDragBehavior* ClickDragBehavior = ClickDragInputBehavior.Get())
	{
		using namespace UE::Editor::ViewportInteractions;
		ClickDragBehavior->SetBindings({
			FButtonBinding(EKeys::LeftMouseButton).TriggersStart(),
			FButtonBinding(EKeys::LeftControl).Required(false),
			FButtonBinding(EKeys::LeftShift).Required(false)
		});
	}
}

void USkeletalMeshModelingToolsGeometryRectangleMarqueeSelection::BindSelectionManager(UGeometrySelectionManager* InSelectionManager)
{
	SelectionManager = InSelectionManager;
}

FInputRayHit USkeletalMeshModelingToolsGeometryRectangleMarqueeSelection::CanBeginClickDragSequence(const FInputDeviceRay& PressPos)
{
	if (IsEnabled())
	{
		return FInputRayHit(TNumericLimits<float>::Max());
	}

	return FInputRayHit(); 
}

void USkeletalMeshModelingToolsGeometryRectangleMarqueeSelection::OnDragStart(const FInputDeviceRay& InPressPos)
{
	if (UViewportInteractionsBehaviorSource* BehaviorSource = GetViewportInteractionsBehaviorSource())
	{
		BehaviorSource->SetMouseCursorOverride(EMouseCursor::Default);
	}

	bIsDragging = true;
	OnActivateTool().Broadcast();

	const FVector2D MouseDownPosition = ClickDragInputBehavior->GetMouseDownRay().ScreenPosition;
	Start = FVector(MouseDownPosition.X, MouseDownPosition.Y, 0);
	End = Start;
}

void USkeletalMeshModelingToolsGeometryRectangleMarqueeSelection::OnDrag(const FDragArgs& InDrag)
{
	End = FVector(InDrag.Ray.ScreenPosition.X, InDrag.Ray.ScreenPosition.Y, 0);
}

void USkeletalMeshModelingToolsGeometryRectangleMarqueeSelection::OnDragEnd(const FInputDeviceRay& InReleasePos)
{
	End = FVector(InReleasePos.ScreenPosition.X, InReleasePos.ScreenPosition.Y, 0);

	if (SelectionManager.IsValid()
		&& SelectionManager->HasActiveTargets() 
		&& SelectionManager->GetMeshTopologyMode() != UGeometrySelectionManager::EMeshTopologyMode::None)
	{
		UE::Geometry::FGeometrySelectionUpdateConfig UpdateConfig;
		UpdateConfig.ChangeType = UE::Geometry::EGeometrySelectionChangeType::Replace;
		if (FInputDeviceState::IsShiftKeyDown(InputState))
		{
			UpdateConfig.ChangeType = UE::Geometry::EGeometrySelectionChangeType::Add;
		}
		else if ( FInputDeviceState::IsCtrlKeyDown(InputState))
		{
			UpdateConfig.ChangeType = UE::Geometry::EGeometrySelectionChangeType::Remove;
		}			

		IGeometrySelector::FRectangleMarqueeQueryInfo RectangleMarqueeInfo;
		RectangleMarqueeInfo.StartDeviceRay = ClickDragInputBehavior->GetMouseDownRay();
		RectangleMarqueeInfo.EndDeviceRay = InReleasePos;
		SelectionManager->GetToolsContext()->ToolManager->GetContextQueriesAPI()->GetCurrentViewState(RectangleMarqueeInfo.CameraState);

		UE::Geometry::FGeometrySelectionUpdateResult Result;
		SelectionManager->UpdateSelectionViaRectangleMarquee(
			RectangleMarqueeInfo, UpdateConfig, Result);
	}

	UDragToolInteraction::OnDragEnd(InReleasePos);
}

