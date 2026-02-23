// Copyright Epic Games, Inc. All Rights Reserved.

#include "FileStateCommands.h"

#include "SandboxedEditingStyle.h"

#define LOCTEXT_NAMESPACE "FFileStateCommands"

namespace UE::SandboxedEditing
{
FFileStateCommands::FFileStateCommands()
	: TCommands(
		TEXT("FileState"), 
		LOCTEXT("Description", "Commands relevant to the sandbox browser"), 
		TEXT("Browser"), 
		FSandboxedEditingStyle::Get().GetStyleSetName()
	)
{}

void FFileStateCommands::RegisterCommands()
{
	UI_COMMAND(ShowRootInExplorer, "Open sandbox folder", "Shows sandbox root directory in the system file manager.", EUserInterfaceActionType::Button, FInputChord())
	UI_COMMAND(ShowFileInExplorer, "Open in file manager", "Shows the file's sandboxed counterpart in the system file manager.", EUserInterfaceActionType::Button, FInputChord())
}
}

#undef LOCTEXT_NAMESPACE
