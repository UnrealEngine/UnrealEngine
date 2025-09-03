// Copyright Epic Games, Inc. All Rights Reserved.


#pragma once


#include "Framework/Commands/Commands.h"


//
// FAIAssistantCommands
//


class FAIAssistantCommands : public TCommands<FAIAssistantCommands>
{
public:

	
	FAIAssistantCommands();
	

	// TCommands<> interface
	virtual void RegisterCommands() override;

	
	TSharedPtr<FUICommandInfo> OpenPluginTabCommand;
	TSharedPtr<FUICommandInfo> SlateQueryCommand; // ..key event can be configured in Editor Preferences -> Keyboard Shortcuts
};