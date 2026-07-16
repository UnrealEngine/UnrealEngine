// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Framework/Commands/Commands.h"

class FControlRigConstraintsCommands : public TCommands<FControlRigConstraintsCommands>
{
public:

	FControlRigConstraintsCommands();

	//~ Begin TCommands Interface
	virtual void RegisterCommands() override;
	//~ End TCommands Interface

	/** Exchanges the constraint's parent with its (last) child. */
	TSharedPtr<FUICommandInfo> SwapChildrenAndParent;

	/** Sets the constraint's children to the current viewport selection. */
	TSharedPtr<FUICommandInfo> PickChildrenFromSelection;
	/** Sets the constraint's parent to the current viewport selection. */
	TSharedPtr<FUICommandInfo> PickParentFromSelection;

	/** Creates the constraint from the configured parent and children. */
	TSharedPtr<FUICommandInfo> CreateConstraint;

	/** Sets the selection auto mode to None (no auto-fill). */
	TSharedPtr<FUICommandInfo> SetAutoModeNone;
	/** Sets the selection auto mode to AutoChild. */
	TSharedPtr<FUICommandInfo> SetAutoChild;
	/** Sets the selection auto mode to AutoParent. */
	TSharedPtr<FUICommandInfo> SetAutoParent;
	/** Sets the selection auto mode to Cycle. */
	TSharedPtr<FUICommandInfo> SetAutoCycle;
};
