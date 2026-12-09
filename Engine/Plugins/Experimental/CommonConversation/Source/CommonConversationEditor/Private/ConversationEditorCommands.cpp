// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "ConversationEditorCommands.h"
#include "Styling/AppStyle.h"

#define LOCTEXT_NAMESPACE "ConversationEditorCommands"

//////////////////////////////////////////////////////////////////////
//

FConversationEditorCommonCommands::FConversationEditorCommonCommands()
	: TCommands<FConversationEditorCommonCommands>("ConversationEditor.Common", LOCTEXT("ComversationEditorCommandsLabel", "Conversation Editor"), NAME_None, FAppStyle::GetAppStyleSetName())
{
}

void FConversationEditorCommonCommands::RegisterCommands()
{
	UI_COMMAND(SearchConversation, "Search", "Search this conversation bank.", EUserInterfaceActionType::Button, FInputChord(EModifierKey::Control, EKeys::F));
}

//////////////////////////////////////////////////////////////////////
//

FConversationDebuggerCommands::FConversationDebuggerCommands()
	: TCommands<FConversationDebuggerCommands>("ConversationEditor.Debugger", LOCTEXT("Debugger", "Debugger"), NAME_None, FAppStyle::GetAppStyleSetName())
{
}

void FConversationDebuggerCommands::RegisterCommands()
{
	UI_COMMAND(PausePlaySession, "Pause", "Pause simulation", EUserInterfaceActionType::Button, FInputChord());
	UI_COMMAND(ResumePlaySession, "Resume", "Resume simulation", EUserInterfaceActionType::Button, FInputChord() );
	UI_COMMAND(StopPlaySession, "Stop", "Stop simulation", EUserInterfaceActionType::Button, FInputChord());
}

#undef LOCTEXT_NAMESPACE
