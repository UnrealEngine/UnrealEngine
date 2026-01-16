// Copyright Epic Games, Inc. All Rights Reserved.

#include "ViewportInteractions/SKMModelingToolsClickSelection.h"

#include "EditorModeManager.h"
#include "EditorViewportClient.h"

USkeletalMeshModelingToolsClickSelection::USkeletalMeshModelingToolsClickSelection()
{
	InteractionName = TEXT("Skeletal Mesh Modeling Tools Click Selection");
	Groups = { UE::Editor::ViewportInteractions::ViewportClick };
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
	GetEditorViewportClient()->GetModeTools()->HandleClick(GetEditorViewportClient(),  InHitProxy, InViewportClick);
}
