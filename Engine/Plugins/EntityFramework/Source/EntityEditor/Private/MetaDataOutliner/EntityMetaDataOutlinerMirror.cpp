// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MetaDataOutliner/EntityMetaDataOutlinerMirror.h"

#include "Columns/EntityIdentificationColumns.h"
#include "Columns/EntityMetaDataColumns.h"
#include "DataStorage/MapKey.h"
#include "Elements/Columns/TedsRevisionControlColumns.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Columns/TypedElementIconOverrideColumns.h"
#include "Elements/Columns/TypedElementLabelColumns.h"
#include "Elements/Columns/TypedElementMiscColumns.h"
#include "Elements/Columns/TypedElementPackageColumns.h"
#include "Elements/Columns/TypedElementTypeInfoColumns.h"
#include "Elements/Columns/TypedElementUIColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "Entity.h"
#include "EntityMetaDataStore.h"
#include "Factories/TedsEditorHierarchyFactory.h"
#include "Hash/CityHash.h"
#include "MetaDataOutliner/EntityMetaDataNodeColumn.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Read/EntityMetaDataNodeReaders.h"
#include "SceneGraphEditorUtil.h"
#include "SceneGraphUtil.h"
#include "VerseVM/VVMNames.h"

namespace UE::EntityEditor::MetaDataOutliner
{
	namespace Private
	{
		/** The icon of a loaded entity row whose class has no icon of its own. */
		static FName GetEntityIconName()
		{
			static const FName EntityIconName(FString(TEXT("ClassIcon.")) + verse::entity::StaticClass()->GetName());
			return EntityIconName;
		}

		/** The icon of a prefab instance root. */
		static FName GetPrefabIconName()
		{
			static const FName PrefabIconName(TEXT("ClassIcon.EntityPrefab"));
			return PrefabIconName;
		}
	}

	FEntityMetaDataOutlinerMirror::FEntityMetaDataOutlinerMirror(UE::Editor::DataStorage::ICoreProvider& InStorage, TableHandle InTable, UWorld* InWorld, FResolvedEntityTree& InTree)
		: Storage(InStorage)
		, Table(InTable)
		, World(InWorld)
		, Tree(&InTree)
	{
		check(IsInGameThread());
		ChangedHandle = Tree->OnChanged().AddRaw(this, &FEntityMetaDataOutlinerMirror::HandleTreeChanged);
		RebuiltHandle = Tree->OnRebuilt().AddRaw(this, &FEntityMetaDataOutlinerMirror::HandleTreeChanged);
	}

	FEntityMetaDataOutlinerMirror::~FEntityMetaDataOutlinerMirror()
	{
		// The owner detaches the mirror before its tree goes; a mirror dropped while still attached only removes its delegates
		if (Tree != nullptr)
		{
			Detach(/*bRemoveRows=*/ false);
		}
	}

	void FEntityMetaDataOutlinerMirror::QueueExistingNodes()
	{
		check(IsInGameThread());
		// The OnRebuilt of the tree's build listed every node already (the tree was built by the caller). Any OnRebuilt sets the flag, and the
		// one of a store rebuild only lists the new nodes: the caller leaves no time for one between the mirror's construction and this call
		if (Tree == nullptr || bReceivedRebuilt)
		{
			return;
		}

		// Collected first: the visitor runs while the tree is marked as updating
		TArray<FResolvedEntityId> Nodes;
		Nodes.Reserve(Tree->Num());
		Tree->ForEachDepthFirst([&Nodes](FResolvedEntityId Node, int32 Depth)
		{
			Nodes.Add(Node);
		});
		PendingAdded.Append(MoveTemp(Nodes));
	}

	void FEntityMetaDataOutlinerMirror::Detach(bool bRemoveRows)
	{
		check(IsInGameThread());
		// Detaching empties what Tick is using: whoever removes a tree or stops the mirrors must not be reached from a row change Tick makes
		ensureMsgf(!bApplyingQueuedChanges, TEXT("The entity metadata outliner mirror is detached from inside its own Tick, while Tick is still applying the queued changes to the rows. The detach must wait until Tick returns."));
		// Only the delegates are touched: the tree may be in its removal, when neither it nor its store may be read
		if (Tree != nullptr)
		{
			Tree->OnChanged().Remove(ChangedHandle);
			Tree->OnRebuilt().Remove(RebuiltHandle);
		}
		Tree = nullptr;
		ChangedHandle.Reset();
		RebuiltHandle.Reset();

		if (bRemoveRows && !RowByNode.IsEmpty())
		{
			TArray<RowHandle> Rows;
			RowByNode.GenerateValueArray(Rows);
			Storage.BatchRemoveRows(Rows);
		}

		RowByNode.Empty();
		MetaDataRowByLoadedEntityRow.Empty();
		UnlinkedEntityRows.Empty();
		PendingAddedEntityRows.Empty();
		bRetryUnlinkedEntityRows = false;
		ClassDisplayNames.Empty();
		NodesByMissingClassPackage.Empty();
		PackageRows.Empty();
		PendingRemoved.Empty();
		PendingAdded.Empty();
		PendingUpdated.Empty();
		bPendingAllUpdated = false;
		PendingRemovedEntityRows.Empty();
		PendingReparentedNodes.Empty();
		DeletedNodes.Empty();
		HiddenNodes.Empty();
		PendingHiddenEntityRows.Empty();
		PendingVisibilityNodes.Empty();
		bPendingFullRefresh = false;
	}

	bool FEntityMetaDataOutlinerMirror::HasQueuedChanges() const
	{
		return bPendingAllUpdated || !PendingRemoved.IsEmpty() || !PendingAdded.IsEmpty() || !PendingUpdated.IsEmpty() || !PendingAddedEntityRows.IsEmpty() || !PendingRemovedEntityRows.IsEmpty() || !PendingReparentedNodes.IsEmpty() || !PendingHiddenEntityRows.IsEmpty() || !PendingVisibilityNodes.IsEmpty() || bPendingFullRefresh;
	}

	void FEntityMetaDataOutlinerMirror::HandleTreeChanged(const FResolvedEntityTree& InTree, const FResolvedEntityTreeChanges& InChanges)
	{
		// Called inside the tree's flush or build: only queue, the pass applies the changes once the tree is idle
		PendingRemoved.Append(InChanges.Removed);
		PendingAdded.Append(InChanges.Added);
		PendingUpdated.Append(InChanges.Updated);
		if (InChanges.bAllUpdated)
		{
			// Only OnRebuilt sets it
			bPendingAllUpdated = true;
			bReceivedRebuilt = true;
		}
	}

	void FEntityMetaDataOutlinerMirror::SetDeletedEntityResolver(FDeletedEntityResolver InResolver)
	{
		DeletedEntityResolver = MoveTemp(InResolver);
	}

	void FEntityMetaDataOutlinerMirror::SetClassResolver(FClassResolver InResolver)
	{
		ClassResolver = MoveTemp(InResolver);
	}

	void FEntityMetaDataOutlinerMirror::OnPackageLoaded(FName InPackageName)
	{
		check(IsInGameThread());
		// The display names of the package's classes were made without the class. Dropped even when no node waits for the package: the
		// node that made one may be gone
		ClassDisplayNames.Remove(InPackageName);

		TSet<FResolvedEntityId> Nodes;
		if (!NodesByMissingClassPackage.RemoveAndCopyValue(InPackageName, Nodes))
		{
			return;
		}

		// Only queued: the tree may be updating. A node that went meanwhile is skipped by the pass
		PendingUpdated.Reserve(PendingUpdated.Num() + Nodes.Num());
		for (const FResolvedEntityId Node : Nodes)
		{
			PendingUpdated.Add(UE::EntityMetaData::Read::FResolvedEntityUpdated{ Node, false });
		}
	}

	void FEntityMetaDataOutlinerMirror::StopWaitingForClassPackage(FResolvedEntityId InNode, FName InPackageName)
	{
		if (TSet<FResolvedEntityId>* NodesOfPackage = NodesByMissingClassPackage.Find(InPackageName))
		{
			NodesOfPackage->Remove(InNode);
			if (NodesOfPackage->IsEmpty())
			{
				NodesByMissingClassPackage.Remove(InPackageName);
			}
		}
	}

	UWorld* FEntityMetaDataOutlinerMirror::GetWorld() const
	{
		return World.Get();
	}

	FEntityMetaDataOutlinerMirror::RowHandle FEntityMetaDataOutlinerMirror::FindRow(FResolvedEntityId InNode) const
	{
		const RowHandle* Row = RowByNode.Find(InNode);
		return Row ? *Row : UE::Editor::DataStorage::InvalidRowHandle;
	}

	bool FEntityMetaDataOutlinerMirror::Tick()
	{
		using namespace UE::Editor::DataStorage;

		check(IsInGameThread());
		// A store change not flushed yet can leave a node bound to a stale store id, which asserts when its record is read
		if (Tree == nullptr || Tree->IsUpdating() || Tree->HasPendingChanges() || !HasQueuedChanges())
		{
			return false;
		}

		// Set until Tick returns: Detach must not run meanwhile, as the functions below keep using the tree and the mirror's maps
		TGuardValue<bool> ApplyingQueuedChangesGuard(bApplyingQueuedChanges, true);

		// First, the loaded entity rows that went away or changed their hide tag: they only queue rows for the steps below
		ApplyRemovedEntityRows();
		ApplyHiddenEntityRows();

		// Then the tree's changes. Removed first, so that no later step reads the row of a node that is gone
		ApplyRemoved();
		// Updated never lists an added node, so the rows created below need no update
		ApplyUpdated();
		const int32 NumCreated = ApplyAdded();
		// The loaded entity rows that waited for a node may find it among the rows just created
		RetryUnlinkedEntityRows();
		// After the links, so that the children of a node that has a new loaded entity row go to that row
		ApplyReparentedChildren();
		// Last, once every link is made: a row whose loaded entity row went away is not shown when another row of the entity took its node
		const bool bShowedOrHidRow = RefreshQueuedRowVisibility();

		const bool bRowLostPrefabColumn = bPendingFullRefresh;
		bPendingFullRefresh = false;

		// The outliner can keep showing a row that is hidden with no row added or removed in the same tick, and may have dropped in an earlier
		// tick a row that is shown again: a row shown or hidden asks for a full refresh
		return NumCreated >= FullRefreshRowCount || bShowedOrHidRow || bRowLostPrefabColumn;
	}

	void FEntityMetaDataOutlinerMirror::ApplyRemovedEntityRows()
	{
		using namespace UE::Editor::DataStorage;

		const TArray<RowHandle> RemovedEntityRows = MoveTemp(PendingRemovedEntityRows);
		PendingRemovedEntityRows.Reset();

		// A node is linked to one loaded entity row at a time. When an entity is created again (an undo, for example), its new row can
		// arrive while its previous row is still alive: the new row is refused the node and waits. The removal of the previous row,
		// handled below, frees the node, and nothing else in this pass would try the waiting row again.
		// Set for any removed row, even one that frees no node: a retry that was not needed costs a few lookups, a missed one leaves
		// a loaded entity shown as unloaded
		bRetryUnlinkedEntityRows |= !RemovedEntityRows.IsEmpty();

		for (const RowHandle EntityRow : RemovedEntityRows)
		{
			const RowHandle* LinkedMetaDataRow = MetaDataRowByLoadedEntityRow.Find(EntityRow);
			if (LinkedMetaDataRow == nullptr)
			{
				continue;
			}
			const RowHandle MetaDataRow = *LinkedMetaDataRow;
			FEntityMetaDataNodeColumn* NodeColumn = Storage.GetColumn<FEntityMetaDataNodeColumn>(MetaDataRow);
			if (NodeColumn == nullptr)
			{
				MetaDataRowByLoadedEntityRow.Remove(EntityRow);
				continue;
			}
			const FResolvedEntityId Node = NodeColumn->Node;
			PendingReparentedNodes.Add(Node);
			MetaDataRowByLoadedEntityRow.Remove(EntityRow);
			// Left alone when another row of the entity holds the node by now
			if (NodeColumn->LoadedEntityRow != EntityRow)
			{
				continue;
			}

			const bool bEntityIsDeleted = DeletedEntityResolver ? DeletedEntityResolver(EntityRow) : IsEntityDeleted(NodeColumn->LoadedEntity);
			NodeColumn->LoadedEntityRow = InvalidRowHandle;
			NodeColumn->LoadedEntity.Reset();

			// The entity that was hidden is gone, and the rows under its node are no longer hidden for it
			const bool bWasHidden = HiddenNodes.Remove(Node) > 0;

			// A deleted entity is not shown as an unloaded one: its row stays hidden, with the rows under it, until the entity comes back or
			// the node goes with the next save
			if (bEntityIsDeleted)
			{
				DeletedNodes.Add(Node);
			}
			// Not shown here: another row of the entity may take the node before Tick ends
			QueueRowVisibility(Node, /*bInIncludeSubtree=*/ bEntityIsDeleted || bWasHidden);
		}
	}

	bool FEntityMetaDataOutlinerMirror::IsEntityDeleted(const TWeakObjectPtr<const UObject>& InEntity)
	{
		// A deleted entity is kept in memory, marked as garbage, by what can bring it back; an unloaded one is gone
		const UObject* Entity = InEntity.Get(/*bEvenIfPendingKill=*/ true);
		return Entity != nullptr && !IsValid(Entity);
	}

	bool FEntityMetaDataOutlinerMirror::HidesRowsUnderIt(FResolvedEntityId InNode) const
	{
		return DeletedNodes.Contains(InNode) || HiddenNodes.Contains(InNode);
	}

	bool FEntityMetaDataOutlinerMirror::HasHiddenAncestor(FResolvedEntityId InNode) const
	{
		if ((DeletedNodes.IsEmpty() && HiddenNodes.IsEmpty()) || Tree == nullptr || !Tree->IsValid(InNode))
		{
			return false;
		}
		for (FResolvedEntityId Ancestor = Tree->GetParent(InNode); Ancestor.IsSet(); Ancestor = Tree->GetParent(Ancestor))
		{
			if (HidesRowsUnderIt(Ancestor))
			{
				return true;
			}
		}
		return false;
	}

	bool FEntityMetaDataOutlinerMirror::ShouldHideRow(FResolvedEntityId InNode, const FEntityMetaDataNodeColumn& InNodeColumn, bool bInUnderHiddenNode) const
	{
		// The loaded entity row stands in for the row
		if (InNodeColumn.LoadedEntityRow != UE::Editor::DataStorage::InvalidRowHandle)
		{
			return true;
		}
		// The entity was deleted and the deletion is not saved, or the loaded entity is hidden
		if (HidesRowsUnderIt(InNode))
		{
			return true;
		}
		// A node with no parent is the level entity, which no outliner lists, loaded or not
		if (Tree != nullptr && !Tree->GetParent(InNode).IsSet())
		{
			return true;
		}
		// A node above this one is in one of those two cases
		return bInUnderHiddenNode;
	}

	bool FEntityMetaDataOutlinerMirror::ApplyRowVisibility(FResolvedEntityId InNode, RowHandle InRow, bool bInUnderHiddenNode)
	{
		const FEntityMetaDataNodeColumn* NodeColumn = Storage.GetColumn<FEntityMetaDataNodeColumn>(InRow);
		if (NodeColumn == nullptr)
		{
			return false;
		}
		const bool bHide = ShouldHideRow(InNode, *NodeColumn, bInUnderHiddenNode);
		if (bHide == Storage.HasColumns<FHideRowFromUITag>(InRow))
		{
			return false;
		}
		// Nothing is read from the column past this point: adding or removing a column moves the row
		if (bHide)
		{
			Storage.AddColumns<FHideRowFromUITag>(InRow);
		}
		else
		{
			Storage.RemoveColumns<FHideRowFromUITag>(InRow);
		}
		return true;
	}

	bool FEntityMetaDataOutlinerMirror::RefreshRowVisibility(FResolvedEntityId InNode, bool bInIncludeSubtree)
	{
		if (Tree == nullptr || !Tree->IsValid(InNode))
		{
			return false;
		}

		bool bChangedRow = false;
		// Each node with whether a node above it hides the rows under it
		TArray<TPair<FResolvedEntityId, bool>> Nodes;
		Nodes.Emplace(InNode, HasHiddenAncestor(InNode));
		TArray<FResolvedEntityId> Children;
		while (!Nodes.IsEmpty())
		{
			const TPair<FResolvedEntityId, bool> Entry = Nodes.Pop(EAllowShrinking::No);
			const FResolvedEntityId Node = Entry.Key;
			const bool bUnderHiddenNode = Entry.Value;
			if (const RowHandle* Row = RowByNode.Find(Node))
			{
				bChangedRow |= ApplyRowVisibility(Node, *Row, bUnderHiddenNode);
			}
			if (!bInIncludeSubtree)
			{
				break;
			}

			// Collected first: the visitor runs while the tree is marked as updating
			Children.Reset();
			Tree->ForEachChild(Node, [&Children](FResolvedEntityId Child)
			{
				Children.Add(Child);
			});
			const bool bChildrenUnderHiddenNode = bUnderHiddenNode || HidesRowsUnderIt(Node);
			for (const FResolvedEntityId Child : Children)
			{
				Nodes.Emplace(Child, bChildrenUnderHiddenNode);
			}
		}
		return bChangedRow;
	}

	void FEntityMetaDataOutlinerMirror::QueueRowVisibility(FResolvedEntityId InNode, bool bInIncludeSubtree)
	{
		// A node queued with the rows under it stays so
		bool& bSubtree = PendingVisibilityNodes.FindOrAdd(InNode, false);
		bSubtree |= bInIncludeSubtree;
	}

	bool FEntityMetaDataOutlinerMirror::RefreshQueuedRowVisibility()
	{
		// Taken first: a row change below can run the commands waiting in the storage
		const TMap<FResolvedEntityId, bool> Nodes = MoveTemp(PendingVisibilityNodes);
		PendingVisibilityNodes.Reset();

		bool bChangedRow = false;
		for (const TPair<FResolvedEntityId, bool>& Node : Nodes)
		{
			bChangedRow |= RefreshRowVisibility(Node.Key, /*bInIncludeSubtree=*/ Node.Value);
		}
		return bChangedRow;
	}

	void FEntityMetaDataOutlinerMirror::OnEntityRowHiddenChanged(RowHandle InEntityRow)
	{
		check(IsInGameThread());
		// A row that is not linked needs nothing: the link reads whether the row is hidden
		if (Tree == nullptr || !MetaDataRowByLoadedEntityRow.Contains(InEntityRow))
		{
			return;
		}
		// Only queued, like every other change: the tree may be updating
		PendingHiddenEntityRows.Add(InEntityRow);
	}

	void FEntityMetaDataOutlinerMirror::ApplyHiddenEntityRows()
	{
		const TSet<RowHandle> EntityRows = MoveTemp(PendingHiddenEntityRows);
		PendingHiddenEntityRows.Reset();

		for (const RowHandle EntityRow : EntityRows)
		{
			// A row unlinked since it was queued was handled when it went away
			const RowHandle* MetaDataRow = MetaDataRowByLoadedEntityRow.Find(EntityRow);
			const FEntityMetaDataNodeColumn* NodeColumn = MetaDataRow != nullptr ? Storage.GetColumn<FEntityMetaDataNodeColumn>(*MetaDataRow) : nullptr;
			if (NodeColumn != nullptr && NodeColumn->LoadedEntityRow == EntityRow)
			{
				UpdateHiddenNode(NodeColumn->Node, EntityRow);
			}
		}
	}

	void FEntityMetaDataOutlinerMirror::UpdateHiddenNode(FResolvedEntityId InNode, RowHandle InEntityRow)
	{
		// The row of the level entity is always hidden, and that hides nothing under it: only a node that has a parent counts
		const bool bHidden = Tree != nullptr && Tree->GetParent(InNode).IsSet() && Storage.IsRowAvailable(InEntityRow) && Storage.HasColumns<FHideRowFromUITag>(InEntityRow);
		bool bChanged = false;
		if (bHidden)
		{
			bool bAlreadyHidden = false;
			HiddenNodes.Add(InNode, &bAlreadyHidden);
			bChanged = !bAlreadyHidden;
		}
		else
		{
			bChanged = HiddenNodes.Remove(InNode) > 0;
		}
		if (bChanged)
		{
			QueueRowVisibility(InNode, /*bInIncludeSubtree=*/ true);
		}
	}

	void FEntityMetaDataOutlinerMirror::ApplyReparentedChildren()
	{
		using namespace UE::Editor::DataStorage;

		for (TSet<FResolvedEntityId>::TIterator It = PendingReparentedNodes.CreateIterator(); It; ++It)
		{
			const FResolvedEntityId Node = *It;
			if (!Tree->IsValid(Node))
			{
				It.RemoveCurrent();
				continue;
			}
			// Kept for a later pass while the node has no row to give
			const RowHandle ParentRow = GetRowForChildrenOf(Node);
			if (ParentRow != InvalidRowHandle && Storage.IsRowAssigned(ParentRow))
			{
				ParentChildRows(Node, ParentRow);
				It.RemoveCurrent();
			}
		}
	}

	void FEntityMetaDataOutlinerMirror::ParentChildRows(FResolvedEntityId InNode, RowHandle InParentRow)
	{
		using namespace UE::Editor::DataStorage;

		const FHierarchyHandle Hierarchy = Storage.FindHierarchyByName(UTedsEditorHierarchyFactory::EditorObjectHierarchyName);
		if (Tree == nullptr || !Tree->IsValid(InNode) || !Storage.IsValidHierarchyHandle(Hierarchy))
		{
			return;
		}

		// The children come from the tree, not from the rows under the node's row: a loaded entity row that went away left the rows it had
		// under it with no parent. Collected first: the visitor runs while the tree is marked as updating
		TArray<RowHandle> ChildRows;
		Tree->ForEachChild(InNode, [this, &ChildRows](FResolvedEntityId Child)
		{
			if (const RowHandle* ChildRow = RowByNode.Find(Child))
			{
				ChildRows.Add(*ChildRow);
			}
		});
		for (const RowHandle ChildRow : ChildRows)
		{
			Storage.SetParentRow(Hierarchy, ChildRow, InParentRow);
		}
	}

	int32 FEntityMetaDataOutlinerMirror::ApplyRemoved()
	{
		using namespace UE::Editor::DataStorage;

		TArray<RowHandle> RowsToRemove;
		RowsToRemove.Reserve(PendingRemoved.Num());
		for (const UE::EntityMetaData::Read::FResolvedEntityRemoved& Removed : PendingRemoved)
		{
			DeletedNodes.Remove(Removed.Id);
			HiddenNodes.Remove(Removed.Id);

			RowHandle MetaDataRow = InvalidRowHandle;
			if (!RowByNode.RemoveAndCopyValue(Removed.Id, MetaDataRow))
			{
				continue;
			}

			if (const FEntityMetaDataNodeColumn* NodeColumn = Storage.GetColumn<FEntityMetaDataNodeColumn>(MetaDataRow))
			{
				// The node no longer waits for the package of its class
				StopWaitingForClassPackage(Removed.Id, NodeColumn->MissingClassPackage);

				// The entity link is dropped only while it still points at this row; the entity row then waits for a node at its path again
				const RowHandle EntityRow = NodeColumn->LoadedEntityRow;
				const RowHandle* LinkedMetaDataRow = EntityRow != InvalidRowHandle ? MetaDataRowByLoadedEntityRow.Find(EntityRow) : nullptr;
				if (LinkedMetaDataRow != nullptr && *LinkedMetaDataRow == MetaDataRow)
				{
					MetaDataRowByLoadedEntityRow.Remove(EntityRow);
					if (Storage.IsRowAvailable(EntityRow))
					{
						UnlinkedEntityRows.Add(EntityRow, Removed.Path);
						bRetryUnlinkedEntityRows = true;
					}
				}
			}
			RowsToRemove.Add(MetaDataRow);
		}
		PendingRemoved.Reset();

		if (!RowsToRemove.IsEmpty())
		{
			Storage.BatchRemoveRows(RowsToRemove);
		}
		return RowsToRemove.Num();
	}

	void FEntityMetaDataOutlinerMirror::ApplyUpdated()
	{
		TSet<FResolvedEntityId> Nodes;
		if (bPendingAllUpdated)
		{
			Nodes.Reserve(RowByNode.Num());
			for (const TPair<FResolvedEntityId, RowHandle>& Pair : RowByNode)
			{
				Nodes.Add(Pair.Key);
			}
			// Every row is read again below, which lists the ones whose class is still missing
			NodesByMissingClassPackage.Reset();
			bRetryUnlinkedEntityRows = true;
		}
		else
		{
			// Collected first: the visitor runs while the tree is marked as updating
			TArray<FResolvedEntityId> Subtree;
			for (const UE::EntityMetaData::Read::FResolvedEntityUpdated& Updated : PendingUpdated)
			{
				if (!Tree->IsValid(Updated.Id))
				{
					continue;
				}
				Nodes.Add(Updated.Id);
				if (Updated.bSubtree)
				{
					Subtree.Reset();
					Tree->ForEachInSubtree(Updated.Id, [&Subtree](FResolvedEntityId Descendant)
					{
						Subtree.Add(Descendant);
					});
					Nodes.Append(Subtree);
				}
			}
		}
		PendingUpdated.Reset();
		bPendingAllUpdated = false;

		// A kept handle keeps its name and parent, so only the columns that follow the node's class and binding change.
		// An array is walked, as nodes are appended to it below
		TArray<FResolvedEntityId> NodesToUpdate = Nodes.Array();
		TArray<FResolvedEntityId> Subtree;
		for (int32 Index = 0; Index < NodesToUpdate.Num(); ++Index)
		{
			const FResolvedEntityId Node = NodesToUpdate[Index];
			if (const RowHandle* Row = RowByNode.Find(Node); Row != nullptr && Tree->IsValid(Node))
			{
				// Copied: the columns added below can run the commands waiting in the storage
				const RowHandle MetaDataRow = *Row;
				const FNodeClassAndPackage ClassAndPackage = ReadNodeClassAndPackage(Node);

				// The tree does not report a package change for the nodes under the node. The ones that have no record of their own are
				// saved in its package, so their rows are read again here
				const FTypedElementPackageReference* PackageReference = Storage.GetColumn<FTypedElementPackageReference>(MetaDataRow);
				const RowHandle PreviousPackageRow = PackageReference != nullptr ? PackageReference->Row : UE::Editor::DataStorage::InvalidRowHandle;
				if (PreviousPackageRow != ClassAndPackage.PackageRow)
				{
					// Collected first: the visitor runs while the tree is marked as updating
					Subtree.Reset();
					Tree->ForEachInSubtree(Node, [&Subtree](FResolvedEntityId Descendant)
					{
						Subtree.Add(Descendant);
					});
					for (const FResolvedEntityId Descendant : Subtree)
					{
						bool bAlreadyListed = false;
						Nodes.Add(Descendant, &bAlreadyListed);
						if (!bAlreadyListed)
						{
							NodesToUpdate.Add(Descendant);
						}
					}
				}

				WriteClassColumns(Node, MetaDataRow, ClassAndPackage);
				SyncOptionalColumns(MetaDataRow, ClassAndPackage);
			}
		}
	}

	int32 FEntityMetaDataOutlinerMirror::ApplyAdded()
	{
		using namespace UE::Editor::DataStorage;

		// Parents come before children in each change set and in a depth first walk; a node can be listed twice (a walk, then an OnRebuilt)
		TArray<FResolvedEntityId> Nodes;
		Nodes.Reserve(PendingAdded.Num());
		TSet<FResolvedEntityId> Listed;
		Listed.Reserve(PendingAdded.Num());
		for (const FResolvedEntityId Node : PendingAdded)
		{
			if (!Tree->IsValid(Node) || RowByNode.Contains(Node))
			{
				continue;
			}
			bool bAlreadyListed = false;
			Listed.Add(Node, &bAlreadyListed);
			if (!bAlreadyListed)
			{
				Nodes.Add(Node);
			}
		}
		PendingAdded.Reset();

		if (Nodes.IsEmpty())
		{
			return 0;
		}

		// Read first: reading can create the row of a node's package, which is not done while the rows are created
		TArray<FNodeClassAndPackage> ClassAndPackageOfNodes;
		ClassAndPackageOfNodes.Reserve(Nodes.Num());
		for (const FResolvedEntityId Node : Nodes)
		{
			ClassAndPackageOfNodes.Add(ReadNodeClassAndPackage(Node));
		}

		TArray<RowHandle> Rows;
		Rows.Reserve(Nodes.Num());
		Storage.BatchAddRow(Table, Nodes.Num(), [this, &Nodes, &ClassAndPackageOfNodes, &Rows](RowHandle Row)
		{
			if (Nodes.IsValidIndex(Rows.Num()))
			{
				FillNewRow(Nodes[Rows.Num()], Row, ClassAndPackageOfNodes[Rows.Num()]);
			}
			Rows.Add(Row);
		});
		if (!ensureMsgf(Rows.Num() == Nodes.Num(), TEXT("BatchAddRow created %d rows for %d entity metadata nodes"), Rows.Num(), Nodes.Num()))
		{
			Storage.BatchRemoveRows(Rows);
			return 0;
		}

		for (int32 Index = 0; Index < Nodes.Num(); ++Index)
		{
			RowByNode.Add(Nodes[Index], Rows[Index]);
		}

		// Done once the rows exist: the columns only some rows get, and the package hierarchy. Adding one moves the row
		AddOptionalColumnsToNewRows(Rows, ClassAndPackageOfNodes);
		for (int32 Index = 0; Index < Nodes.Num(); ++Index)
		{
			SyncOptionalColumns(Rows[Index], ClassAndPackageOfNodes[Index]);
		}

		// Linked before parenting, so that the children of a node whose entity is loaded go straight to the entity row. The rows that
		// waited are tried as well: one of the rows just created may be the one of their node
		bRetryUnlinkedEntityRows = true;
		RetryUnlinkedEntityRows();

		const FHierarchyHandle Hierarchy = Storage.FindHierarchyByName(UTedsEditorHierarchyFactory::EditorObjectHierarchyName);
		if (Storage.IsValidHierarchyHandle(Hierarchy))
		{
			for (int32 Index = 0; Index < Nodes.Num(); ++Index)
			{
				const FResolvedEntityId Parent = Tree->GetParent(Nodes[Index]);
				const RowHandle ParentRow = Parent.IsSet() ? GetRowForChildrenOf(Parent) : InvalidRowHandle;
				if (ParentRow != InvalidRowHandle && Storage.IsRowAssigned(ParentRow))
				{
					Storage.SetParentRow(Hierarchy, Rows[Index], ParentRow);
				}
			}
		}

		// A row is created shown. Hidden here, not at the end of Tick with the rows that existed before, so that it does not count as a row
		// the outliners must be refreshed for: no outliner has it yet
		for (int32 Index = 0; Index < Nodes.Num(); ++Index)
		{
			ApplyRowVisibility(Nodes[Index], Rows[Index], HasHiddenAncestor(Nodes[Index]));
		}
		return Rows.Num();
	}

	void FEntityMetaDataOutlinerMirror::FillNewRow(FResolvedEntityId InNode, RowHandle InRow, const FNodeClassAndPackage& InClassAndPackage)
	{
		const FName Name = Tree->GetName(InNode);

		if (FEntityMetaDataNodeColumn* NodeColumn = Storage.GetColumn<FEntityMetaDataNodeColumn>(InRow))
		{
			NodeColumn->Node = InNode;
			NodeColumn->LoadedEntityRow = UE::Editor::DataStorage::InvalidRowHandle;
			NodeColumn->LoadedEntity.Reset();
		}

		// The same label a loaded entity gets from its object name
		if (FTypedElementLabelColumn* LabelColumn = Storage.GetColumn<FTypedElementLabelColumn>(InRow))
		{
			LabelColumn->Label = ::Verse::Names::UEPropToVerseName(Name);
			if (FTypedElementLabelHashColumn* LabelHashColumn = Storage.GetColumn<FTypedElementLabelHashColumn>(InRow))
			{
				const FString& Label = LabelColumn->Label;
				LabelHashColumn->LabelHash = CityHash64(reinterpret_cast<const char*>(*Label), Label.Len() * sizeof(**Label));
			}
		}

		UWorld* WorldPtr = World.Get();
		if (FTypedElementWorldColumn* WorldColumn = Storage.GetColumn<FTypedElementWorldColumn>(InRow))
		{
			WorldColumn->World = WorldPtr;
		}
		if (FTypedElementLevelColumn* LevelColumn = Storage.GetColumn<FTypedElementLevelColumn>(InRow))
		{
			LevelColumn->Level = WorldPtr ? WorldPtr->PersistentLevel.Get() : nullptr;
		}
		if (FEditorDataStorageUObjectIdNameColumn* IdNameColumn = Storage.GetColumn<FEditorDataStorageUObjectIdNameColumn>(InRow))
		{
			IdNameColumn->IdName = Name;
		}
		// Left with no package row for a node that has no package: SyncOptionalColumns then removes the column
		if (FTypedElementPackageReference* PackageReference = Storage.GetColumn<FTypedElementPackageReference>(InRow))
		{
			PackageReference->Row = InClassAndPackage.PackageRow;
		}

		WriteClassColumns(InNode, InRow, InClassAndPackage);
	}

	void FEntityMetaDataOutlinerMirror::WriteClassColumns(FResolvedEntityId InNode, RowHandle InRow, const FNodeClassAndPackage& InClassAndPackage)
	{
		const FTopLevelAssetPath& ClassPath = InClassAndPackage.ClassPath;
		const UClass* Class = InClassAndPackage.Class;

		if (FEntityMetaDataNodeColumn* NodeColumn = Storage.GetColumn<FEntityMetaDataNodeColumn>(InRow))
		{
			NodeColumn->bTemplateOnly = !Tree->HasStoreEntity(InNode);
			const FName MissingClassPackage = Class == nullptr && ClassPath.IsValid() ? ClassPath.GetPackageName() : FName();
			// The node no longer waits for the package of the class it had before, and is read again once the package of its class is loaded
			if (NodeColumn->MissingClassPackage != MissingClassPackage)
			{
				StopWaitingForClassPackage(InNode, NodeColumn->MissingClassPackage);
			}
			if (!MissingClassPackage.IsNone())
			{
				NodesByMissingClassPackage.FindOrAdd(MissingClassPackage).Add(InNode);
			}
			NodeColumn->MissingClassPackage = MissingClassPackage;
		}
		if (FTypedElementClassTypeInfoColumn* TypeInfoColumn = Storage.GetColumn<FTypedElementClassTypeInfoColumn>(InRow))
		{
			// A class that is not in memory is stood in for by the entity base class, as an unloaded actor is by its native class
			TypeInfoColumn->TypeInfo = Class != nullptr ? Class : verse::entity::StaticClass();
		}
		// The column is experimental. It is what lets the type cell show the name of a class that is not in memory
PRAGMA_DISABLE_EXPERIMENTAL_WARNINGS
		if (FTypedElementTypeInfoDisplayOverrideColumn* TypeDisplayColumn = Storage.GetColumn<FTypedElementTypeInfoDisplayOverrideColumn>(InRow))
		{
			TypeDisplayColumn->TypeDisplayName = GetClassDisplayName(ClassPath, Class);
		}
PRAGMA_ENABLE_EXPERIMENTAL_WARNINGS
		// The column is in the table, so the icon is always taken from it, loaded class or not
		if (FTypedElementIconOverrideColumn* IconColumn = Storage.GetColumn<FTypedElementIconOverrideColumn>(InRow))
		{
			IconColumn->IconName = Tree->GetOwnPrefabClass(InNode).IsValid() ? Private::GetPrefabIconName() : Private::GetEntityIconName();
		}
	}

	FEntityMetaDataOutlinerMirror::FNodeClassAndPackage FEntityMetaDataOutlinerMirror::ReadNodeClassAndPackage(FResolvedEntityId InNode)
	{
		using namespace UE::Editor::DataStorage;
		using namespace UE::EntityMetaData;

		FNodeClassAndPackage Result;
		Result.ClassPath = ReadNodeClass(InNode);
		// Only a class already in memory: nothing is loaded for an unloaded entity
		if (Result.ClassPath.IsValid())
		{
			Result.Class = ClassResolver ? ClassResolver(Result.ClassPath) : FindObject<UClass>(Result.ClassPath);
		}

		// A prefab by the rule of a loaded entity row: the row's class is a prefab. Only a class in memory can tell
		if (Result.Class != nullptr)
		{
			// TSubclassOf can't convert from const UClass*
			const UE::SceneGraphUtil::EPrefabType PrefabType = UE::SceneGraphUtil::GetPrefabType(const_cast<UClass*>(Result.Class));
			Result.bIsPrefab = PrefabType != UE::SceneGraphUtil::EPrefabType::NotPrefab;
			Result.bIsVersePrefab = PrefabType == UE::SceneGraphUtil::EPrefabType::Verse;
		}

		// The package the node is saved in: its own, or the one of the nearest node above it that is stored. Only a node saved in its own
		// package is that package's primary object
		FName PackageName;
		bool bIsPrimaryPackageObject = false;
		const FEntityMetaDataStore& Store = Tree->GetStore();
		for (FResolvedEntityId Stored = InNode; Stored.IsSet(); Stored = Tree->GetParent(Stored))
		{
			const FEntityMetaDataId StoreEntityId = Tree->GetStoreEntityId(Stored);
			if (!StoreEntityId.IsSet())
			{
				continue;
			}
			// A store change not flushed yet can leave the store id stale
			if (Store.IsValid(StoreEntityId))
			{
				PackageName = Store.GetPackageName(StoreEntityId);
				bIsPrimaryPackageObject = Stored == InNode && Store.GetRecord(StoreEntityId).bExternalPackage;
			}
			break;
		}
		Result.PackageRow = FindOrAddPackageRow(PackageName);
		Result.bIsPrimaryPackageObject = bIsPrimaryPackageObject && Result.PackageRow != InvalidRowHandle;
		return Result;
	}

	void FEntityMetaDataOutlinerMirror::AddOptionalColumnsToNewRows(TConstArrayView<RowHandle> InRows, TConstArrayView<FNodeClassAndPackage> InClassAndPackageOfNodes)
	{
		using namespace UE::Editor::DataStorage;

		// One bit per optional column: a combination of them is the index of the rows that get exactly those columns.
		// The package reference is not one of them: a column added to a batch of rows is added empty, and what observes the reference
		// (revision control, where it follows the package of every row) reads the package row before this function can write it.
		// The rows are created with the reference, filled by FillNewRow
		constexpr int32 PrimaryPackageObjectBit = 1 << 0;
		constexpr int32 PrefabBit = 1 << 1;
		constexpr int32 NumCombinations = 1 << 2;

		TArray<RowHandle> RowsByCombination[NumCombinations];
		for (int32 Index = 0; Index < InRows.Num(); ++Index)
		{
			const FNodeClassAndPackage& ClassAndPackage = InClassAndPackageOfNodes[Index];
			const int32 Combination = (ClassAndPackage.bIsPrimaryPackageObject ? PrimaryPackageObjectBit : 0) | (ClassAndPackage.bIsPrefab ? PrefabBit : 0);
			RowsByCombination[Combination].Add(InRows[Index]);
		}

		// Combination 0 gets no optional column
		for (int32 Combination = 1; Combination < NumCombinations; ++Combination)
		{
			if (RowsByCombination[Combination].IsEmpty())
			{
				continue;
			}
			TArray<const UScriptStruct*, TInlineAllocator<2>> Columns;
			if ((Combination & PrimaryPackageObjectBit) != 0)
			{
				Columns.Add(FTedsPrimaryPackageObjectTag::StaticStruct());
			}
			if ((Combination & PrefabBit) != 0)
			{
				Columns.Add(FPrefabColumn::StaticStruct());
			}
			Storage.BatchAddRemoveColumns(RowsByCombination[Combination], Columns, TConstArrayView<const UScriptStruct*>());
		}

		// The prefab column was added empty: each row's values are written in place. Nothing that observes the column added matches a
		// metadata row
		for (int32 Index = 0; Index < InRows.Num(); ++Index)
		{
			const FNodeClassAndPackage& ClassAndPackage = InClassAndPackageOfNodes[Index];
			if (FPrefabColumn* PrefabColumn = Storage.GetColumn<FPrefabColumn>(InRows[Index]))
			{
				PrefabColumn->Prefab = ClassAndPackage.Class;
				PrefabColumn->Type = ClassAndPackage.bIsVersePrefab ? ECorePrefabType::Verse : ECorePrefabType::Blueprint;
			}
		}
	}

	void FEntityMetaDataOutlinerMirror::SyncOptionalColumns(RowHandle InRow, const FNodeClassAndPackage& InClassAndPackage)
	{
		using namespace UE::Editor::DataStorage;

		const RowHandle PackageRow = InClassAndPackage.PackageRow;
		const FTypedElementPackageReference* PackageReference = Storage.GetColumn<FTypedElementPackageReference>(InRow);
		const bool bHadPackageReference = PackageReference != nullptr;
		bool bHasPackageReference = bHadPackageReference;

		// The node is now saved in another package: an entity that was given a package of its own, or that went back into the package of
		// the entity above it. The reference is removed and added again, not rewritten in place: where revision control follows the
		// package of every row, it starts doing so when the reference column is added. Where it only follows the packages of the rows
		// that have a status cell on screen (every provider but Lore), this changes nothing: a cell built before the change keeps
		// following the old package until it is built again. Removed here, on its own, so that the column is seen added by the change below
		if (bHasPackageReference && PackageRow != InvalidRowHandle && PackageReference->Row != PackageRow)
		{
			Storage.RemoveColumns<FTypedElementPackageReference>(InRow);
			bHasPackageReference = false;
		}

		{
			// Every column added or removed below is applied when the scope ends, as one change: the row moves once
			Queries::FBuilderScope Scope = Storage.CreateBuilderScope(InRow);

			const ECorePrefabType PrefabType = InClassAndPackage.bIsVersePrefab ? ECorePrefabType::Verse : ECorePrefabType::Blueprint;
			FPrefabColumn* PrefabColumn = Storage.GetColumn<FPrefabColumn>(InRow);
			if (InClassAndPackage.bIsPrefab && PrefabColumn != nullptr)
			{
				PrefabColumn->Prefab = InClassAndPackage.Class;
				PrefabColumn->Type = PrefabType;
			}
			else if (InClassAndPackage.bIsPrefab)
			{
				// The type cell of a row shown without the column is plain text: the tag makes that cell rebuild itself as the prefab link
				Storage.ChangeColumns(Scope).AddData(FPrefabColumn{ .Prefab = InClassAndPackage.Class, .Type = PrefabType }).AddZeroed<FTypedElementSyncFromWorldTag>().Commit();
			}
			else if (PrefabColumn != nullptr)
			{
				Storage.ChangeColumns(Scope).Remove<FPrefabColumn>().Commit();
				// A type cell built as the prefab link keeps reading the removed column, and nothing builds it again as plain text: the outliners are refreshed
				bPendingFullRefresh = true;
			}

			if (PackageRow != InvalidRowHandle && !bHasPackageReference)
			{
				FTypedElementPackageReference NewPackageReference;
				NewPackageReference.Row = PackageRow;
				Storage.ChangeColumns(Scope).AddData(MoveTemp(NewPackageReference)).Commit();
			}
			else if (PackageRow == InvalidRowHandle && bHasPackageReference)
			{
				Storage.ChangeColumns(Scope).Remove<FTypedElementPackageReference>().Commit();
			}

			if (InClassAndPackage.bIsPrimaryPackageObject != Storage.HasColumns<FTedsPrimaryPackageObjectTag>(InRow))
			{
				if (InClassAndPackage.bIsPrimaryPackageObject)
				{
					Storage.ChangeColumns(Scope).AddZeroed<FTedsPrimaryPackageObjectTag>().Commit();
				}
				else
				{
					Storage.ChangeColumns(Scope).Remove<FTedsPrimaryPackageObjectTag>().Commit();
				}
			}
		}

		const FHierarchyHandle PackageHierarchy = Storage.FindHierarchyByName(PackageHierarchyName);
		if (Storage.IsValidHierarchyHandle(PackageHierarchy))
		{
			if (PackageRow != InvalidRowHandle)
			{
				if (Storage.GetParentRow(PackageHierarchy, InRow) != PackageRow)
				{
					Storage.SetParentRow(PackageHierarchy, InRow, PackageRow);
				}
			}
			// Only a row that is under a package row: a row created for a node that has no package had the reference and no parent
			else if (bHadPackageReference && Storage.GetParentRow(PackageHierarchy, InRow) != InvalidRowHandle)
			{
				Storage.SetParentRow(PackageHierarchy, InRow, InvalidRowHandle);
			}
		}
	}

	bool FEntityMetaDataOutlinerMirror::MakePackageFilePath(FName InPackageName, bool bInIsMapPackage, FString& OutFullFilePath)
	{
		FString Filename;
		if (InPackageName.IsNone() || !FPackageName::TryConvertLongPackageNameToFilename(InPackageName.ToString(), Filename, bInIsMapPackage ? FPackageName::GetMapPackageExtension() : FPackageName::GetAssetPackageExtension()))
		{
			return false;
		}
		FPaths::NormalizeFilename(Filename);
		OutFullFilePath = FPaths::ConvertRelativePathToFull(Filename);
		return true;
	}

	FEntityMetaDataOutlinerMirror::RowHandle FEntityMetaDataOutlinerMirror::FindOrAddPackageRow(FName InPackageName)
	{
		using namespace UE::Editor::DataStorage;

		if (InPackageName.IsNone())
		{
			return InvalidRowHandle;
		}
		if (const RowHandle* KnownRow = PackageRows.Find(InPackageName); KnownRow != nullptr && Storage.IsRowAvailable(*KnownRow))
		{
			return *KnownRow;
		}

		// The key a loaded object's package row has: the full path of the package's file. The world's own package is the only map
		const UWorld* WorldPtr = World.Get();
		const bool bIsMapPackage = WorldPtr != nullptr && WorldPtr->GetPackage()->GetFName() == InPackageName;
		FString FullFilePath;
		if (!MakePackageFilePath(InPackageName, bIsMapPackage, FullFilePath))
		{
			return InvalidRowHandle;
		}

		RowHandle PackageRow = Storage.LookupMappedRow(UE::Editor::RevisionControl::MappingDomain, FMapKeyView(FullFilePath));
		if (!Storage.IsRowAvailable(PackageRow))
		{
			const TableHandle PackageTable = Storage.FindTable(PackageTableName);
			if (PackageTable == InvalidTableHandle)
			{
				return InvalidRowHandle;
			}
			PackageRow = Storage.AddRow(PackageTable);
			Storage.MapRow(UE::Editor::RevisionControl::MappingDomain, FMapKey(FullFilePath), PackageRow);

			FTypedElementPackagePathColumn PathColumn;
			PathColumn.Path = InPackageName.ToString();
			Storage.AddColumn(PackageRow, MoveTemp(PathColumn));

			FTypedElementPackageFilePathOnDiskColumn FilePathOnDiskColumn;
			FilePathOnDiskColumn.FilePathOnDisk = FullFilePath;
			Storage.AddColumn(PackageRow, MoveTemp(FilePathOnDiskColumn));
		}
		PackageRows.Add(InPackageName, PackageRow);
		return PackageRow;
	}

	FTopLevelAssetPath FEntityMetaDataOutlinerMirror::ReadNodeClass(FResolvedEntityId InNode) const
	{
		using namespace UE::EntityMetaData;

		// A stored node saves its class in its record; the store id is checked as a store change not flushed yet can leave it stale
		const FEntityMetaDataId StoreEntityId = Tree->GetStoreEntityId(InNode);
		if (StoreEntityId.IsSet())
		{
			const FEntityMetaDataStore& Store = Tree->GetStore();
			return Store.IsValid(StoreEntityId) ? Store.GetClassPath(StoreEntityId) : FTopLevelAssetPath();
		}
		return ReadTemplateOnlyNodeClass(InNode);
	}

	FTopLevelAssetPath FEntityMetaDataOutlinerMirror::ReadTemplateOnlyNodeClass(FResolvedEntityId InNode) const
	{
		FTopLevelAssetPath Class;
		if (!UE::EntityMetaData::Read::GetEntityClass(*Tree, InNode, Class).HasOutput())
		{
			return FTopLevelAssetPath();
		}
		return Class;
	}

	const FText& FEntityMetaDataOutlinerMirror::GetClassDisplayName(const FTopLevelAssetPath& InClassPath, const UClass* InClass)
	{
		if (!InClassPath.IsValid())
		{
			return FText::GetEmpty();
		}
		TMap<FName, FText>& DisplayNamesOfPackage = ClassDisplayNames.FindOrAdd(InClassPath.GetPackageName());
		if (const FText* DisplayName = DisplayNamesOfPackage.Find(InClassPath.GetAssetName()))
		{
			return *DisplayName;
		}
		return DisplayNamesOfPackage.Add(InClassPath.GetAssetName(), UE::SceneGraphEditorUtil::GetVerseClassDisplayNameText(InClassPath.GetAssetName(), InClass));
	}

	FEntityMetaDataOutlinerMirror::RowHandle FEntityMetaDataOutlinerMirror::GetRowForChildrenOf(FResolvedEntityId InNode) const
	{
		using namespace UE::Editor::DataStorage;

		const RowHandle* MetaDataRow = RowByNode.Find(InNode);
		if (MetaDataRow == nullptr)
		{
			return InvalidRowHandle;
		}
		if (const FEntityMetaDataNodeColumn* NodeColumn = Storage.GetColumn<FEntityMetaDataNodeColumn>(*MetaDataRow))
		{
			if (NodeColumn->LoadedEntityRow != InvalidRowHandle && Storage.IsRowAvailable(NodeColumn->LoadedEntityRow))
			{
				return NodeColumn->LoadedEntityRow;
			}
		}
		return *MetaDataRow;
	}

	void FEntityMetaDataOutlinerMirror::OnEntityRowAdded(RowHandle InEntityRow, const FSoftObjectPath& InEntityPath)
	{
		check(IsInGameThread());
		if (Tree == nullptr)
		{
			return;
		}

		// Only queued: the next Tick links the row, or keeps it waiting while no node is at its path (not flushed, or not saved)
		PendingAddedEntityRows.Add(InEntityRow, InEntityPath);
	}

	void FEntityMetaDataOutlinerMirror::OnEntityRowRemoved(RowHandle InEntityRow)
	{
		check(IsInGameThread());
		UnlinkedEntityRows.Remove(InEntityRow);
		PendingAddedEntityRows.Remove(InEntityRow);
		if (Tree == nullptr)
		{
			return;
		}

		if (MetaDataRowByLoadedEntityRow.Contains(InEntityRow))
		{
			PendingRemovedEntityRows.Add(InEntityRow);
		}
	}

	bool FEntityMetaDataOutlinerMirror::TryLink(RowHandle InEntityRow, const FSoftObjectPath& InEntityPath)
	{
		using namespace UE::Editor::DataStorage;

		if (Tree == nullptr || InEntityPath.IsNull())
		{
			return false;
		}
		// A row that is only reserved would drop the children parented to it: the entity row waits until it is assigned
		if (!Storage.IsRowAssigned(InEntityRow))
		{
			return false;
		}

		// Reads only the store's path index and the tree's nodes, so it is safe with a change pending; the node may then be one the next
		// flush removes, which unlinks it again
		const FResolvedEntityId Node = Tree->FindByPath(InEntityPath);
		if (!Node.IsSet() || !Tree->IsValid(Node))
		{
			return false;
		}
		const RowHandle* NodeMetaDataRow = RowByNode.Find(Node);
		if (NodeMetaDataRow == nullptr)
		{
			return false;
		}
		const RowHandle MetaDataRow = *NodeMetaDataRow;
		FEntityMetaDataNodeColumn* NodeColumn = Storage.GetColumn<FEntityMetaDataNodeColumn>(MetaDataRow);
		if (NodeColumn == nullptr)
		{
			return false;
		}
		const RowHandle PreviousEntityRow = NodeColumn->LoadedEntityRow;
		if (PreviousEntityRow == InEntityRow)
		{
			return true;
		}
		// Not relinked while its entity row is alive: a new unsaved entity at the old path of a renamed entity does not take the node
		if (PreviousEntityRow != InvalidRowHandle && Storage.IsRowAvailable(PreviousEntityRow))
		{
			return false;
		}
		if (PreviousEntityRow != InvalidRowHandle)
		{
			if (const RowHandle* PreviousMetaDataRow = MetaDataRowByLoadedEntityRow.Find(PreviousEntityRow); PreviousMetaDataRow != nullptr && *PreviousMetaDataRow == MetaDataRow)
			{
				MetaDataRowByLoadedEntityRow.Remove(PreviousEntityRow);
			}
		}

		const FTypedElementUObjectColumn* EntityObjectColumn = Storage.GetColumn<FTypedElementUObjectColumn>(InEntityRow);
		NodeColumn->LoadedEntityRow = InEntityRow;
		NodeColumn->LoadedEntity = EntityObjectColumn != nullptr ? EntityObjectColumn->Object.Get() : nullptr;
		MetaDataRowByLoadedEntityRow.Add(InEntityRow, MetaDataRow);

		// The row is hidden at the end of Tick. A live entity row at the node's path means the entity is there again (a delete that was undone): the node is no longer deleted, and the rows under it are shown again
		const bool bWasDeleted = DeletedNodes.Remove(Node) > 0;
		QueueRowVisibility(Node, /*bInIncludeSubtree=*/ bWasDeleted);
		
		// An entity row that is hidden hides the rows under its node as well
		UpdateHiddenNode(Node, InEntityRow);

		// Parent child rows of this node to the entity row
		ParentChildRows(Node, InEntityRow);
		return true;
	}

	void FEntityMetaDataOutlinerMirror::RetryUnlinkedEntityRows()
	{
		// The rows added since the last Tick are always tried. The ones that already waited found no node to link to, and are tried again
		// only when the pass did something that can change that
		const bool bRetryWaitingRows = bRetryUnlinkedEntityRows;
		bRetryUnlinkedEntityRows = false;

		// A copy is walked: a link changes rows, which can run the commands waiting in the storage
		TArray<TPair<RowHandle, FSoftObjectPath>> EntityRowsToTry = bRetryWaitingRows ? UnlinkedEntityRows.Array() : TArray<TPair<RowHandle, FSoftObjectPath>>();
		EntityRowsToTry.Append(PendingAddedEntityRows.Array());
		PendingAddedEntityRows.Reset();

		for (const TPair<RowHandle, FSoftObjectPath>& UnlinkedEntityRow : EntityRowsToTry)
		{
			const RowHandle EntityRow = UnlinkedEntityRow.Key;
			if (!Storage.IsRowAvailable(EntityRow))
			{
				UnlinkedEntityRows.Remove(EntityRow);
				continue;
			}
			// Nothing tells when a reserved row is assigned: it is kept with the added rows, so that the next Tick tries it again
			if (!Storage.IsRowAssigned(EntityRow))
			{
				UnlinkedEntityRows.Remove(EntityRow);
				PendingAddedEntityRows.Add(EntityRow, UnlinkedEntityRow.Value);
				continue;
			}

			// The entity's current path when its object is there: a saved rename moves the entity to the node at its new path
			FSoftObjectPath EntityPath = UnlinkedEntityRow.Value;
			if (const FTypedElementUObjectColumn* ObjectColumn = Storage.GetColumn<FTypedElementUObjectColumn>(EntityRow))
			{
				if (const UObject* Object = ObjectColumn->Object.Get())
				{
					EntityPath = FSoftObjectPath(Object);
				}
			}

			if (TryLink(EntityRow, EntityPath))
			{
				UnlinkedEntityRows.Remove(EntityRow);
			}
			else
			{
				// A row added since the last Tick was tried for the first time: it starts waiting here. A row that already waited is in
				// the map, and adding it again changes nothing
				UnlinkedEntityRows.Add(EntityRow, UnlinkedEntityRow.Value);
			}
		}
	}
}
