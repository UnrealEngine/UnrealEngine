// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Framework/Commands/Commands.h"

//////////////////////////////////////////////////////////////////////
//

class FConversationEditorCommonCommands : public TCommands<FConversationEditorCommonCommands>
{
public:
	FConversationEditorCommonCommands();

	TSharedPtr<FUICommandInfo> SearchConversation;

	/** Initialize commands */
	virtual void RegisterCommands() override;
};

//////////////////////////////////////////////////////////////////////
//

class FConversationDebuggerCommands : public TCommands<FConversationDebuggerCommands>
{
public:
	FConversationDebuggerCommands();

	TSharedPtr<FUICommandInfo> PausePlaySession;
	TSharedPtr<FUICommandInfo> ResumePlaySession;
	TSharedPtr<FUICommandInfo> StopPlaySession;

	/** Initialize commands */
	virtual void RegisterCommands() override;
};

