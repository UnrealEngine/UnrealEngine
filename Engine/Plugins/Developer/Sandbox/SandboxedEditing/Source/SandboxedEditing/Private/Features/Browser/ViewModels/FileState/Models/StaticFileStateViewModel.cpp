// Copyright Epic Games, Inc. All Rights Reserved.

#include "StaticFileStateViewModel.h"

#include "Features/Browser/ViewModels/FileState/FilterFileStateViewModel.h"

namespace UE::SandboxedEditing
{
FStaticFileStateViewModel::FStaticFileStateViewModel(
	TMap<FName, TSharedRef<IFileStateColumnBehavior>> InColumns,
	TArray<TSharedPtr<FFileStateItem>> InItems,
	TSharedPtr<FFilterFileStateViewModel> InFilterViewModel
	)
	: Columns(MoveTemp(InColumns))
	, FilterViewModel(MoveTemp(InFilterViewModel))
	, AllUnfilteredItems(MoveTemp(InItems))
	, FilteredItems(AllUnfilteredItems)
{
	if (FilterViewModel)
	{
		FilterViewModel->OnFilterChanged().AddRaw(this, &FStaticFileStateViewModel::NotifyItemsChanged);
	}
}

FStaticFileStateViewModel::~FStaticFileStateViewModel()
{
	if (FilterViewModel)
	{
		FilterViewModel->OnFilterChanged().RemoveAll(this);
	}
}

TArray<FName> FStaticFileStateViewModel::GetDisplayedColumns() const
{
	TArray<FName> ColumnNames;
	Columns.GenerateKeyArray(ColumnNames);
	return ColumnNames;
}

void FStaticFileStateViewModel::NotifyItemsChanged()
{
	FilterItems();
	OnItemsChangedDelegate.Broadcast();
}

void FStaticFileStateViewModel::FilterItems()
{
	if (!FilterViewModel)
	{
		FilteredItems = AllUnfilteredItems;
		return;
	}
	
	FilteredItems.Empty(AllUnfilteredItems.Num());
	
	for (const TSharedPtr<FFileStateItem>& Item : AllUnfilteredItems)
	{
		if (ensure(Item) && FilterViewModel->PassesFilter(Item.ToSharedRef()))
		{
			FilteredItems.Add(Item);
		}
	}
}
}
