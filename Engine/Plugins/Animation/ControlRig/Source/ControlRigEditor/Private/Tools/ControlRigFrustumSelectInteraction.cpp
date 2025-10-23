// Copyright Epic Games, Inc. All Rights Reserved.

#include "Tools/ControlRigFrustumSelectInteraction.h"
#include "EditorModes.h"
#include "Settings/ControlRigSettings.h"

namespace UE::Editor::ControlRigFrustumSelect
{
static auto LMB_ONLY_PRIORITY = UE::Editor::ViewportInteractions::MULTIBUTTON_DRAG_PRIORITY + 1;
}

UControlRigFrustumSelectInteraction::UControlRigFrustumSelectInteraction()
{
	if (UViewportClickDragBehavior* ClickDragBehavior = ClickDragInputBehavior.Get())
	{
		ClickDragBehavior->ModifierCheckFunc = [](const FInputDeviceState& DeviceState)
		{
			return UControlRigEditorSettings::Get()->bLeftMouseDragDoesMarquee
					 ? true
					 : DeviceState.bCtrlKeyDown && DeviceState.bAltKeyDown;
		};
	}

	RefreshPriority();
	UControlRigEditorSettings::Get()->OnSettingChanged().AddUObject(
		this, &UControlRigFrustumSelectInteraction::OnControlRigEditorSettingChanged
	);

	InteractionName = TEXT("Control Rig Frustum Select");
}

void UControlRigFrustumSelectInteraction::BeginDestroy()
{
	UControlRigEditorSettings::Get()->OnSettingChanged().RemoveAll(this);
	Super::BeginDestroy();	
}

void UControlRigFrustumSelectInteraction::OnControlRigEditorSettingChanged(
	UObject* InSettingsChanged, FPropertyChangedEvent& InPropertyChangedEvent
)
{
	if (InPropertyChangedEvent.Property->GetFName()
		== GET_MEMBER_NAME_CHECKED(UControlRigEditorSettings, bLeftMouseDragDoesMarquee))
	{
		RefreshPriority();
	}
}

void UControlRigFrustumSelectInteraction::RefreshPriority()
{
	if (UViewportClickDragBehavior* ClickDragBehavior = ClickDragInputBehavior.Get())
	{
		int Priority = UControlRigEditorSettings::Get()->bLeftMouseDragDoesMarquee
						 ? UE::Editor::ControlRigFrustumSelect::LMB_ONLY_PRIORITY
						 : UE::Editor::DragTools::FRUSTUM_SELECT_PRIORITY;

		ClickDragBehavior->SetDefaultPriority(Priority);
	}
}

