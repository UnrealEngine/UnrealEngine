// Copyright Epic Games, Inc. All Rights Reserved.

#include "SActiveSandboxFileChanges.h"

#include "Features/Browser/Commands/FileStateActions/FileStateCommands.h"
#include "Features/Browser/ViewModels/Active/ActiveSandboxDetailsViewModel.h"
#include "Features/Browser/ViewModels/FileState/FileStateItem.h"
#include "Features/Browser/ViewModels/Persist/PersistSandboxViewModel.h"
#include "Features/Browser/Views/Menu/FileStateMenuUtils.h"
#include "Features/Browser/Widgets/Shared/FileState/SFileStateListView.h"
#include "Features/Browser/Widgets/Shared/FileState/SFilterableFileStateListView.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"

#define LOCTEXT_NAMESPACE "SActiveSandboxFileChanges"

namespace UE::SandboxedEditing
{
void SActiveSandboxFileChanges::Construct(
	const FArguments& InArgs, const FViewModels& InViewModels
	)
{
	PersistViewModel = InViewModels.PersistViewModel;
	CommandList = InArgs._CommandList;
	
	ChildSlot
	[
		SAssignNew(FileActionWidget, SFilterableFileStateListView, InViewModels.FileActionsViewModel, InViewModels.FilterViewModel)
		.ColumnFactories(InArgs._ColumnFactories)
		.NoChangesText(LOCTEXT("NoItems", "File changes appear here once you edit, add, or remove a file."))
		.OnContextMenuOpening(this, &SActiveSandboxFileChanges::MakeFileChangeContextMenu)	
	];
	
	BindCommands(InViewModels);
}

TSharedPtr<SWidget> SActiveSandboxFileChanges::MakeFileChangeContextMenu()
{
	FMenuBuilder Menu(true, CommandList);
	
	FFileStateCommands& FileStateCommands = FFileStateCommands::Get();
	
	Menu.BeginSection(TEXT("Actions"), LOCTEXT("FileActions", "File Actions"));
	Menu.AddMenuEntry(FileStateCommands.PersistSelected);
	Menu.EndSection();
	
	FileStateCommandBindings->AppendMenu(Menu);
	
	return Menu.MakeWidget();
}

void SActiveSandboxFileChanges::BindCommands(const FViewModels& InViewModels)
{
	FileStateCommandBindings = MakeUnique<FFileStateCommandBindings>(
		InViewModels.ActiveSandboxViewModel->GetSandboxPath(), 
		FileStateMenu::MakeSelectedFilesAttribute(FileActionWidget->GetListView().ToSharedRef())
		);
	
	if (!CommandList)
	{
		return;
	}
	
	FFileStateCommands& FileStateCommands = FFileStateCommands::Get();
	CommandList->MapAction(FileStateCommands.PersistSelected,
		FExecuteAction::CreateSP(this, &SActiveSandboxFileChanges::HandlePersistSelected),
		FCanExecuteAction::CreateSP(this, &SActiveSandboxFileChanges::CanPersistSelected)
		);
}

void SActiveSandboxFileChanges::HandlePersistSelected() const
{
	if (CanPersistSelected())
	{
		PersistViewModel->StartPersistWorkflowForActiveSandbox(
			FileStateMenu::TransformSelectedItems(FileActionWidget->GetListView().ToSharedRef())
			);
	}
}

bool SActiveSandboxFileChanges::CanPersistSelected() const
{
	return PersistViewModel->CanStartPersistWorkflowForActiveSandbox();
}
}

#undef LOCTEXT_NAMESPACE