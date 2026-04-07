// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Features/Browser/ViewModels/FileState/IFileStateViewModel.h"

namespace UE::SandboxedEditing
{
class FFilterFileStateViewModel;
class IFileStateColumnBehavior;
class FSandboxListItem;

/**
 * Initialized with items at construction. 
 * 
 * The item array is not directly mutated by this class (TODO except for sorting columns). 
 * Subclasses may mutate the item array.
 * This can serve as a base implementation for more dynamic models.
 */
class FStaticFileStateViewModel : public IFileStateViewModel
{
public:
	
	explicit FStaticFileStateViewModel(
		TMap<FName, TSharedRef<IFileStateColumnBehavior>> InColumns,
		TArray<TSharedPtr<FFileStateItem>> InItems = {},
		TSharedPtr<FFilterFileStateViewModel> InFilterViewModel = nullptr
		);
	virtual ~FStaticFileStateViewModel() override;
	
	//~ Begin IFileStateViewModel Interface
	virtual const TArray<TSharedPtr<FFileStateItem>>& GetItems() const override { return FilteredItems; }
	virtual TArray<FName> GetDisplayedColumns() const override;
	virtual FSimpleMulticastDelegate& OnItemsChanged() override { return OnItemsChangedDelegate; }
	//~ End IFileStateViewModel Interface

protected:
	
	/** All columns that can ever be displayed. */
	const TMap<FName, TSharedRef<IFileStateColumnBehavior>> Columns;
	
	/** Optional filter model. */
	const TSharedPtr<FFilterFileStateViewModel> FilterViewModel;
	
	/** The items to display. */
	TArray<TSharedPtr<FFileStateItem>> AllUnfilteredItems;
	
	/** Called by subclasses when they have changed AllUnfilteredItems. */
	void NotifyItemsChanged();
	
private:
	
	/**
	 * Dummy to fulfill the interface requirements. Can be used by subclasses. 
	 * TODO when sorting column is implemented, this can be invoked.
	 */
	FSimpleMulticastDelegate OnItemsChangedDelegate;
	
	/** A filtered version of AllUnfilteredItems. */
	TArray<TSharedPtr<FFileStateItem>> FilteredItems;
	
	/** Refilters the items. */
	void FilterItems();
};
}

