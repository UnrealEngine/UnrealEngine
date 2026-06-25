// Copyright Epic Games, Inc. All Rights Reserved.

#include "EditorGizmos/EditorTRSGizmoCommands.h"

#define LOCTEXT_NAMESPACE "EditorTRSGizmoCommands"

FEditorTRSGizmoCommands::FEditorTRSGizmoCommands()
	: TCommands<FEditorTRSGizmoCommands>(
		TEXT("EditorTRSGizmo"),
		NSLOCTEXT("Contexts", "EditorTRSGizmo", "Gizmo"),
		NAME_None,
		FAppStyle::GetAppStyleSetName())
{
}

void FEditorTRSGizmoCommands::RegisterCommands()
{
	UI_COMMAND(NudgeLeft, "Nudge Left", "Nudge selection to the left", EUserInterfaceActionType::Button, FInputChord(EModifierKey::Alt, EKeys::Left));
	UI_COMMAND(NudgeRight, "Nudge Right", "Nudge selection to the right", EUserInterfaceActionType::Button, FInputChord(EModifierKey::Alt, EKeys::Right));
	UI_COMMAND(NudgeUp, "Nudge Up", "Nudge selection upward", EUserInterfaceActionType::Button, FInputChord(EModifierKey::Alt, EKeys::Up));
	UI_COMMAND(NudgeDown, "Nudge Down", "Nudge selection downward", EUserInterfaceActionType::Button, FInputChord(EModifierKey::Alt, EKeys::Down));
	UI_COMMAND(NudgeForward, "Nudge Forward", "Nudge selection forward", EUserInterfaceActionType::Button, FInputChord(EModifierKey::Alt | EModifierKey::Control, EKeys::Up));
	UI_COMMAND(NudgeBackward, "Nudge Backward", "Nudge selection backward", EUserInterfaceActionType::Button, FInputChord(EModifierKey::Alt | EModifierKey::Control, EKeys::Down));
}

#undef LOCTEXT_NAMESPACE
