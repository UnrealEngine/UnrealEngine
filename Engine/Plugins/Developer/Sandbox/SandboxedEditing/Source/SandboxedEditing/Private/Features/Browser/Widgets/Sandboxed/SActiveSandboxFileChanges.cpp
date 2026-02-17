// Copyright Epic Games, Inc. All Rights Reserved.

#include "SActiveSandboxFileChanges.h"

#include "Features/Browser/ViewModels/Active/ActiveSandboxDetailsViewModel.h"
#include "Features/Browser/ViewModels/FileState/FileStateItem.h"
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
	ActiveSandboxViewModel = InViewModels.ActiveSandboxViewModel;
	
	ChildSlot
	[
		SAssignNew(FileActionWidget, SFilterableFileStateListView, InViewModels.FileActionsViewModel, InViewModels.FilterViewModel)
		.ColumnFactories(InArgs._ColumnFactories)
		.NoChangesText(LOCTEXT("NoItems", "File changes appear here once you edit, add, or remove a file."))
		.OnContextMenuOpening(this, &SActiveSandboxFileChanges::MakeFileChangeContextMenu)	
	];
	
	FileStateCommandBindings = MakeUnique<FFileStateCommandBindings>(
		ActiveSandboxViewModel->GetSandboxPath(), 
		FileStateMenu::MakeSelectedFilesAttribute(FileActionWidget->GetListView().ToSharedRef())
		);
}

TSharedPtr<SWidget> SActiveSandboxFileChanges::MakeFileChangeContextMenu()
{
	FMenuBuilder Menu(true, nullptr);
	
	FileStateCommandBindings->AppendMenu(Menu);
	
	return Menu.MakeWidget();
}
}

#undef LOCTEXT_NAMESPACE