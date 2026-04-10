// Copyright Epic Games, Inc. All Rights Reserved.

#include "DirectMeshControlCommands.h"
#include "InputCoreTypes.h"
#include "DirectMeshControlStyle.h"

#define LOCTEXT_NAMESPACE "DirectMeshControlCommands"

FDirectMeshControlCommands::FDirectMeshControlCommands() :
	TCommands<FDirectMeshControlCommands>(
		"DirectMeshControlCommands", // Context name for fast lookup
		NSLOCTEXT("Contexts", "DirectMeshControlCommands", "Direct Mesh Control Extension"), // Localized context name for displaying
		NAME_None, // Parent
		FDirectMeshControlStyle::Get()->GetStyleSetName() // Icon Style Set
		)
{
}

void FDirectMeshControlCommands::RegisterCommands()
{
	UI_COMMAND(BeginDirectMeshPolygroupTool, "DMC Polygroups", "Generate polygroups for surface selection", EUserInterfaceActionType::ToggleButton, FInputChord());
	UI_COMMAND(BeginDirectMeshControlTool, "DMC Control", "Surface selection manipulation", EUserInterfaceActionType::ToggleButton, FInputChord());
}

#undef LOCTEXT_NAMESPACE