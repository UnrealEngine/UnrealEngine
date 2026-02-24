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

void USkeletonSelectionClickInteraction::BuildBehaviors()
{
	Super::BuildBehaviors();
	
	using namespace UE::Editor::ViewportInteractions;
	
	ClickBehaviorWeak->SetBindings({
		EKeys::LeftMouseButton,
		FButtonBinding(EKeys::LeftControl).Required(false),
		FButtonBinding(EKeys::LeftCommand).Required(false),
		FButtonBinding(EKeys::LeftAlt).Required(false),
		FButtonBinding(EKeys::LeftShift).Required(false)
	});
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
}

void USkeletonSelectionRightClickInteraction::BuildBehaviors()
{
	Super::BuildBehaviors();
	
	using namespace UE::Editor::ViewportInteractions;
	
	ClickBehaviorWeak->SetBindings({
		EKeys::RightMouseButton,
		FButtonBinding(EKeys::LeftControl).Required(false),
		FButtonBinding(EKeys::LeftCommand).Required(false),
		FButtonBinding(EKeys::LeftAlt).Required(false),
		FButtonBinding(EKeys::LeftShift).Required(false)
	});
}
