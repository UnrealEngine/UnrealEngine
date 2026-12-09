// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Graph/MovieGraphSharedWidgets.h"
#include "UObject/WeakInterfacePtr.h"

class IMovieGraphModifierNodeInterface;

/**
 * Lists out the collections that have been chosen for a specific modifier node.
 *
 * The collections are read and removed either through a modifier node (WeakModifierInterface), or through the OnGetCollections and
 * OnRemoveCollection delegates for any other node that chooses collections. Enable/disable checkboxes are shown for a modifier node, and
 * for other nodes when OnGetCollectionEnabled is set.
 */
class SMovieGraphModifierCollectionsList final : public SCompoundWidget
{
public:
	DECLARE_DELEGATE_RetVal(TArray<FName>, FOnGetCollections);
	DECLARE_DELEGATE_OneParam(FOnRemoveCollection, FName);
	DECLARE_DELEGATE_RetVal_OneParam(bool, FOnGetCollectionEnabled, FName);
	DECLARE_DELEGATE_TwoParams(FOnSetCollectionEnabled, FName, bool);

	SLATE_BEGIN_ARGS(SMovieGraphModifierCollectionsList) { }
		/** The modifier node that is associated with the collections. Used if OnGetCollections and OnRemoveCollection aren't set. */
		SLATE_ATTRIBUTE(TWeakInterfacePtr<IMovieGraphModifierNodeInterface>, WeakModifierInterface)

		/** Gets the names of the collections to list. */
		SLATE_EVENT(FOnGetCollections, OnGetCollections)

		/** Removes the collection with the given name. Called in a transaction. */
		SLATE_EVENT(FOnRemoveCollection, OnRemoveCollection)

		/** The name of the transaction that removes collections. If empty, "Remove Collections from Modifier" is used. */
		SLATE_ARGUMENT(FText, RemoveCollectionsTransactionText)

		/**
		 * Gets whether the collection with the given name is enabled. Used if WeakModifierInterface isn't set; when set, enable/disable checkboxes
		 * are shown.
		 */
		SLATE_EVENT(FOnGetCollectionEnabled, OnGetCollectionEnabled)

		/** Enables or disables the collection with the given name. Called in a transaction. Used with OnGetCollectionEnabled. */
		SLATE_EVENT(FOnSetCollectionEnabled, OnSetCollectionEnabled)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	/** Refreshes the widget and its internal data source. */
	void Refresh();

	//~ Begin SWidget interface
	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;
	//~ End SWidget interface

private:
	static FText GetCollectionRowText(const FName CollectionName);

	/** Refreshes the list's data source to reflect the data model. */
	void RefreshListDataSource();

private:
	/** The data source for the list view. Modifiers don't expose a direct pointer to the array of collections, which is required by the list view. */
	TArray<FName> ListDataSource;
	
	/** The modifier node associated with this widget (if any). */
	TWeakInterfacePtr<IMovieGraphModifierNodeInterface> WeakModifierInterface;

	/** Gets the collections to list. */
	FOnGetCollections OnGetCollections;

	/** Removes a collection. */
	FOnRemoveCollection OnRemoveCollection;

	/** Gets whether a collection is enabled. */
	FOnGetCollectionEnabled OnGetCollectionEnabled;

	/** Enables or disables a collection. */
	FOnSetCollectionEnabled OnSetCollectionEnabled;

	/** Displays the collections which have been chosen. */
	TSharedPtr<SMovieGraphSimpleList<FName>> CollectionsList;
};
