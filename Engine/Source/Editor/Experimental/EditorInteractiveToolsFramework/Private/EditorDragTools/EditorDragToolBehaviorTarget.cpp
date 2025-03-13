// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorDragTools/EditorDragToolBehaviorTarget.h"
#include "InputCoreTypes.h"
#include "EditorViewportClient.h"
#include "Editor.h"
#include "EditorModeManager.h"

namespace UE::Editor::DragTools
{

// CVar initializer
static int32 UseITFTools = 0;
static FAutoConsoleVariableRef CVarEnableITFTools(
	TEXT("DragTools.EnableITFTools"),
	UseITFTools,
	TEXT("Is the ITF version of Drag Tools enabled?\nCurrently supports: Frustum Select."),
	FConsoleVariableDelegate::CreateLambda(
		[](const IConsoleVariable* InVariable)
		{
			if (UseITFTools)
			{
				OnEditorDragToolsActivated().Broadcast();
			}
			else
			{
				OnEditorDragToolsDeactivated().Broadcast();
			}
		}
	)
);

bool UseEditorDragTools()
{
	return UseITFTools == 1;
}

FOnEditorDragToolsToggleDelegate& OnEditorDragToolsActivated()
{
	static FOnEditorDragToolsToggleDelegate OnDragToolsActivated;
	return OnDragToolsActivated;
}

FOnEditorDragToolsToggleDelegate& OnEditorDragToolsDeactivated()
{
	static FOnEditorDragToolsToggleDelegate OnDragToolsDeactivated;
	return OnDragToolsDeactivated;
}

} // namespace UE::Editor::DragTools

///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
//
// FEditorDragTools
//
///////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

FEditorDragToolBehaviorTarget::FEditorDragToolBehaviorTarget(FEditorModeTools* InModeTools)
	: bConvertDelta(true)
	, ModeTools(InModeTools)
	, Start(FVector::ZeroVector)
	, End(FVector::ZeroVector)
	, bUseSnapping(false)
	, bIsDragging(false)
{
}

void FEditorDragToolBehaviorTarget::OnUpdateModifierState(int InModifierID, bool bInIsOn)
{
	constexpr int ShiftKeyMod = 1;
	constexpr int AltKeyMod = 2;
	constexpr int CtrlKeyMod = 3;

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

void FEditorDragToolBehaviorTarget::OnTerminateDragSequence()
{
	Start = End = FVector::ZeroVector;
	bIsDragging = false;

	InputState.SetModifierKeyStates(false, false, false, false);
}

bool FEditorDragToolBehaviorTarget::IsActivationChordPressed(const FInputChord& InChord) const
{
	bool bIsChordPressed = true;

	if (InChord.NeedsControl())
	{
		bIsChordPressed = bIsChordPressed && FInputDeviceState::IsCtrlKeyDown(InputState);
	}

	if (InChord.NeedsAlt())
	{
		bIsChordPressed = bIsChordPressed && FInputDeviceState::IsAltKeyDown(InputState);
	}

	if (InChord.NeedsShift())
	{
		bIsChordPressed = bIsChordPressed && FInputDeviceState::IsShiftKeyDown(InputState);
	}

	return bIsChordPressed;
}

bool FEditorDragToolBehaviorTarget::IsCurrentModeSupported()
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
