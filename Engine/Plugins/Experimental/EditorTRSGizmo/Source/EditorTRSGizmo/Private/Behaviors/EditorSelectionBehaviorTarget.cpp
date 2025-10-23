// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorSelectionBehaviorTarget.h"

#include "EditorDragTools/EditorViewportClientProxy.h"
#include "EditorModeManager.h"
#include "EditorViewportClient.h"

/**
 * ITF related helper functions
 */
namespace UE::Editor::InteractiveToolsFramework::Private
{
	constexpr int32 ShiftKeyMod = 1;
	constexpr int32 AltKeyMod = 2;
	constexpr int32 CtrlKeyMod = 3;
}

FEditorSelectionBehaviorTarget::FEditorSelectionBehaviorTarget(FEditorViewportClient* InEditorViewportClient)
{
	if (InEditorViewportClient)
	{
		ModeTools = InEditorViewportClient->GetModeTools();
		if (ModeTools)
		{
			EditorViewportClientProxy = IEditorViewportClientProxy::CreateViewportClientProxy(ModeTools->GetInteractiveToolsContext());
		}
	}
}

void FEditorSelectionBehaviorTarget::OnUpdateModifierState(int InModifierID, bool bInIsOn)
{
	using namespace UE::Editor::InteractiveToolsFramework::Private;

	switch (InModifierID)
	{
	case ShiftKeyMod:
		InputState.bShiftKeyDown = bInIsOn;
		break;
	case CtrlKeyMod:
		InputState.bCtrlKeyDown = bInIsOn;
		break;
	case AltKeyMod:
		InputState.bAltKeyDown = bInIsOn;
		break;
	default:;
	}
}

void FEditorSelectionBehaviorTarget::OnClicked(const FInputDeviceRay& ClickPos)
{
}

TArray<FEditorModeID> FEditorSelectionBehaviorTarget::GetUnsupportedModes()
{
	return { };
}

bool FEditorSelectionBehaviorTarget::IsCurrentModeSupported()
{
	if (ModeTools)
	{
		for (const FEditorModeID UnsupportedMode : GetUnsupportedModes())
		{
			if (!ModeTools->EnsureNotInMode(UnsupportedMode))
			{
				return false;
			}
		}
	}

	return true;
}
