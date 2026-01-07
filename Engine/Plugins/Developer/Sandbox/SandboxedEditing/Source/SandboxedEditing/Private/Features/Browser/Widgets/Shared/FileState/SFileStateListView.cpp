// Copyright Epic Games, Inc. All Rights Reserved.

#include "SFileStateListView.h"

#include "SandboxedEditingStyle.h"
#include "SFileStateListRow.h"
#include "Features/Browser/ViewModels/FileState/IFileStateColumnWidgetFactory.h"
#include "Features/Browser/ViewModels/FileState/IFileStateViewModel.h"
#include "Widgets/Views/SHeaderRow.h"

namespace UE::SandboxedEditing
{
void SFileStateListView::Construct(const FArguments& InArgs, const TSharedRef<IFileStateViewModel>& InViewModel)
{
	ViewModel = InViewModel;
	ColumnFactories = InArgs._ColumnFactories;
	HighlightText = InArgs._HighlightText;
	
	ChildSlot
	[
		SAssignNew(ListView, SListView<TSharedPtr<FFileStateItem>>)
		.ListItemsSource(&ViewModel->GetItems())
		.OnGenerateRow(this, &SFileStateListView::OnGenerateRow)
		.SelectionMode(ESelectionMode::None)
		.HeaderRow(MakeHeaderRow())
	];
	
	ViewModel->OnItemsChanged().AddSP(ListView.ToSharedRef(), &SListView<TSharedPtr<FFileStateItem>>::RequestListRefresh);
}

TSharedRef<SHeaderRow> SFileStateListView::MakeHeaderRow()
{
	const TSharedRef<SHeaderRow> HeaderRow = SNew(SHeaderRow);
		
	for (FName ColumnId : ViewModel->GetDisplayedColumns())
	{
		if (const TSharedRef<IFileStateColumnWidgetFactory>* Factory = ColumnFactories.Find(ColumnId))
		{
			HeaderRow->AddColumn(Factory->Get().MakeColumnArguments());
		}
	}
	
	return HeaderRow;
}

TSharedRef<ITableRow> SFileStateListView::OnGenerateRow(TSharedPtr<FFileStateItem> InItem, const TSharedRef<STableViewBase>& InOwnerTable) const
{
	check(InItem);
	const FMargin Padding = FSandboxedEditingStyle::Get().GetMargin("SandboxedEditing.FileActions.RowPadding");
	
	return SNew(SFileStateListRow, InItem.ToSharedRef(), InOwnerTable)
		.ColumnFactories(ColumnFactories)
		.Padding(Padding)
		.HighlightText(HighlightText);
}
}
