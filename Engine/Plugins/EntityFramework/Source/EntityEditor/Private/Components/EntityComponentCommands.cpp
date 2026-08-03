// Copyright Epic Games, Inc. All Rights Reserved.

#include "EntityComponentCommands.h"

#define LOCTEXT_NAMESPACE "EntityComponentCommands"

FEntityComponentCommands::FEntityComponentCommands()
	: TCommands<FEntityComponentCommands>("EntityComponent", LOCTEXT("EntityComponent", "Entity Component"), NAME_None, "EntityComponentStyle")
{
}

void FEntityComponentCommands::RegisterCommands()
{
	UI_COMMAND(RemoveComponent, "Remove Component", "Remove this component from the entity", EUserInterfaceActionType::Button, FInputChord());
	UI_COMMAND(OverrideAllObjectProperties, "Override All Component Properties", "Override all of the properties of this component from its inherited definition.", EUserInterfaceActionType::Button, FInputChord());
	UI_COMMAND(OverrideProperty, "Override Property", "Override this property from its inherited value.", EUserInterfaceActionType::Button, FInputChord());
	UI_COMMAND(ResetPropertyToDefault, "Reset to Default", "Revert this property to its inherited value, but retain its override.", EUserInterfaceActionType::Button, FInputChord());
	UI_COMMAND(ClearOverride, "Clear Override", "Revert this property to its inherited value, and clear its override.", EUserInterfaceActionType::Button, FInputChord());
	UI_COMMAND(OpenLoosePropertyFixupTool, "Property Fixup", "Reassign or discard saved data that no longer matches this component's properties.", EUserInterfaceActionType::Button, FInputChord());
}

#undef LOCTEXT_NAMESPACE
