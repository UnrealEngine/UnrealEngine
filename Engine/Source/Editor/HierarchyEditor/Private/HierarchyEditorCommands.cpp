// Copyright Epic Games, Inc. All Rights Reserved.

#include "HierarchyEditorCommands.h"

#define LOCTEXT_NAMESPACE "HierarchyEditorCommands"

void FHierarchyEditorCommands::RegisterCommands()
{
	UI_COMMAND(FindInHierarchy, "Find in Hierarchy", "Find the element in the hierarchy", EUserInterfaceActionType::Button, FInputChord(EKeys::F));
}

#undef LOCTEXT_NAMESPACE
