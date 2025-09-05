// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Framework/Commands/Commands.h"
#include "ControlRigEditorStyle.h"

class FRigDependencyGraphCommands : public TCommands<FRigDependencyGraphCommands>
{
public:
	FRigDependencyGraphCommands() : TCommands<FRigDependencyGraphCommands>
	(
		"ControlRigDependencyGraph",
		NSLOCTEXT("Contexts", "RigDependencyGraph", "Dependencies"),
		NAME_None, // "MainFrame" // @todo Fix this crash
		FControlRigEditorStyle::Get().GetStyleSetName() // Icon Style Set
	)
	{}
	
	/* frames the selection in the graph */
	TSharedPtr<FUICommandInfo> FrameSelection;

	/* Show parent-child relationships */
	TSharedPtr< FUICommandInfo > ShowParentChildRelationships;

	/* Show instruction based relationships */
	TSharedPtr< FUICommandInfo > ShowInstructionRelationships;

	/* Syncs the content with other views */
	TSharedPtr< FUICommandInfo > SyncContent;

	/* select all nodes */
	TSharedPtr<FUICommandInfo> SelectAllNodes;

	/* select the input nodes of the current selection */
	TSharedPtr<FUICommandInfo> SelectInputNodes;

	/* select the output nodes of the current selection */
	TSharedPtr<FUICommandInfo> SelectOutputNodes;

	/* select the complete node island */
	TSharedPtr<FUICommandInfo> SelectNodeIsland;

	/* remove all nodes */
	TSharedPtr<FUICommandInfo> RemoveAllNodes;

	/* remove selected nodes */
	TSharedPtr<FUICommandInfo> RemoveSelected;

	/* isolate selected nodes */
	TSharedPtr<FUICommandInfo> IsolateSelected;

	/* remove unrealted nodes */
	TSharedPtr<FUICommandInfo> RemoveUnrelated;

	/* sync the view with the hierarchy */
	TSharedPtr<FUICommandInfo> SyncWithHierarchy;

	/* starts a layout simulation to relax the nodes */
	TSharedPtr<FUICommandInfo> RunLayoutSimulation;

	/* cancel an ongoing layout simulation */
	TSharedPtr<FUICommandInfo> CancelLayoutSimulation;

	/* search nodes by name */
	TSharedPtr<FUICommandInfo> FindNodesByName;

	/**
	 * Initialize commands
	 */
	virtual void RegisterCommands() override;
};
