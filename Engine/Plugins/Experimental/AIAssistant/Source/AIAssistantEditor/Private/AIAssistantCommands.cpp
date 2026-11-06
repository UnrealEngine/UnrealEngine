// Copyright Epic Games, Inc. All Rights Reserved.


#include "AIAssistantCommands.h"

#include "AIAssistantStyle.h"


#define LOCTEXT_NAMESPACE "FAIAssistantModule"


FAIAssistantCommands::FAIAssistantCommands() :
	TCommands<FAIAssistantCommands>(TEXT("AIAssistant"), NSLOCTEXT("Contexts", "AIAssistant", "Assistant"), NAME_None, FAIAssistantStyle::GetStyleSetName())
{
}


/*virtual*/ void FAIAssistantCommands::RegisterCommands()
{
	UI_COMMAND(OpenAIAssistantTab, "Unreal Assistant", "Open the Unreal Assistant", EUserInterfaceActionType::Button, FInputChord());
	UI_COMMAND(SummonAIAssistantTab, "Summon Assistant", "Summon or dismiss the Assistant", EUserInterfaceActionType::Button, FInputChord(EModifierKey::Alt, EKeys::F1));
	UI_COMMAND(AISlateQueryCommand, "Query UI with Assistant", "Query the UI widget under the mouse with the Assistant", EUserInterfaceActionType::Button, FInputChord(EKeys::F1));
}


#undef LOCTEXT_NAMESPACE
