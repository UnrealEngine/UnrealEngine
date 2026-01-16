// Copyright Epic Games, Inc. All Rights Reserved.

#include "ViewportInteractions/SKMModelingToolsGeometryClickSelection.h"

#include "EditorModeManager.h"
#include "EditorViewportClient.h"
#include "BaseBehaviors/SingleClickBehavior.h"
#include "Selection/GeometrySelectionManager.h"

USkeletalMeshModelingToolsGeometryClickSelection::USkeletalMeshModelingToolsGeometryClickSelection()
{
	InteractionName = TEXT("Skeletal Mesh Modeling Tools Geometry Click Selection");
	Groups = { UE::Editor::ViewportInteractions::ViewportClick };

	USingleClickInputBehavior* SingleClickBehavior = NewObject<USingleClickInputBehavior>();
	SingleClickBehavior->Initialize(this);

	SingleClickBehavior->SetDefaultPriority(UE::Editor::ViewportInteractions::CLICK_PRIORITY);
	SingleClickBehavior->SetAllowsCaptureStealing(true);
	RegisterInputBehavior(SingleClickBehavior);
}

FInputRayHit USkeletalMeshModelingToolsGeometryClickSelection::IsHitByClick(const FInputDeviceRay& ClickPos)
{
	if (IsEnabled())
	{
		return FInputRayHit((double)TNumericLimits<float>::Max());
	}
	
	return FInputRayHit();
}

void USkeletalMeshModelingToolsGeometryClickSelection::OnClicked(const FInputDeviceRay& ClickPos)
{
	UE::Geometry::FGeometrySelectionUpdateConfig UpdateConfig;
	UpdateConfig.ChangeType = UE::Geometry::EGeometrySelectionChangeType::Replace;
	if (IsShiftDown())
	{
		UpdateConfig.ChangeType = UE::Geometry::EGeometrySelectionChangeType::Add;
	}
	else if (IsCtrlDown())
	{
		UpdateConfig.ChangeType = UE::Geometry::EGeometrySelectionChangeType::Remove;
	}
	UE::Geometry::FGeometrySelectionUpdateResult Result;
	SelectionManager->UpdateSelectionViaRaycast(ClickPos.WorldRay, UpdateConfig, Result);	
}

void USkeletalMeshModelingToolsGeometryClickSelection::BindSelectionManager(UGeometrySelectionManager* InSelectionManager)
{
	SelectionManager = InSelectionManager;
}
