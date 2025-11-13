// Copyright Epic Games, Inc. All Rights Reserved.

#include "CommandMappings.h"

#include "Notifications.h"
#include "SandboxedEditingCommands.h"
#include "Framework/Commands/UICommandList.h"
#include "ViewModels/SandboxSystemViewModel.h"
#include "Widgets/Dialogues/SCreateNewSandbox.h"

namespace UE::SandboxedEditing
{
FCommandMappings::FCommandMappings(const TSharedRef<FSandboxSystemViewModel>& InSandboxViewModel)
	: SandboxViewModel(InSandboxViewModel)
	, CommandList(MakeShared<FUICommandList>())
{
	FSandboxedEditingCommands::Register();
	
	FSandboxedEditingCommands& Commands = FSandboxedEditingCommands::Get();
	
	CommandList->MapAction(
		Commands.OpenCreateNewSandboxDialog,
		FExecuteAction::CreateStatic(&ShowNewSandboxModal, InSandboxViewModel.ToSharedPtr())
		);
	
	CommandList->MapAction(
		Commands.LeaveSandbox,
		FExecuteAction::CreateRaw(this, &FCommandMappings::HandleLeaveSandbox),
		FCanExecuteAction::CreateSP(InSandboxViewModel, &FSandboxSystemViewModel::CanLeaveSandbox)
		);

	CommandList->MapAction(
		Commands.PersistAll,
		FExecuteAction::CreateRaw(this, &FCommandMappings::HandlePersistAll),
		FCanExecuteAction::CreateSP(InSandboxViewModel, &FSandboxSystemViewModel::CanPersistAllChanges)
	);

	CommandList->MapAction(
		Commands.DiscardAll,
		FExecuteAction::CreateRaw(this, &FCommandMappings::HandleDiscardAll),
		FCanExecuteAction::CreateSP(InSandboxViewModel, &FSandboxSystemViewModel::CanDiscardAllChanges)
	);
}

FCommandMappings::~FCommandMappings()
{
	FSandboxedEditingCommands::Unregister();
}

void FCommandMappings::HandleLeaveSandbox()
{
	const FString SandboxName = SandboxViewModel->GetActiveSandboxName();
	SandboxViewModel->LeaveSandbox();

	if (!SandboxName.IsEmpty()) // We expect this to be true
	{
		ShowLeftSandbox(*SandboxName);
	}
}

void FCommandMappings::HandlePersistAll()
{
	SandboxViewModel->PersistAllChanges();
}

void FCommandMappings::HandleDiscardAll()
{
	SandboxViewModel->DiscardAllChanges();
}
}
