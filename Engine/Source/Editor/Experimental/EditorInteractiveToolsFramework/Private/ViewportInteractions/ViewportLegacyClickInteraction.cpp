// Copyright Epic Games, Inc. All Rights Reserved.

#include "ViewportInteractions/ViewportLegacyClickInteraction.h"

#include "EditorModeManager.h"
#include "EditorViewportClient.h"

UViewportLegacyClickInteraction::UViewportLegacyClickInteraction()
{
	InteractionName = TEXT("Legacy Viewport Click");
	Groups = { UE::Editor::ViewportInteractions::ViewportClick };
}

void UViewportLegacyClickInteraction::BuildBehaviors()
{
	Super::BuildBehaviors();
	
	if (UViewportClickBehavior* ClickBehavior = ClickBehaviorWeak.Get())
	{
		using namespace UE::Editor::ViewportInteractions;
	
		// Lower priority by one step so that custom UViewportClickInteractions do not have to compete.
		ClickBehavior->SetDefaultPriority(FInputCapturePriority(CLICK_PRIORITY).MakeLower());
		
		ClickBehavior->SetBindings({
			FButtonBinding(EKeys::LeftMouseButton).Required(false).TriggersStart(true),
			FButtonBinding(EKeys::RightMouseButton).Required(false).TriggersStart(true),
			FButtonBinding(EKeys::MiddleMouseButton).Required(false).TriggersStart(true),
			
			FButtonBinding(EKeys::LeftControl).Required(false),
			FButtonBinding(EKeys::LeftCommand).Required(false),
			FButtonBinding(EKeys::LeftAlt).Required(false),
			FButtonBinding(EKeys::LeftShift).Required(false)
		});
	}
}

void UViewportLegacyClickInteraction::ProcessClick_Internal(const FViewportClick& InViewportClick, HHitProxy* InHitProxy, FSceneView& View)
{
	if (FEditorViewportClient* ViewportClient = InViewportClick.GetViewportClient())
	{
		ViewportClient->ProcessClick(View, InHitProxy, InViewportClick.GetKey(), InViewportClick.GetEvent(), InViewportClick.GetClickPos().X, InViewportClick.GetClickPos().Y);
	}
}

