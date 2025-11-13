// Copyright Epic Games, Inc. All Rights Reserved.

#include "SandboxedEditingCommands.h"

#include "Styling/AppStyle.h"

#define LOCTEXT_NAMESPACE "FSandboxedEditingCommands"

namespace UE::SandboxedEditing
{
FSandboxedEditingCommands::FSandboxedEditingCommands()
	: TCommands<FSandboxedEditingCommands>
	(
		"SandboxedEditing",
		NSLOCTEXT("Contexts", "SandboxedEditing", "SandboxedEditing"),
		"LevelEditor",
		FAppStyle::GetAppStyleSetName()
	)
{}

void FSandboxedEditingCommands::RegisterCommands()
{
	UI_COMMAND(OpenCreateNewSandboxDialog,
		"New Sandbox", "Creates a new sandbox for asset modifications.", EUserInterfaceActionType::Button, FInputChord()
		);
	UI_COMMAND(LeaveSandbox,
		"Leave Sandbox", "Leaves the active sandbox without persisting.", EUserInterfaceActionType::Button, FInputChord()
		);
	UI_COMMAND(PersistAll,
		"Persist All", "Persists all changes.", EUserInterfaceActionType::Button, FInputChord()
		);
	UI_COMMAND(DiscardAll,
		"Discard All", "Discards all changes.", EUserInterfaceActionType::Button, FInputChord()
		);
}
}

#undef LOCTEXT_NAMESPACE