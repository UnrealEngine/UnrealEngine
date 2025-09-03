// Copyright Epic Games, Inc. All Rights Reserved.


#include "AIAssistantCommands.h"

#include "AIAssistantStyle.h"


#define LOCTEXT_NAMESPACE "FAIAssistantModule"


FAIAssistantCommands::FAIAssistantCommands() :
	TCommands<FAIAssistantCommands>(TEXT("AIAssistant"), NSLOCTEXT("Contexts", "AIAssistant", "AIAssistant Plugin"), NAME_None, FAIAssistantStyle::GetStyleSetName())
{
}


/*virtual*/ void FAIAssistantCommands::RegisterCommands()
{
	UI_COMMAND(OpenPluginTabCommand, "AI Assistant", "Bring up AI Assistant window", EUserInterfaceActionType::Button, FInputChord());

	UI_COMMAND(SlateQueryCommand, "Query UI with AI Assistant", "Query the UI widget under the mouse with AI Assistant", EUserInterfaceActionType::Button, FInputChord(EModifierKey::Shift, EKeys::F1));
}


#undef LOCTEXT_NAMESPACE
