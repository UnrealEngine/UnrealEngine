// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Framework/Commands/Commands.h"

class FPVEditorCommands : public TCommands<FPVEditorCommands>
{
public:
	FPVEditorCommands();

	// ~Begin TCommands<> interface
	virtual void RegisterCommands() override;
	// ~End TCommands<> interface

	TSharedPtr<FUICommandInfo> Export;
	
	TSharedPtr<FUICommandInfo> ShowMannequin;
};