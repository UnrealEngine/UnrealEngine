// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "EntityMetaDataStore.h"
#include "Read/EntityMetaDataResolvedEntityTree.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/TopLevelAssetPath.h"

namespace UE::EntityMetaData::Editor::Viewer
{
	/** What the tree lists besides the entities that have a record. */
	struct FTreeOptions
	{
		/**
		 * The prefab children the map does not save: the children a prefab's template has that no package of the map saves (for example a
		 * child added to the prefab after the map was saved). Loading creates them from the prefab.
		 */
		bool bShowUnsavedPrefabChildren = true;

		/** The child entities a level removed (GetRemovedChildEntities): what loading does not create. */
		bool bShowRemoved = true;

		/**
		 * The records of the store that loading does not create, with every record saved under them: a record the resolved tree leaves out
		 * (its template child is gone, its class is missing, its parent's level removed it), read from the store, not a node. Off by default.
		 */
		bool bShowStoreEntitiesNotCreated = false;
	};
	/** One entity of a store as the viewer shows it: a copy of what its row displays, so a row never reads a record that changed. */
	struct FEntityMetaDataTreeItem
	{
		FSoftObjectPath Path;
		FName Name;
		/** The key the item is sorted by among its siblings (the Outliner's sort key of Name), made when first needed; reset where Name is set. */
		FString SortKey;
		FTopLevelAssetPath ClassPath;
		FName PackageName;
		int32 NumMetadataStructs = 0;
		bool bExternalPackage = false;
		bool bHasExternalChildren = false;
		bool bGatheredLive = false;

		/**
		 * A prefab child the map does not save: a child of a prefab's template that no package of the map saves, so no record of its own;
		 * loading creates it from the prefab, and its values all come from its prefab levels.
		 */
		bool bUnsavedPrefabChild = false;

		/**
		 * The entity's record says the entity was created at its own level (FEntityMetaDataSavedRecord::bCreatedAtThisLevel), rather than inherited
		 * from the prefab its parent is an instance of. False for a prefab child the map does not save (inherited) and a removed one.
		 */
		bool bCreatedAtThisLevel = false;

		/**
		 * The entity has a saved record of its own (FEntityMetaDataSavedRecord). False for a prefab child the map does not save, for a removed
		 * child, and for a stored entity whose package holds no record that could be read (saved without entity metadata, or not decoded).
		 */
		bool bHasSavedRecord = false;

		/**
		 * The issues of a stored entity that say its metadata cannot be read (RecordMissing, MetaDataUnreadable); None otherwise. Tells an
		 * entity without a saved record that inherits everything from one whose record is missing or unreadable.
		 */
		EIssue UnreadableIssues = EIssue::None;

		/**
		 * A child entity a level removed: loading does not create it. No record, nothing to read: RemovedAt names the nearest level that
		 * removed it (FEntityInheritanceLevelsReport::FLevel::DisplayName). ClassPath is the class a prefab level's template still gives the child
		 * (FRemovedChild::ClassPath), empty when no prefab level has the child any more.
		 */
		bool bRemoved = false;
		FName RemovedAt;

		/**
		 * A record of the store that loading does not create (FTreeOptions::bShowStoreEntitiesNotCreated): no node of the resolved tree, read from the
		 * store by StoreEntityId. NotCreatedIssues are the record's issues (TemplateChildMissing, ClassMissing), or None for a record left out by a
		 * removal or under such a record.
		 */
		bool bNotCreated = false;
		EIssue NotCreatedIssues = EIssue::None;
		FEntityMetaDataId StoreEntityId;

		/**
		 * The entity's node in the resolved entity tree the model was built from: how the viewer reads the entity again. Unset for a removed
		 * child, which is no node (its parent's node removed it).
		 */
		Read::FResolvedEntityId Node;

		/** Whether the tree shows the item under the filter: it matches, or one of its descendants does. */
		bool bPassesFilter = true;

		TWeakPtr<FEntityMetaDataTreeItem> Parent;
		TArray<TSharedPtr<FEntityMetaDataTreeItem>> Children;

		/** The children that pass the filter: all of them when there is none. */
		TArray<TSharedPtr<FEntityMetaDataTreeItem>> FilteredChildren;
	};

	/**
	 * The tree the entity metadata viewer shows, one item per node of a resolved entity tree (FResolvedEntityTree: what loading builds), plus the
	 * removed children a level of each entity removed. Independent of Slate so it can be tested on a hand-made store. Built once (Build), then
	 * kept up to date from the tree's change sets (ApplyTreeChanges): an item lives as long as its node, so the item objects, and with them a
	 * tree view's expansion and selection, survive a save. The roots and the children of each item are sorted by name as the Outliner sorts
	 * entities: the name without its unique suffix, in natural order, case-insensitively; equal names by their full names.
	 */
	class FEntityMetaDataTreeModel
	{
	public:
		/**
		 * Makes every item again from InTree, keeping the filter: the prefab children the map does not save and the removed entities as InOptions
		 * says. For the first fill, after the tree's OnRebuilt, and when an option changes.
		 */
		void Build(const Read::FResolvedEntityTree& InTree, const FTreeOptions& InOptions = FTreeOptions());

		/**
		 * Applies one of InTree's change sets (FResolvedEntityTree::OnChanged): the items of the removed nodes go, the added nodes get items at
		 * their sorted place, and the items the updated entries reach copy their node's fields again, with their removed children. The items of
		 * the store entities loading does not create are refreshed on every call, an empty change set included (an item already listed is kept
		 * and refilled; one whose record is gone or now has a node loses its item): a store change that reaches only them gives no change set.
		 * Every other item is kept as it is.
		 */
		void ApplyTreeChanges(const Read::FResolvedEntityTree& InTree, const Read::FResolvedEntityTreeChanges& InChanges, const FTreeOptions& InOptions = FTreeOptions());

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

		/** Items listed: one per node the options show, plus the removed children and the store entities loading does not create the tree lists. */
		int32 Num() const
		{
			return ItemsByNode.Num() + NumRemovedItems + NotCreatedByStoreEntity.Num();
		}

		/** Items that pass the filter, ancestors kept for their descendants included. */
		int32 NumFiltered() const
		{
			return NumFilteredItems;
		}

		/**
		 * The prefab children the map does not save, in the store's resolved tree (FResolvedEntityTree::NumTemplateOnly): counted whether
		 * FTreeOptions lists them or not, so that the option can say how many it adds.
		 */
		int32 NumUnsavedPrefabChildren() const
		{
			return NumUnsavedPrefabChildItems;
		}

		/** The removed entities the tree lists. */
		int32 NumRemoved() const
		{
			return NumRemovedItems;
		}

		/**
		 * The records of the store that loading does not create (no node of the resolved tree), counted whether FTreeOptions lists them or not,
		 * so that the option can say how many it adds.
		 */
		int32 NumStoreEntitiesNotCreated() const
		{
			return NumStoreEntitiesNotCreatedTotal;
		}

		/** The store entities loading does not create the tree lists (FTreeOptions::bShowStoreEntitiesNotCreated): 0 when the option is off. */
		int32 NumNotCreatedItems() const
		{
			return NotCreatedByStoreEntity.Num();
		}

		/**
		 * The item listed at Path. A store entity loading does not create whose path a removed child or a node's item also has (a child saved in its
		 * own package next to the removal placeholder that names it) is listed, but not at its path: FindNotCreatedItem finds it.
		 */
		TSharedPtr<FEntityMetaDataTreeItem> FindItem(const FSoftObjectPath& Path) const;

		/** The item of a node of the tree the model was built from, or null (a node an option hides, or none). */
		TSharedPtr<FEntityMetaDataTreeItem> FindItem(Read::FResolvedEntityId InNode) const;

		/** The item of a store entity loading does not create (FTreeOptions::bShowStoreEntitiesNotCreated), by its store entity id; null when it is not listed. */
		TSharedPtr<FEntityMetaDataTreeItem> FindNotCreatedItem(FEntityMetaDataId InStoreEntityId) const;

		/**
		 * The item of a store entity loading does not create whose record is at InPath, whether or not another item is the one listed at that
		 * path (FindItem); null when none is listed. Looks through every such item.
		 */
		TSharedPtr<FEntityMetaDataTreeItem> FindNotCreatedItem(const FSoftObjectPath& InPath) const;

		/** Whether InItem is one of the items the model lists now (an item it took out is not). */
		bool Contains(const TSharedPtr<FEntityMetaDataTreeItem>& InItem) const;

		/**
		 * The record InItem shows, read through the item rather than its path: its node's binding in InTree (FResolvedEntityTree::GetStoreEntityId),
		 * or a store entity loading does not create's own id; unset for a removed child and for a prefab child the map does not save.
		 */
		static FEntityMetaDataId GetStoreEntityId(const Read::FResolvedEntityTree& InTree, const FEntityMetaDataTreeItem& InItem);

	private:
		/** Copies the node's fields into InOutItem (its parent item gives a template-only node its package). */
		void FillItem(const Read::FResolvedEntityTree& InTree, Read::FResolvedEntityId InNode, FEntityMetaDataTreeItem& InOutItem) const;

		/** Makes the item of InNode under InParent (null for a root) and lists it; null when the options hide the node. */
		TSharedPtr<FEntityMetaDataTreeItem> AddNodeItem(const Read::FResolvedEntityTree& InTree, Read::FResolvedEntityId InNode, const TSharedPtr<FEntityMetaDataTreeItem>& InParent, const FTreeOptions& InOptions, bool bInSortedInsert);

		/** Lists the removed children of InItem's node again (Read::GetRemovedChildren), replacing the ones it listed. */
		void RefreshRemovedChildren(const Read::FResolvedEntityTree& InTree, const TSharedPtr<FEntityMetaDataTreeItem>& InItem, const FTreeOptions& InOptions, bool bInSortedInsert);

		/**
		 * Takes InItem, and every item under it, out of the model. A not-created item under it is only unlinked (UnlinkedNotCreatedItems): the
		 * next RefreshStoreEntitiesNotCreated lists it again under its parent's record, with its expansion and selection, or takes it out.
		 */
		void RemoveItem(const TSharedPtr<FEntityMetaDataTreeItem>& InItem);

		/**
		 * Counts the store's records that have no node, and with FTreeOptions::bShowStoreEntitiesNotCreated lists them: an item listed already is
		 * kept, under the item of its parent's record, while its record still has no node (so its expansion and selection stay); the item of a
		 * record gone or now bound to a node is taken out. Without the option nothing is listed and the store is not scanned.
		 */
		void RefreshStoreEntitiesNotCreated(const Read::FResolvedEntityTree& InTree, const FTreeOptions& InOptions, bool bInSortedInsert);

		/** Takes the not-created InItem alone out of the model; its children are unlinked into OutUnlinked, to be listed again or taken out. */
		void DetachNotCreatedItem(const TSharedPtr<FEntityMetaDataTreeItem>& InItem, TSet<TSharedPtr<FEntityMetaDataTreeItem>>& OutUnlinked);

		void ApplyFilter();
		bool FilterItem(FEntityMetaDataTreeItem& Item);

		TArray<TSharedPtr<FEntityMetaDataTreeItem>> Roots;
		TArray<TSharedPtr<FEntityMetaDataTreeItem>> FilteredRoots;
		TMap<FSoftObjectPath, TSharedPtr<FEntityMetaDataTreeItem>> ItemsByPath;
		TMap<Read::FResolvedEntityId, TSharedPtr<FEntityMetaDataTreeItem>> ItemsByNode;

		/** The store entities loading does not create the tree lists, by store entity id: listed whether or not their path is free in ItemsByPath. */
		TMap<FEntityMetaDataId, TSharedPtr<FEntityMetaDataTreeItem>> NotCreatedByStoreEntity;

		/** Not-created items RemoveItem unlinked from a removed item, still in NotCreatedByStoreEntity: RefreshStoreEntitiesNotCreated relinks or detaches them. */
		TSet<TSharedPtr<FEntityMetaDataTreeItem>> UnlinkedNotCreatedItems;
		FString FilterText;
		int32 NumFilteredItems = 0;
		int32 NumUnsavedPrefabChildItems = 0;
		int32 NumRemovedItems = 0;
		int32 NumStoreEntitiesNotCreatedTotal = 0;
	};
}
