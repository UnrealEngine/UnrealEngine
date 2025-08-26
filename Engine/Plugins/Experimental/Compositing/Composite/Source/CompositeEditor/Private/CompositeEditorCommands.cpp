// Copyright Epic Games, Inc. All Rights Reserved.

#include "CompositeEditorCommands.h"

#include "Framework/Commands/Commands.h"

#define LOCTEXT_NAMESPACE "FCompositeEditorCommands"

void FCompositeEditorCommands::RegisterCommands()
{
	UI_COMMAND(Enable, "Toggle Enable", "Toggle Enable State", EUserInterfaceActionType::Button, FInputChord(EModifierKey::None, EKeys::D));
}

#undef LOCTEXT_NAMESPACE
