// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Features/Browser/ViewModels/Columns/IColumnBehavior.h"
#include "Features/Browser/Widgets/Unsandboxed/List/Columns/SandboxColumns.h"
#include "Framework/Models/SandboxSystemModel.h"
#include "Templates/UnrealTemplate.h"
#include "Widgets/Views/SHeaderRow.h"

namespace UE::SandboxedEditing
{
class FFilterSandboxViewModel;
class FSandboxListItem;

/** Decides what is displayed in SSandboxListView. */
class FSandboxListViewModel : public FNoncopyable
{
public:
	
	explicit FSandboxListViewModel(
		const TSharedRef<FSandboxSystemModel>& InSandboxModel, const TSharedRef<FFilterSandboxViewModel>& InFilterViewModel,
		TMap<FName, TSharedRef<ISandboxColumnBehavior>> InColumns
		);
	~FSandboxListViewModel();
	
	/** @return The items to display */
	const TArray<TSharedPtr<FSandboxListItem>>& GetItems() const { return FilteredItems; }
	
	/** @return The columns that should be displayed. */
	TArray<FName> GetDisplayedColumns() const;
	
	/** @return The priority with which the column is sorted. */
	EColumnSortPriority::Type GetSortPriority(FName InColumnName) const;
	/** @return How the column is sorted */
	EColumnSortMode::Type GetSortMode(FName InColumnName) const;
	/** Changes the sort mode for the given column */
	void SetSortMode(const EColumnSortPriority::Type InSortPriority, const FName& ColumnId, const EColumnSortMode::Type InSortMode);
	
	/** Invoked when the displayed items changes (added / removed / sorted).*/
	FSimpleMulticastDelegate& OnItemsChanged() { return OnItemsChangedDelegate; }
	
private:
	
	/** The shared sandbox model. */
	const TSharedRef<FSandboxSystemModel> SandboxModel;
	/** Used to filter the items. */
	const TSharedRef<FFilterSandboxViewModel> FilterViewModel;
	
	/** All columns that can ever be displayed. */
	const TMap<FName, TSharedRef<ISandboxColumnBehavior>> Columns;
	
	/** Contains all items. */
	TArray<TSharedPtr<FSandboxListItem>> AllUnfilteredItems;
	/** A filtered version of AllUnfilteredItems. */
	TArray<TSharedPtr<FSandboxListItem>> FilteredItems;
	
	/** Invoked when the displayed items changes (added / removed / sorted).*/
	FSimpleMulticastDelegate OnItemsChangedDelegate;
	
	/** Updates AllUnfilteredItems from the model. Tries to retain preexisting items. */
	void RefreshItems();
	
	/**  */
	void FilterItems();
	
	/** Sorts the items. */
	void SortItems();
};
}

