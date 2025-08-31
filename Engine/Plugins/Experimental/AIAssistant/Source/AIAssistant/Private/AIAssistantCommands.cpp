// Copyright Epic Games, Inc. All Rights Reserved.


#include "AIAssistantCommands.h"


#define LOCTEXT_NAMESPACE "FAIAssistantModule"


void FAIAssistantCommands::RegisterCommands()
{
	UI_COMMAND(OpenPluginWindow, "AI Assistant", "Bring up AI Assistant window", EUserInterfaceActionType::Button, FInputChord());
}


#undef LOCTEXT_NAMESPACE
