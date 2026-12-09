// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "UObject/WeakInterfacePtr.h"
#include "Widgets/SCompoundWidget.h"

class IMovieGraphModifierNodeInterface;

/**
 * A widget which displays the header for modifier collections in the details panel.
 *
 * The collections are read and added either through a modifier node (WeakModifierInterface), or through the OnGetCollections and
 * OnAddCollection delegates for any other node that chooses collections (CollectionsOwner is then the node).
 */
class SMovieGraphCollectionsHeaderWidget final : public SCompoundWidget
{
public:
	DECLARE_DELEGATE_OneParam(FOnCollectionPicked, FName);
	DECLARE_DELEGATE_RetVal(TArray<FName>, FOnGetCollections);
	DECLARE_DELEGATE_OneParam(FOnAddCollection, FName);

	SLATE_BEGIN_ARGS(SMovieGraphCollectionsHeaderWidget) { }
		/** The modifier node that is associated with the collections. Used for any of CollectionsOwner, OnGetCollections, and OnAddCollection that aren't set. */
		SLATE_ATTRIBUTE(TWeakInterfacePtr<IMovieGraphModifierNodeInterface>, WeakModifierInterface)

		/** The object (in a graph) that chooses the collections. Collections can be picked from its graph and the graph's subgraphs. */
		SLATE_ARGUMENT(TWeakObjectPtr<const UObject>, CollectionsOwner)

		/** Gets the names of the collections that have already been chosen. They aren't offered in the picker. */
		SLATE_EVENT(FOnGetCollections, OnGetCollections)

		/** Adds the collection with the given name. Called in a transaction. */
		SLATE_EVENT(FOnAddCollection, OnAddCollection)

		/** The tooltip for the add button. If empty, a tooltip that describes adding a collection to a modifier is used. */
		SLATE_ARGUMENT(FText, AddCollectionToolTipText)

		/** The name of the transaction that adds a collection. If empty, "Add Collection to Modifier" is used. */
		SLATE_ARGUMENT(FText, AddCollectionTransactionText)

		/** Called when a collection is picked in the list. */
		SLATE_EVENT(FOnCollectionPicked, OnCollectionPicked);
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

private:
	/** The object that chooses the collections (if any). */
	TWeakObjectPtr<const UObject> WeakCollectionsOwner;

	/** Gets the collections that have already been chosen. */
	FOnGetCollections OnGetCollections;

	/** Adds a collection. */
	FOnAddCollection OnAddCollection;

	/** The name of the transaction that adds a collection. */
	FText AddCollectionTransactionText;

	/** Called when a collection is picked in the list. */
	FOnCollectionPicked OnCollectionPicked;
};
