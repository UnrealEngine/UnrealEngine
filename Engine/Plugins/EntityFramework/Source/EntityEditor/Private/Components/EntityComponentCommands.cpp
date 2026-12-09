// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "EntityComponentCommands.h"

#define LOCTEXT_NAMESPACE "EntityComponentCommands"

FEntityComponentCommands::FEntityComponentCommands()
	: TCommands<FEntityComponentCommands>("EntityComponent", LOCTEXT("EntityComponent", "Entity Component"), NAME_None, "EntityComponentStyle")
{
}

void FEntityComponentCommands::RegisterCommands()
{
	UI_COMMAND(OverrideAllObjectProperties, "Override All Component Properties", "Override all of the properties of this component from its inherited definition.", EUserInterfaceActionType::Button, FInputChord());
	UI_COMMAND(OverrideProperty, "Override Property", "Override this property from its inherited value.", EUserInterfaceActionType::Button, FInputChord());
	UI_COMMAND(ResetPropertyToDefault, "Reset to Default", "Revert this property to its inherited value, but retain its override.", EUserInterfaceActionType::Button, FInputChord());
	UI_COMMAND(ClearOverride, "Clear Override", "Revert this property to its inherited value, and clear its override.", EUserInterfaceActionType::Button, FInputChord());
}

#undef LOCTEXT_NAMESPACE
