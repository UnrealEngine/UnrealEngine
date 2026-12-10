// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "DataflowToolsCommands.h"
#include "DataflowToolsStyle.h"
#include "Dataflow/DataflowTemplateRegistry.h"
#include "InputCoreTypes.h"
#include "Textures/SlateIcon.h"

#define LOCTEXT_NAMESPACE "DataflowToolsCommands"

FDataflowToolsCommands::FDataflowToolsCommands() :
	TCommands<FDataflowToolsCommands>(
		"DataflowToolsCommands",
		NSLOCTEXT("Contexts", "DataflowToolsCommands", "Dataflow Tools Extension"),
		NAME_None,
		FDataflowToolsStyle::Get()->GetStyleSetName()
		)
{
}

void FDataflowToolsCommands::RegisterCommands()
{
	UI_COMMAND(BeginDataflowTools, "DataflowTools", "Dataflow Tools", EUserInterfaceActionType::ToggleButton, FInputChord());
}

TSharedPtr<FUICommandInfo> FDataflowToolsCommands::FindOrAddTemplateToolCommand(const FDataflowTemplateOption& Template)
{
	if (!IsRegistered())
	{
		return nullptr;
	}

	FDataflowToolsCommands& Commands = Get();

	// The template path is unique and stable across queries
	const FName CommandName(*(TEXT("BeginDataflowTemplateTool_") + Template.TemplateId.ToString()));
	if (const TSharedPtr<FUICommandInfo>* ExistingCommand = Commands.TemplateToolCommands.Find(CommandName))
	{
		return *ExistingCommand;
	}

	TSharedPtr<FUICommandInfo> NewCommand;
	FUICommandInfo::MakeCommandInfo(
		Commands.AsShared(),
		NewCommand,
		CommandName,
		Template.DisplayName,
		Template.Tooltip,
		FSlateIcon(),
		EUserInterfaceActionType::ToggleButton,
		FInputChord());

	Commands.TemplateToolCommands.Add(CommandName, NewCommand);
	return NewCommand;
}

#undef LOCTEXT_NAMESPACE