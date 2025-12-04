// Copyright Epic Games, Inc. All Rights Reserved.

#include "SSandboxedEditingBrowser.h"

#include "Features/Browser/Commands/BrowserCommandBindings.h"
#include "Framework/Commands/GenericCommands.h"
#include "GenericBrowser/SSessionBrowserFrame.h"
#include "List/SSandboxListView.h"
#include "Misc/MessageDialog.h"
#include "SBrowserControls.h"
#include "SBrowserFilters.h"
#include "SBrowserSandboxDetails.h"
#include "Features/Browser/ViewModels/List/FilterSandboxViewModel.h"
#include "Utils/BreakBehavior.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "SSandboxedEditingBrowser"

namespace UE::SandboxedEditing
{
void SSandboxedEditingBrowser::Construct(const FArguments& InArgs, const FViewModels& InViewModels)
{
	ControlsViewModel = InViewModels.ControlsViewModel;
	CommandList = InArgs._CommandList;
	
	const SSandboxListView::FViewModels ListViewModels { InViewModels.ListViewModel, InViewModels.ControlsViewModel };
	const TSharedRef<SSandboxListView> ListViewRef = SNew(SSandboxListView, ListViewModels)
		.ColumnFactories(InArgs._ColumnFactories)
		.HighlightText(InViewModels.FilterSandboxViewModel, &FFilterSandboxViewModel::GetSearchText);
	ListView = ListViewRef;
	
	ChildSlot
	[
		SNew(SSessionBrowserFrame)
		.ControlContent() [ SNew(SBrowserControls, InViewModels.ControlsViewModel).CommandList(InArgs._CommandList) ]
		.SearchContent() [ SNew(SBrowserFilters, InViewModels.FilterSandboxViewModel)]
		.SessionContent() [ ListViewRef ]
		.DetailsContent()
		[
			SNew(SBrowserSandboxDetails, InViewModels.MetaDataViewModel)
			.SandboxPath(ListViewRef, &SSandboxListView::GetSelectedItem)
			.NumSelected(ListViewRef, &SSandboxListView::NumSelected)
		]
	];
	
	BindCommands();
}

void SSandboxedEditingBrowser::BindCommands()
{
	if (!CommandList)
	{
		return;
	}
	
	FGenericCommands& GenericCommands = FGenericCommands::Get();
	CommandList->MapAction(
		GenericCommands.Delete, 
		FExecuteAction::CreateSP(this, &SSandboxedEditingBrowser::HandleDeleteSelection), 
		FCanExecuteAction::CreateSP(this, &SSandboxedEditingBrowser::CanDeleteSelection)
		);
}

void SSandboxedEditingBrowser::HandleDeleteSelection() const
{
	if (CanDeleteSelection())
	{
		const EAppReturnType::Type Result = FMessageDialog::Open(
			EAppMsgType::YesNo, 
			FText::Format(LOCTEXT("Delete.MessageFmt", "Are you sure you want to delete {0} {0}|plural(one=sandbox,other=sandboxes)?"), ListView->NumSelected()),
			FText::Format(LOCTEXT("Delete.TitleFmt", "Delete {0}|plural(one=sandbox,other=sandboxes)"), ListView->NumSelected())
			);
		if (Result != EAppReturnType::Yes)
		{
			return;
		}
		
		ListView->ForEachSelectedItem([this](const FString& InRootPath)
		{
			ControlsViewModel->DeleteSandbox(InRootPath);
			return EBreakBehavior::Continue;
		});
	}
}

bool SSandboxedEditingBrowser::CanDeleteSelection() const
{
	if (ListView->NumSelected() == 0)
	{
		return false;
	}
	
	bool bCanDelete = true;
	ListView->ForEachSelectedItem([this, &bCanDelete](const FString& InRootPath)
	{
		bCanDelete &= ControlsViewModel->CanDeleteSandbox(InRootPath);
		return bCanDelete ? EBreakBehavior::Continue : EBreakBehavior::Break;
	});
	
	return bCanDelete;
}
}

#undef LOCTEXT_NAMESPACE