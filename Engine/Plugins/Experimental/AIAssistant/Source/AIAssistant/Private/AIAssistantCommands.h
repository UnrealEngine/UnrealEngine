// Copyright Epic Games, Inc. All Rights Reserved.


#pragma once


#include "Framework/Commands/Commands.h"

#include "AIAssistantStyle.h"


//
// FAIAssistantCommands
//


class FAIAssistantCommands : public TCommands<FAIAssistantCommands>
{
public:

	
	FAIAssistantCommands()
		: TCommands<FAIAssistantCommands>(TEXT("AIAssistant"), NSLOCTEXT("Contexts", "AIAssistant", "AIAssistant Plugin"), NAME_None, FAIAssistantStyle::GetStyleSetName())
	{
	}

	// TCommands<> interface
	virtual void RegisterCommands() override;

	
	TSharedPtr<FUICommandInfo> OpenPluginWindow;
};