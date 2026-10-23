// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "EntityMetaDataStore.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/TopLevelAssetPath.h"

namespace UE::EntityMetaData::Editor
{
	/** One entity of a store as the viewer shows it: a copy of what its row displays, so a row never reads a record that changed. */
	struct FEntityMetaDataTreeItem
	{
		FSoftObjectPath Path;
		FName Name;
		FTopLevelAssetPath ClassPath;
		FName PackageName;
		int32 NumMetadataStructs = 0;
		bool bExternalPackage = false;
		bool bHasExternalChildren = false;
		bool bGatheredLive = false;

		/** Whether the tree shows the item under the filter: it matches, or one of its descendants does. */
		bool bPassesFilter = true;

		TWeakPtr<FEntityMetaDataTreeItem> Parent;
		TArray<TSharedPtr<FEntityMetaDataTreeItem>> Children;

		/** The children that pass the filter: all of them when there is none. */
		TArray<TSharedPtr<FEntityMetaDataTreeItem>> FilteredChildren;
	};

	/**
	 * The tree the entity metadata viewer shows, built from an FEntityMetaDataStore. Independent of Slate so it can be tested on a
	 * hand-made store. Items are addressed by entity path rather than by FEntityMetaDataId, which a rescan of the store reassigns.
	 */
	class FEntityMetaDataTreeModel
	{
	public:
		/** Rebuilds every item from the store, keeping the filter. */
		void Rebuild(const FEntityMetaDataStore& Store);

		void Reset();

		/**
		 * Keeps the entities whose path or class path contains the text, case-insensitively, and their ancestors. An empty text
		 * keeps everything.
		 */
		void SetFilterText(const FString& InFilterText);

		const FString& GetFilterText() const
		{
			return FilterText;
		}

		/** The roots that pass the filter. */
		const TArray<TSharedPtr<FEntityMetaDataTreeItem>>& GetFilteredRoots() const
		{
			return FilteredRoots;
		}

		int32 Num() const
		{
			return ItemsByPath.Num();
		}

		/** Items that pass the filter, ancestors kept for their descendants included. */
		int32 NumFiltered() const
		{
			return NumFilteredItems;
		}

		TSharedPtr<FEntityMetaDataTreeItem> FindItem(const FSoftObjectPath& Path) const;

	private:
		TSharedPtr<FEntityMetaDataTreeItem> AddItem(const FEntityMetaDataStore& Store, FEntityMetaDataId Id, const TSharedPtr<FEntityMetaDataTreeItem>& Parent);
		void ApplyFilter();
		bool FilterItem(FEntityMetaDataTreeItem& Item);

		TArray<TSharedPtr<FEntityMetaDataTreeItem>> Roots;
		TArray<TSharedPtr<FEntityMetaDataTreeItem>> FilteredRoots;
		TMap<FSoftObjectPath, TSharedPtr<FEntityMetaDataTreeItem>> ItemsByPath;
		FString FilterText;
		int32 NumFilteredItems = 0;
	};
}
