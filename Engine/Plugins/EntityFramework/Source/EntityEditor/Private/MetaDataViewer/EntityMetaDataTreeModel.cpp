// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetaDataViewer/EntityMetaDataTreeModel.h"

#include "Read/EntityMetaDataInheritanceLevelsReport.h"
#include "Read/EntityMetaDataNodeReaders.h"
#include "MetaData/Record/EntityMetaDataRecord.h"
#include "EntityNameHelpers.h"
#include "Algo/StableSort.h"
#include "Sorting/NaturalSortKey.h"

namespace UE::EntityMetaData
{

using Editor::Viewer::FEntityMetaDataTreeItem;

	/**
	 * The key the Outliner sorts an entity by (FOutlinerEntityLabelWidgetSorter): the entity's name without its unique suffix
	 * (UE::EntityNameHelpers::IsUniversallyUniqueObjectName), as a natural-order key (BuildNaturalSortKey: case-insensitive, numbers by
	 * value, underscores skipped, the name itself as the tiebreak). Example: Truck_efo8jhe355zy sorts as Truck, so after Body and before Wheel.
	 */
	static FString MakeOutlinerSortKey(FName InName)
	{
		UE::EntityNameHelpers::FUniversallyUniqueObjectNameResult Result;
		const FString Label = UE::EntityNameHelpers::IsUniversallyUniqueObjectName(InName, &Result) ? Result.PlainName.Left(Result.SuffixIndex) : InName.ToString();
		return UE::Editor::DataStorage::BuildNaturalSortKey(Label);
	}

	/** Whether InA sorts before InB as the Outliner sorts entities by name (MakeOutlinerSortKey); two equal keys by their full names. */
	static bool IsOutlinerOrdered(const FString& InKeyA, FName InNameA, const FString& InKeyB, FName InNameB)
	{
		const int32 Order = UE::Editor::DataStorage::CompareNaturalSortKeys(InKeyA, InKeyB);
		return Order != 0 ? Order < 0 : InNameA.ToString().Compare(InNameB.ToString(), ESearchCase::CaseSensitive) < 0;
	}

	/**
	 * Sorts InOutItems and the children of each, at every depth, as the Outliner sorts entities by name (MakeOutlinerSortKey); two items with the
	 * same key (two entities named Cab with different unique suffixes) are ordered by their full names, so the order never depends on how the
	 * items were gathered.
	 */
	static void SortByOutlinerName(TArray<TSharedPtr<FEntityMetaDataTreeItem>>& InOutItems)
	{
		TArray<TPair<FString, TSharedPtr<FEntityMetaDataTreeItem>>> Keyed;
		Keyed.Reserve(InOutItems.Num());
		for (const TSharedPtr<FEntityMetaDataTreeItem>& Item : InOutItems)
		{
			Keyed.Emplace(MakeOutlinerSortKey(Item->Name), Item);
		}
		Algo::StableSort(Keyed, [](const TPair<FString, TSharedPtr<FEntityMetaDataTreeItem>>& A, const TPair<FString, TSharedPtr<FEntityMetaDataTreeItem>>& B)
		{
			return IsOutlinerOrdered(A.Key, A.Value->Name, B.Key, B.Value->Name);
		});
		for (int32 Index = 0; Index < Keyed.Num(); ++Index)
		{
			InOutItems[Index] = Keyed[Index].Value;
			SortByOutlinerName(InOutItems[Index]->Children);
		}
	}

	/** The order Build lists siblings of the same name in (its stable sort keeps the order it adds them): nodes, then removed, then not created. */
	static int32 GetSameNameRank(const FEntityMetaDataTreeItem& InItem)
	{
		return InItem.bNotCreated ? 2 : (InItem.bRemoved ? 1 : 0);
	}

	/**
	 * Gives InItem's package to the rows that take their parent's (FillItem, RefreshRemovedChildren): its prefab children the map does not
	 * save, at every depth, and their removed children. A row with a record keeps its own package.
	 *
	 * A record that moves to another package keeps its node when the new package is applied first; the tree then reports the record's
	 * node dirty without its subtree, so the rows under it are not refreshed and would keep the old package.
	 */
	static void PropagatePackageName(const FEntityMetaDataTreeItem& InItem)
	{
		for (const TSharedPtr<FEntityMetaDataTreeItem>& Child : InItem.Children)
		{
			if (Child->bUnsavedPrefabChild || Child->bRemoved)
			{
				Child->PackageName = InItem.PackageName;
				PropagatePackageName(*Child);
			}
		}
	}

	/**
	 * Inserts InItem among InOutSiblings, sorted as SortByOutlinerName sorts them: before the first sibling it sorts before, or, among siblings of
	 * the same name, before the first one Build lists after it (GetSameNameRank).
	 */
	static void InsertSorted(TArray<TSharedPtr<FEntityMetaDataTreeItem>>& InOutSiblings, const TSharedPtr<FEntityMetaDataTreeItem>& InItem)
	{
		// The keys are kept on the items: a change set that adds many siblings would otherwise make each sibling's key again for each one added
		if (InItem->SortKey.IsEmpty())
		{
			InItem->SortKey = MakeOutlinerSortKey(InItem->Name);
		}
		const FString& Key = InItem->SortKey;
		int32 Index = 0;
		for (; Index < InOutSiblings.Num(); ++Index)
		{
			FEntityMetaDataTreeItem& Sibling = *InOutSiblings[Index];
			if (Sibling.SortKey.IsEmpty())
			{
				Sibling.SortKey = MakeOutlinerSortKey(Sibling.Name);
			}
			const FString& SiblingKey = Sibling.SortKey;
			if (IsOutlinerOrdered(Key, InItem->Name, SiblingKey, Sibling.Name))
			{
				break;
			}
			if (!IsOutlinerOrdered(SiblingKey, Sibling.Name, Key, InItem->Name) && GetSameNameRank(*InItem) < GetSameNameRank(Sibling))
			{
				break;
			}
		}
		InOutSiblings.Insert(InItem, Index);
	}

	void Editor::Viewer::FEntityMetaDataTreeModel::FillItem(const Read::FResolvedEntityTree& InTree, Read::FResolvedEntityId InNode, FEntityMetaDataTreeItem& InOutItem) const
	{
		const FEntityMetaDataStore& Store = InTree.GetStore();
		InOutItem.Node = InNode;
		InOutItem.Path = InTree.GetPath(InNode);
		InOutItem.Name = InTree.GetName(InNode);
		InOutItem.SortKey.Reset();
		InOutItem.NumMetadataStructs = 0;
		InOutItem.bExternalPackage = false;
		InOutItem.bHasExternalChildren = false;
		InOutItem.bGatheredLive = false;
		InOutItem.bCreatedAtThisLevel = false;
		InOutItem.bHasSavedRecord = false;
		InOutItem.UnreadableIssues = EIssue::None;
		const FEntityMetaDataId StoreEntityId = InTree.GetStoreEntityId(InNode);
		// The class GetEntityClass reads. When it cannot be read (the store waits for its compose, or the entity's issues make it Unavailable), a
		// stored node shows the class its record saves, as the rows of the store entities loading does not create do; a template-only node
		// shows none, and the selection's levels report shows the class
		InOutItem.ClassPath = FTopLevelAssetPath();
		if (!Read::GetEntityClass(InTree, InNode, InOutItem.ClassPath).HasOutput() && StoreEntityId.IsSet() && Store.IsValid(StoreEntityId))
		{
			InOutItem.ClassPath = Store.GetClassPath(StoreEntityId);
		}
		InOutItem.bUnsavedPrefabChild = !StoreEntityId.IsSet();
		if (StoreEntityId.IsSet() && Store.IsValid(StoreEntityId))
		{
			const FEntityRecord& Record = Store.GetRecord(StoreEntityId);
			InOutItem.PackageName = Store.GetPackageName(StoreEntityId);
			InOutItem.NumMetadataStructs = Record.Metadata.Num();
			InOutItem.bExternalPackage = Record.bExternalPackage;
			InOutItem.bHasExternalChildren = Record.bHasExternalChildren;
			InOutItem.bGatheredLive = Store.WasPackageGatheredLive(InOutItem.PackageName);
			const FEntityMetaDataSavedRecord* LevelRecord = Store.FindMetadata<FEntityMetaDataSavedRecord>(StoreEntityId);
			InOutItem.bCreatedAtThisLevel = LevelRecord != nullptr && LevelRecord->bCreatedAtThisLevel;
			InOutItem.bHasSavedRecord = LevelRecord != nullptr;
			InOutItem.UnreadableIssues = Store.GetEntityIssues(StoreEntityId) & (EIssue::RecordMissing | EIssue::MetaDataUnreadable);
		}
		else
		{
			// A prefab child the map does not save: saved, if ever, with its parent
			const TSharedPtr<FEntityMetaDataTreeItem> Parent = InOutItem.Parent.Pin();
			InOutItem.PackageName = Parent.IsValid() ? Parent->PackageName : NAME_None;
		}
	}

	TSharedPtr<Editor::Viewer::FEntityMetaDataTreeItem> Editor::Viewer::FEntityMetaDataTreeModel::AddNodeItem(const Read::FResolvedEntityTree& InTree, Read::FResolvedEntityId InNode, const TSharedPtr<FEntityMetaDataTreeItem>& InParent, const FTreeOptions& InOptions, bool bInSortedInsert)
	{
		if (!InTree.HasStoreEntity(InNode) && !InOptions.bShowUnsavedPrefabChildren)
		{
			return nullptr;
		}
		const TSharedPtr<FEntityMetaDataTreeItem> Item = MakeShared<FEntityMetaDataTreeItem>();
		Item->Parent = InParent;
		FillItem(InTree, InNode, *Item);
		TArray<TSharedPtr<FEntityMetaDataTreeItem>>& Siblings = InParent.IsValid() ? InParent->Children : Roots;
		if (bInSortedInsert)
		{
			InsertSorted(Siblings, Item);
		}
		else
		{
			Siblings.Add(Item);
		}
		ItemsByPath.Add(Item->Path, Item);
		ItemsByNode.Add(InNode, Item);
		return Item;
	}

	void Editor::Viewer::FEntityMetaDataTreeModel::RefreshRemovedChildren(const Read::FResolvedEntityTree& InTree, const TSharedPtr<FEntityMetaDataTreeItem>& InItem, const FTreeOptions& InOptions, bool bInSortedInsert)
	{
		TArray<TSharedPtr<FEntityMetaDataTreeItem>> Previous;
		for (const TSharedPtr<FEntityMetaDataTreeItem>& Child : InItem->Children)
		{
			if (Child->bRemoved)
			{
				Previous.Add(Child);
			}
		}
		for (const TSharedPtr<FEntityMetaDataTreeItem>& Child : Previous)
		{
			RemoveItem(Child);
		}
		if (!InOptions.bShowRemoved)
		{
			return;
		}
		TArray<Read::FRemovedChild> Removed;
		Read::GetRemovedChildren(InTree, InItem->Node, Removed);
		for (const Read::FRemovedChild& Child : Removed)
		{
			// Where the child would be: the parent's path extended by the child's name, as the path of a prefab child the map does not save is
			// made (FResolvedEntityTree::GetPath)
			const TSharedPtr<FEntityMetaDataTreeItem> Item = MakeShared<FEntityMetaDataTreeItem>();
			Item->Path = FSoftObjectPath(InItem->Path.ToString() + TEXT(".") + Child.Name.ToString());
			Item->Name = Child.Name;
			Item->SortKey.Reset();
			Item->ClassPath = Child.ClassPath;
			Item->PackageName = InItem->PackageName;
			Item->bRemoved = true;
			Item->RemovedAt = Child.LevelDisplayName;
			Item->Parent = InItem;
			// The path is the removed child's, as when the model is built (removed children before the store entities loading does not create): a
			// store entity loading does not create that holds it stays listed, by its record
			const TSharedPtr<FEntityMetaDataTreeItem>* Holder = ItemsByPath.Find(Item->Path);
			if (Holder == nullptr || (*Holder)->bNotCreated)
			{
				ItemsByPath.Add(Item->Path, Item);
				if (bInSortedInsert)
				{
					InsertSorted(InItem->Children, Item);
				}
				else
				{
					InItem->Children.Add(Item);
				}
				++NumRemovedItems;
			}
		}
	}

	void Editor::Viewer::FEntityMetaDataTreeModel::RemoveItem(const TSharedPtr<FEntityMetaDataTreeItem>& InItem)
	{
		const TArray<TSharedPtr<FEntityMetaDataTreeItem>> Children = InItem->Children;
		for (const TSharedPtr<FEntityMetaDataTreeItem>& Child : Children)
		{
			if (Child->bNotCreated)
			{
				// Kept with its children, by its record: listed again under its parent's record (RefreshStoreEntitiesNotCreated)
				Child->Parent.Reset();
				InItem->Children.Remove(Child);
				UnlinkedNotCreatedItems.Add(Child);
				continue;
			}
			RemoveItem(Child);
		}
		const TSharedPtr<FEntityMetaDataTreeItem> Parent = InItem->Parent.Pin();
		(Parent.IsValid() ? Parent->Children : Roots).Remove(InItem);
		if (const TSharedPtr<FEntityMetaDataTreeItem>* Listed = ItemsByPath.Find(InItem->Path); Listed != nullptr && *Listed == InItem)
		{
			ItemsByPath.Remove(InItem->Path);
		}
		if (InItem->Node.IsSet())
		{
			ItemsByNode.Remove(InItem->Node);
		}
		if (const TSharedPtr<FEntityMetaDataTreeItem>* Listed = NotCreatedByStoreEntity.Find(InItem->StoreEntityId); InItem->bNotCreated && Listed != nullptr && *Listed == InItem)
		{
			NotCreatedByStoreEntity.Remove(InItem->StoreEntityId);
		}
		NumRemovedItems -= InItem->bRemoved ? 1 : 0;
	}

	void Editor::Viewer::FEntityMetaDataTreeModel::DetachNotCreatedItem(const TSharedPtr<FEntityMetaDataTreeItem>& InItem, TSet<TSharedPtr<FEntityMetaDataTreeItem>>& OutUnlinked)
	{
		// The children of a store entity loading does not create are store entities loading does not create, never node items
		for (const TSharedPtr<FEntityMetaDataTreeItem>& Child : InItem->Children)
		{
			Child->Parent.Reset();
			OutUnlinked.Add(Child);
		}
		InItem->Children.Reset();
		const TSharedPtr<FEntityMetaDataTreeItem> Parent = InItem->Parent.Pin();
		(Parent.IsValid() ? Parent->Children : Roots).Remove(InItem);
		OutUnlinked.Remove(InItem);
		if (const TSharedPtr<FEntityMetaDataTreeItem>* Listed = ItemsByPath.Find(InItem->Path); Listed != nullptr && *Listed == InItem)
		{
			ItemsByPath.Remove(InItem->Path);
		}
		NotCreatedByStoreEntity.Remove(InItem->StoreEntityId);
	}

	void Editor::Viewer::FEntityMetaDataTreeModel::RefreshStoreEntitiesNotCreated(const Read::FResolvedEntityTree& InTree, const FTreeOptions& InOptions, bool bInSortedInsert)
	{
		const FEntityMetaDataStore& Store = InTree.GetStore();
		// Each stored node is bound to one record of the store, and every record loading creates is a node: the others are counted without a
		// scan
		NumStoreEntitiesNotCreatedTotal = FMath::Max(0, Store.Num() - (InTree.Num() - InTree.NumTemplateOnly()));
		// Including the items RemoveItem unlinked from removed items
		TSet<TSharedPtr<FEntityMetaDataTreeItem>> Unlinked = MoveTemp(UnlinkedNotCreatedItems);
		UnlinkedNotCreatedItems.Reset();
		if (!InOptions.bShowStoreEntitiesNotCreated)
		{
			TArray<TSharedPtr<FEntityMetaDataTreeItem>> Listed;
			NotCreatedByStoreEntity.GenerateValueArray(Listed);
			for (const TSharedPtr<FEntityMetaDataTreeItem>& Item : Listed)
			{
				DetachNotCreatedItem(Item, Unlinked);
			}
			return;
		}

		// The records with no node, parents before children
		TArray<FEntityMetaDataId> Wanted;
		TSet<FEntityMetaDataId> WantedSet;
		Store.ForEachEntityDepthFirst([&InTree, &Wanted, &WantedSet](FEntityMetaDataId Id, int32 Depth)
		{
			if (!InTree.FindByStoreEntity(Id).IsSet())
			{
				Wanted.Add(Id);
				WantedSet.Add(Id);
			}
		});

		// The item of a record gone, or now bound to a node (which has its own item at the same path), goes alone: a child still not created is
		// listed again below, under the item its parent's record has now
		TArray<TSharedPtr<FEntityMetaDataTreeItem>> Stale;
		for (const TPair<FEntityMetaDataId, TSharedPtr<FEntityMetaDataTreeItem>>& Pair : NotCreatedByStoreEntity)
		{
			if (!WantedSet.Contains(Pair.Key))
			{
				Stale.Add(Pair.Value);
			}
		}
		for (const TSharedPtr<FEntityMetaDataTreeItem>& Item : Stale)
		{
			DetachNotCreatedItem(Item, Unlinked);
		}

		for (const FEntityMetaDataId Id : Wanted)
		{
			// The parent through its record (its own not-created item, or its node's item), never by path: a removed child or a prefab child the
			// map does not save may have the same path
			const FEntityMetaDataId StoreParent = Store.GetParent(Id);
			TSharedPtr<FEntityMetaDataTreeItem> Parent;
			if (StoreParent.IsSet())
			{
				const TSharedPtr<FEntityMetaDataTreeItem>* NotCreatedParent = NotCreatedByStoreEntity.Find(StoreParent);
				Parent = NotCreatedParent != nullptr ? *NotCreatedParent : FindItem(InTree.FindByStoreEntity(StoreParent));
			}
			const TSharedPtr<FEntityMetaDataTreeItem>* Found = NotCreatedByStoreEntity.Find(Id);
			const bool bNew = Found == nullptr;
			const TSharedPtr<FEntityMetaDataTreeItem> Item = bNew ? MakeShared<FEntityMetaDataTreeItem>() : *Found;
			const FSoftObjectPath PreviousPath = Item->Path;
			const FEntityRecord& Record = Store.GetRecord(Id);
			Item->Path = Record.Path;
			Item->Name = Record.Name;
			Item->SortKey.Reset();
			Item->ClassPath = Store.GetClassPath(Id);
			Item->PackageName = Store.GetPackageName(Id);
			Item->NumMetadataStructs = Record.Metadata.Num();
			Item->bExternalPackage = Record.bExternalPackage;
			Item->bHasExternalChildren = Record.bHasExternalChildren;
			Item->bGatheredLive = Store.WasPackageGatheredLive(Item->PackageName);
			const FEntityMetaDataSavedRecord* LevelRecord = Store.FindMetadata<FEntityMetaDataSavedRecord>(Id);
			Item->bCreatedAtThisLevel = LevelRecord != nullptr && LevelRecord->bCreatedAtThisLevel;
			Item->bHasSavedRecord = LevelRecord != nullptr;
			Item->bNotCreated = true;
			Item->NotCreatedIssues = Store.GetEntityIssues(Id) & (EIssue::TemplateChildMissing | EIssue::ClassMissing);
			Item->StoreEntityId = Id;
			if (bNew)
			{
				NotCreatedByStoreEntity.Add(Id, Item);
			}
			else if (PreviousPath != Item->Path)
			{
				if (const TSharedPtr<FEntityMetaDataTreeItem>* Listed = ItemsByPath.Find(PreviousPath); Listed != nullptr && *Listed == Item)
				{
					ItemsByPath.Remove(PreviousPath);
				}
			}
			const bool bUnlinked = Unlinked.Remove(Item) > 0;
			if (bNew || bUnlinked || Item->Parent.Pin() != Parent)
			{
				if (!bNew && !bUnlinked)
				{
					const TSharedPtr<FEntityMetaDataTreeItem> OldParent = Item->Parent.Pin();
					(OldParent.IsValid() ? OldParent->Children : Roots).Remove(Item);
				}
				Item->Parent = Parent;
				TArray<TSharedPtr<FEntityMetaDataTreeItem>>& Siblings = Parent.IsValid() ? Parent->Children : Roots;
				if (bInSortedInsert)
				{
					InsertSorted(Siblings, Item);
				}
				else
				{
					Siblings.Add(Item);
				}
			}
			// At its path only while no other item holds it: a removed child or a node's item of the same path keeps it
			if (!ItemsByPath.Contains(Item->Path))
			{
				ItemsByPath.Add(Item->Path, Item);
			}
		}
	}

	void Editor::Viewer::FEntityMetaDataTreeModel::Build(const Read::FResolvedEntityTree& InTree, const FTreeOptions& InOptions)
	{
		Roots.Reset();
		ItemsByPath.Reset();
		ItemsByNode.Reset();
		NotCreatedByStoreEntity.Reset();
		UnlinkedNotCreatedItems.Reset();
		ItemsByPath.Reserve(InTree.Num());
		ItemsByNode.Reserve(InTree.Num());
		NumRemovedItems = 0;
		NumUnsavedPrefabChildItems = InTree.NumTemplateOnly();

		// Parents before children: a node whose parent the options left out is left out with it
		TArray<TSharedPtr<FEntityMetaDataTreeItem>> Listed;
		InTree.ForEachDepthFirst([this, &InTree, &InOptions, &Listed](Read::FResolvedEntityId Node, int32 Depth)
		{
			const Read::FResolvedEntityId Parent = InTree.GetParent(Node);
			const TSharedPtr<FEntityMetaDataTreeItem> ParentItem = Parent.IsSet() ? FindItem(Parent) : nullptr;
			if (Parent.IsSet() && !ParentItem.IsValid())
			{
				return;
			}
			if (const TSharedPtr<FEntityMetaDataTreeItem> Item = AddNodeItem(InTree, Node, ParentItem, InOptions, /*bInSortedInsert*/ false))
			{
				Listed.Add(Item);
			}
		});
		// The removed children of each item, after the nodes (the sort then places them among the item's other children)
		for (const TSharedPtr<FEntityMetaDataTreeItem>& Item : Listed)
		{
			RefreshRemovedChildren(InTree, Item, InOptions, /*bInSortedInsert*/ false);
		}
		RefreshStoreEntitiesNotCreated(InTree, InOptions, /*bInSortedInsert*/ false);
		// Roots, then the children of each item, sorted as the Outliner sorts entities: removed children and prefab children the map does
		// not save sort with the others
		SortByOutlinerName(Roots);
		ApplyFilter();
	}

	void Editor::Viewer::FEntityMetaDataTreeModel::ApplyTreeChanges(const Read::FResolvedEntityTree& InTree, const Read::FResolvedEntityTreeChanges& InChanges, const FTreeOptions& InOptions)
	{
		// Children before parents: each item goes with what is left under it
		for (const Read::FResolvedEntityRemoved& Removed : InChanges.Removed)
		{
			if (const TSharedPtr<FEntityMetaDataTreeItem> Item = FindItem(Removed.Id))
			{
				RemoveItem(Item);
			}
		}

		// Parents before children: each new item at its sorted place under its parent's item
		auto AddWithRemovedChildren = [this, &InTree, &InOptions](Read::FResolvedEntityId InNode)
		{
			const Read::FResolvedEntityId Parent = InTree.GetParent(InNode);
			const TSharedPtr<FEntityMetaDataTreeItem> ParentItem = Parent.IsSet() ? FindItem(Parent) : nullptr;
			if ((Parent.IsSet() && !ParentItem.IsValid()) || FindItem(InNode).IsValid())
			{
				return;
			}
			if (const TSharedPtr<FEntityMetaDataTreeItem> Item = AddNodeItem(InTree, InNode, ParentItem, InOptions, /*bInSortedInsert*/ true))
			{
				RefreshRemovedChildren(InTree, Item, InOptions, /*bInSortedInsert*/ true);
			}
		};
		for (const Read::FResolvedEntityId Added : InChanges.Added)
		{
			AddWithRemovedChildren(Added);
		}

		// The items the updated entries reach copy their node again. A node that gained or lost its record may enter or leave what the options show
		auto Refresh = [this, &InTree, &InOptions, &AddWithRemovedChildren](Read::FResolvedEntityId InNode)
		{
			const TSharedPtr<FEntityMetaDataTreeItem> Item = FindItem(InNode);
			const bool bShown = InTree.HasStoreEntity(InNode) || InOptions.bShowUnsavedPrefabChildren;
			if (Item.IsValid() && !bShown)
			{
				RemoveItem(Item);
			}
			else if (!Item.IsValid() && bShown)
			{
				// Shown now, with every descendant the options show
				InTree.ForEachInSubtree(InNode, AddWithRemovedChildren);
			}
			else if (Item.IsValid())
			{
				const FSoftObjectPath PreviousPath = Item->Path;
				const FName PreviousPackageName = Item->PackageName;
				FillItem(InTree, InNode, *Item);
				if (Item->Path != PreviousPath)
				{
					// The previous path only while this item holds it (another item listed there keeps it); the new one is a node's, which
					// takes a path before a removed child or a store entity loading does not create (a not-created store entity whose path it was keeps
					// FindNotCreatedItem)
					if (const TSharedPtr<FEntityMetaDataTreeItem>* Listed = ItemsByPath.Find(PreviousPath); Listed != nullptr && *Listed == Item)
					{
						ItemsByPath.Remove(PreviousPath);
					}
					ItemsByPath.Add(Item->Path, Item);
				}
				RefreshRemovedChildren(InTree, Item, InOptions, /*bInSortedInsert*/ true);
				if (Item->PackageName != PreviousPackageName)
				{
					PropagatePackageName(*Item);
				}
			}
		};
		for (const Read::FResolvedEntityUpdated& Updated : InChanges.Updated)
		{
			if (Updated.bSubtree)
			{
				// Collected first: a refresh may add or remove items under the node
				TArray<Read::FResolvedEntityId> Subtree;
				InTree.ForEachInSubtree(Updated.Id, [&Subtree](Read::FResolvedEntityId Node)
				{
					Subtree.Add(Node);
				});
				for (const Read::FResolvedEntityId Node : Subtree)
				{
					Refresh(Node);
				}
			}
			else
			{
				Refresh(Updated.Id);
			}
		}
		NumUnsavedPrefabChildItems = InTree.NumTemplateOnly();
		RefreshStoreEntitiesNotCreated(InTree, InOptions, /*bInSortedInsert*/ true);
		ApplyFilter();
	}

	void Editor::Viewer::FEntityMetaDataTreeModel::Reset()
	{
		Roots.Reset();
		FilteredRoots.Reset();
		ItemsByPath.Reset();
		ItemsByNode.Reset();
		NotCreatedByStoreEntity.Reset();
		UnlinkedNotCreatedItems.Reset();
		NumFilteredItems = 0;
		NumUnsavedPrefabChildItems = 0;
		NumRemovedItems = 0;
		NumStoreEntitiesNotCreatedTotal = 0;
	}

	void Editor::Viewer::FEntityMetaDataTreeModel::SetFilterText(const FString& InFilterText)
	{
		FilterText = InFilterText;
		ApplyFilter();
	}

	TSharedPtr<Editor::Viewer::FEntityMetaDataTreeItem> Editor::Viewer::FEntityMetaDataTreeModel::FindItem(const FSoftObjectPath& Path) const
	{
		const TSharedPtr<FEntityMetaDataTreeItem>* Found = ItemsByPath.Find(Path);
		return Found ? *Found : nullptr;
	}

	TSharedPtr<Editor::Viewer::FEntityMetaDataTreeItem> Editor::Viewer::FEntityMetaDataTreeModel::FindItem(Read::FResolvedEntityId InNode) const
	{
		const TSharedPtr<FEntityMetaDataTreeItem>* Found = ItemsByNode.Find(InNode);
		return Found ? *Found : nullptr;
	}

	TSharedPtr<Editor::Viewer::FEntityMetaDataTreeItem> Editor::Viewer::FEntityMetaDataTreeModel::FindNotCreatedItem(FEntityMetaDataId InStoreEntityId) const
	{
		const TSharedPtr<FEntityMetaDataTreeItem>* Found = NotCreatedByStoreEntity.Find(InStoreEntityId);
		return Found ? *Found : nullptr;
	}

	TSharedPtr<Editor::Viewer::FEntityMetaDataTreeItem> Editor::Viewer::FEntityMetaDataTreeModel::FindNotCreatedItem(const FSoftObjectPath& InPath) const
	{
		for (const TPair<FEntityMetaDataId, TSharedPtr<FEntityMetaDataTreeItem>>& Pair : NotCreatedByStoreEntity)
		{
			if (Pair.Value->Path == InPath)
			{
				return Pair.Value;
			}
		}
		return nullptr;
	}

	bool Editor::Viewer::FEntityMetaDataTreeModel::Contains(const TSharedPtr<FEntityMetaDataTreeItem>& InItem) const
	{
		if (!InItem.IsValid())
		{
			return false;
		}
		if (InItem->bNotCreated)
		{
			return FindNotCreatedItem(InItem->StoreEntityId) == InItem;
		}
		if (InItem->Node.IsSet())
		{
			return FindItem(InItem->Node) == InItem;
		}
		return FindItem(InItem->Path) == InItem;
	}

	FEntityMetaDataId Editor::Viewer::FEntityMetaDataTreeModel::GetStoreEntityId(const Read::FResolvedEntityTree& InTree, const FEntityMetaDataTreeItem& InItem)
	{
		if (InItem.bNotCreated)
		{
			return InItem.StoreEntityId;
		}
		return InItem.Node.IsSet() ? InTree.GetStoreEntityId(InItem.Node) : FEntityMetaDataId();
	}

	void Editor::Viewer::FEntityMetaDataTreeModel::ApplyFilter()
	{
		FilteredRoots.Reset();
		NumFilteredItems = 0;
		for (const TSharedPtr<FEntityMetaDataTreeItem>& Root : Roots)
		{
			if (FilterItem(*Root))
			{
				FilteredRoots.Add(Root);
			}
		}
	}

	bool Editor::Viewer::FEntityMetaDataTreeModel::FilterItem(FEntityMetaDataTreeItem& Item)
	{
		Item.FilteredChildren.Reset();
		for (const TSharedPtr<FEntityMetaDataTreeItem>& Child : Item.Children)
		{
			if (FilterItem(*Child))
			{
				Item.FilteredChildren.Add(Child);
			}
		}

		const bool bPasses = FilterText.IsEmpty()
			|| !Item.FilteredChildren.IsEmpty()
			|| Item.Path.ToString().Contains(FilterText)
			|| Item.ClassPath.ToString().Contains(FilterText);
		Item.bPassesFilter = bPasses;
		if (bPasses)
		{
			++NumFilteredItems;
		}
		return bPasses;
	}
}
