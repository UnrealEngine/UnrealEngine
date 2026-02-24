// Copyright Epic Games, Inc. All Rights Reserved.

#include "ViewportInteractions/SkeletonSelectionClickInteraction.h"
#include "SkeletonSelectionEditMode.h"
#include "BaseBehaviors/SingleClickBehavior.h"

USkeletonSelectionClickInteraction::USkeletonSelectionClickInteraction()
{
	InteractionName = TEXT("Skeleton Selection Click Interaction");
	Groups = { UE::Editor::ViewportInteractions::ViewportClick };
}

void USkeletonSelectionClickInteraction::Bind(TSharedPtr<FSkeletonSelectionEditMode> InEditMode)
{
	EditMode = InEditMode;
}

FInputRayHit USkeletonSelectionClickInteraction::IsHitByClick(const FInputDeviceRay& ClickPos)
{
	if (IsEnabled())
	{
		return Super::IsHitByClick(ClickPos);
	}
	
	return FInputRayHit();
}

void USkeletonSelectionClickInteraction::ProcessClick_Internal(const FViewportClick& InViewportClick, HHitProxy* InHitProxy, FSceneView& View)
{
	EditMode.Pin()->HandleClick(GetEditorViewportClient(),  InHitProxy, InViewportClick);
}

USkeletonSelectionRightClickInteraction::USkeletonSelectionRightClickInteraction()
{
	InteractionName = TEXT("Skeleton Selection Right Click Interaction");
	Groups = { UE::Editor::ViewportInteractions::ViewportClick };

	MouseButton = EKeys::RightMouseButton;
	
	SingleClickInputBehaviorWeak->SetUseRightMouseButton();
}
