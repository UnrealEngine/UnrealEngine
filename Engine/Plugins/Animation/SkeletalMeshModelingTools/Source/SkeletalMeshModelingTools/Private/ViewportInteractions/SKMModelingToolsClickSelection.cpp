// Copyright Epic Games, Inc. All Rights Reserved.

#include "ViewportInteractions/SKMModelingToolsClickSelection.h"

#include "EditorModeManager.h"
#include "EditorViewportClient.h"
#include "SkeletalMeshModelingToolsEditorMode.h"

USkeletalMeshModelingToolsClickSelection::USkeletalMeshModelingToolsClickSelection()
{
	InteractionName = TEXT("Skeletal Mesh Modeling Tools Click Selection");
	Groups = { UE::Editor::ViewportInteractions::ViewportClick };
}

void USkeletalMeshModelingToolsClickSelection::Bind(USkeletalMeshModelingToolsEditorMode* InEditorMode)
{
	EditorMode = InEditorMode;
}

FInputRayHit USkeletalMeshModelingToolsClickSelection::IsHitByClick(const FInputDeviceRay& ClickPos)
{
	if (IsEnabled())
	{
		return Super::IsHitByClick(ClickPos);
	}
	
	return FInputRayHit();
}

void USkeletalMeshModelingToolsClickSelection::ProcessClick_Internal(const FViewportClick& InViewportClick, HHitProxy* InHitProxy, FSceneView& View)
{
	EditorMode->HandleClick(GetEditorViewportClient(),  InHitProxy, InViewportClick);
}
