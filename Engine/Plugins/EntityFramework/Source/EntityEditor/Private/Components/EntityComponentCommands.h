// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Framework/Commands/Commands.h"

/** The Commands for the component menu */
class FEntityComponentCommands
	: public TCommands<FEntityComponentCommands>
{
public:

	/** Default constructor. */
	FEntityComponentCommands();

	/** Initialize commands */
	virtual void RegisterCommands() override;

	/** A Command for removing the component */
	TSharedPtr<FUICommandInfo> RemoveComponent;
	
	/** Push the current state of the Object to the parent Object to override it */
	TSharedPtr<FUICommandInfo> OverrideAllObjectProperties;
	
	/** Push the current state of the Property to the parent Object property to override it */
	TSharedPtr<FUICommandInfo> OverrideProperty;
	
	/** Reset the active property to default */
	TSharedPtr<FUICommandInfo> ResetPropertyToDefault;
	
	/** Clears an active override */
	TSharedPtr<FUICommandInfo> ClearOverride;

	/** Open Loose Property Fixup Tool */
	TSharedPtr<FUICommandInfo> OpenLoosePropertyFixupTool;
};
