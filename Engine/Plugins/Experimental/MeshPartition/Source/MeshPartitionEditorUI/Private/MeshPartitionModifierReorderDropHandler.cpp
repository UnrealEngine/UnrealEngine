// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "MeshPartitionModifierReorderDropHandler.h"

#include "Columns/LayerOutlinerColumns.h"
#include "DragAndDrop/DropOperationInput.h"
#include "DragAndDrop/DropOperationSystem.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "ITedsTableViewer.h"
#include "MeshPartitionOutlinerHierarchy.h"
#include "MeshPartitionOutlinerPriority.h"
#include "Misc/Optional.h"
#include "ScopedTransaction.h"
#include "TedsOperationInput.h"
#include "TedsTableViewerWidgetColumns.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Widgets/Notifications/SNotificationList.h"

#define LOCTEXT_NAMESPACE "MeshPartitionModifierReorderDropHandler"

namespace UE::MeshPartition
{

namespace ReorderDropLocals
{
	using namespace Editor::DataStorage;
	using namespace Editor::DataStorage::Operations;
	using namespace OutlinerPriority;

	/** A dragged row, with its associated modifier or loaded cluster. */
	struct FDraggedEntry : public FRowSortInfo
	{
		FPriorityEntry Entry;
	};

	/** Bookkeeping for a drop action. */
	struct FDropPlan
	{
		/** Layer or cluster row whose children are being reordered. */
		RowHandle GroupRow = InvalidRowHandle;
		/** Child of GroupRow to insert below, or InvalidRowHandle to insert at the top. */
		RowHandle InsertBelowRow = InvalidRowHandle;
		/** Dragged rows in table order. Members of a dragged cluster are left out, as they move with it. */
		TArray<FDraggedEntry> Dragged;
		/** Priority layer to assign to the dragged rows, or unset to leave their layers alone. */
		TOptional<FName> PriorityLayer;
		/** New sub-priorities are spread evenly inside this open interval. */
		double UpperBound = 0.0;
		double LowerBound = 0.0;
	};

	static RowHandle GetParentRow(const ICoreProvider& Storage, RowHandle Row)
	{
		const FMegaMeshRowParentColumn* ParentColumn = Storage.GetColumn<FMegaMeshRowParentColumn>(Row);
		return ParentColumn ? ParentColumn->Parent : InvalidRowHandle;
	}

	/** @return The cluster row a member modifier sits under, or InvalidRowHandle for any other row. */
	static RowHandle GetMemberClusterRow(const ICoreProvider& Storage, RowHandle Row)
	{
		const RowHandle ParentRow = GetParentRow(Storage, Row);
		return OutlinerHierarchy::IsClusterRow(Storage, ParentRow) ? ParentRow : InvalidRowHandle;
	}

	/** @return The priority layer to assign to rows dropped into GroupRow. Unset for a cluster, as its members keep their own layer setting (the cluster's layer places them). */
	static TOptional<FName> GetGroupPriorityLayer(const ICoreProvider& Storage, RowHandle GroupRow)
	{
		if (OutlinerHierarchy::IsClusterRow(Storage, GroupRow))
		{
			return {};
		}

		const FMegaMeshLayerNameColumn* LayerNameColumn = Storage.GetColumn<FMegaMeshLayerNameColumn>(GroupRow);
		if (LayerNameColumn == nullptr)
		{
			return {};
		}

		const FMegaMeshPriorityColumn* PriorityColumn = Storage.GetColumn<FMegaMeshPriorityColumn>(GroupRow);
		if (PriorityColumn == nullptr)
		{
			return {};
		}

		// Clear the layer if dropping to the unassigned group (the unassigned group's column has a display label, not a layer name)
		return PriorityColumn->Priority == UngroupedLayerIndex ? FName() : LayerNameColumn->Name;
	}

	/** @return GroupRow's children in table order (descending priority), minus ExcludedRows. */
	static TArray<FSortableRow> CollectSiblings(const ICoreProvider& Storage, RowHandle GroupRow, const TSet<RowHandle>& ExcludedRows)
	{
		TArray<FSortableRow> Siblings = CollectOrderedChildren(Storage, GroupRow);
		Siblings.RemoveAll([&ExcludedRows](const FSortableRow& Child)
		{
			return ExcludedRows.Contains(Child.Row);
		});
		return Siblings;
	}

	/**
	 * Finds the open sub-priority interval that NumDragged rows are spread into when inserted below Siblings[InsertBelowIndex],
	 * or at the top when InsertBelowIndex is INDEX_NONE.
	 * Assumes Siblings is non-empty; an empty group has nothing left to insert relative to.
	 * @return False when the interval is too narrow for NumDragged distinct values.
	 */
	static bool ComputeInsertBounds(const TArray<FSortableRow>& Siblings, int32 InsertBelowIndex, int32 NumDragged, double& OutUpperBound, double& OutLowerBound)
	{
		// Room to add above the top row or below the bottom one
		const double Padding = static_cast<double>(NumDragged + 1);

		if (InsertBelowIndex == INDEX_NONE)
		{
			OutUpperBound = Siblings[0].SubPriority + Padding;
			OutLowerBound = Siblings[0].SubPriority;
			return true;
		}

		if (InsertBelowIndex == Siblings.Num() - 1)
		{
			OutUpperBound = Siblings.Last().SubPriority;
			OutLowerBound = Siblings.Last().SubPriority - Padding;
			return true;
		}

		OutUpperBound = Siblings[InsertBelowIndex].SubPriority;
		OutLowerBound = Siblings[InsertBelowIndex + 1].SubPriority;
		return (OutUpperBound - OutLowerBound) / Padding >= MinSubPriorityGap;
	}

	/**
	 * Decides whether a drop is allowed, what should be dropped, and where.
	 * @param OutError Optionally set to a reason the drop was refused
	 * @return True if a drop is allowed, false if refused
	 */
	static bool BuildDropPlan(const ICoreProvider& Storage, FRowHandleArrayView InputRows, FDropPlan& OutPlan, FText& OutError)
	{
		if (InputRows.Num() == 0)
		{
			return false;
		}

		// All InputRows have the same drop target, so just read off the first
		const RowHandle TargetRow = Utilities::GetDropTargetRow(Storage, InputRows[0]);
		if (TargetRow == InvalidRowHandle)
		{
			return false;
		}

		TSet<RowHandle> SourceRows;
		SourceRows.Reserve(InputRows.Num());
		for (const RowHandle InputRow : InputRows)
		{
			const RowHandle SourceRow = Utilities::GetSourceRow(Storage, InputRow);
			if (SourceRow == InvalidRowHandle || SourceRow == TargetRow)
			{
				return false;
			}
			SourceRows.Add(SourceRow);
		}

		// Don't allow dropping a cluster inside itself
		const RowHandle TargetClusterRow = GetMemberClusterRow(Storage, TargetRow);
		if (TargetClusterRow != InvalidRowHandle && SourceRows.Contains(TargetClusterRow))
		{
			return false;
		}

		// Sources are either all members of one cluster, or all layer-level rows (standalone modifiers and clusters)
		RowHandle SourcesClusterRow = InvalidRowHandle;
		bool bAnyLayerLevelSource = false;

		for (const RowHandle SourceRow : SourceRows)
		{
			FDraggedEntry Dragged;
			const EPriorityEntryResult EntryResult = MakePriorityEntry(Storage, SourceRow, Dragged.Entry);
			if (EntryResult == EPriorityEntryResult::ClusterNotLoaded)
			{
				OutError = LOCTEXT("ClusterNotLoaded", "Load the cluster to reorder it.");
				return false;
			}
			if (EntryResult != EPriorityEntryResult::Ok)
			{
				return false;
			}
			Dragged.SubPriority = GetSubPriority(Dragged.Entry);
			Dragged.SortKey = GetSortKey(Storage, SourceRow);

			if (Dragged.Entry.Cluster != nullptr)
			{
				bAnyLayerLevelSource = true;
			}
			else
			{
				const RowHandle MemberClusterRow = GetMemberClusterRow(Storage, SourceRow);
				if (MemberClusterRow == InvalidRowHandle)
				{
					bAnyLayerLevelSource = true;
				}
				else if (SourceRows.Contains(MemberClusterRow))
				{
					// Moves with its dragged cluster
					continue;
				}
				else if (SourcesClusterRow != InvalidRowHandle && SourcesClusterRow != MemberClusterRow)
				{
					OutError = LOCTEXT("MixedClusterSources", "Members of different clusters can't be reordered together.");
					return false;
				}
				else
				{
					SourcesClusterRow = MemberClusterRow;
				}
			}

			OutPlan.Dragged.Add(Dragged);
		}

		if (OutPlan.Dragged.IsEmpty())
		{
			return false;
		}

		const bool bWithinCluster = SourcesClusterRow != InvalidRowHandle;
		if (bWithinCluster && bAnyLayerLevelSource)
		{
			OutError = LOCTEXT("MixedScopeSources", "Cluster members can only be reordered together with members of the same cluster.");
			return false;
		}

		// Resolve the group being reordered and the insertion point from the target row
		if (Storage.HasColumns<FIsMegaMeshDefinitionLayerTag>(TargetRow))
		{
			OutPlan.GroupRow = TargetRow;
		}
		else if (OutlinerHierarchy::IsClusterRow(Storage, TargetRow) && TargetRow == SourcesClusterRow)
		{
			// Cluster members dropped on their own cluster's row go to the top of the cluster
			OutPlan.GroupRow = TargetRow;
		}
		else if (OutlinerHierarchy::IsClusterRow(Storage, TargetRow) || Storage.HasColumns<FIsMegaMeshModifierTag>(TargetRow))
		{
			OutPlan.GroupRow = GetParentRow(Storage, TargetRow);
			OutPlan.InsertBelowRow = TargetRow;
		}
		else
		{
			return false;
		}

		if (!Storage.IsRowAvailable(OutPlan.GroupRow))
		{
			return false;
		}

		// Cluster membership only changes through Cluster / Uncluster, never by dragging
		if (bWithinCluster && OutPlan.GroupRow != SourcesClusterRow)
		{
			OutError = LOCTEXT("DragOutOfCluster", "Modifiers can't be dragged out of their cluster. Use Uncluster Modifiers instead.");
			return false;
		}
		if (!bWithinCluster && OutlinerHierarchy::IsClusterRow(Storage, OutPlan.GroupRow))
		{
			// Interpret a drop target after the cluster's last member as a layer-level drop just below the cluster overall.
			const TArray<FSortableRow> ClusterMembers = CollectOrderedChildren(Storage, OutPlan.GroupRow);
			if (!ClusterMembers.IsEmpty() && ClusterMembers.Last().Row == OutPlan.InsertBelowRow)
			{
				OutPlan.InsertBelowRow = OutPlan.GroupRow;
				OutPlan.GroupRow = GetParentRow(Storage, OutPlan.GroupRow);
				if (!Storage.IsRowAvailable(OutPlan.GroupRow))
				{
					return false;
				}
			}
			else
			{
				// Interpret a drop target in the middle of the cluster members as an attempt to move into the cluster
				OutError = LOCTEXT("DropIntoCluster", "Rows can't be dropped into a cluster. Drop onto the cluster's own row to place them just below it.");
				return false;
			}
		}

		// Topmost dragged row keeps the highest sub-priority
		OutPlan.Dragged.Sort();

		const TArray<FSortableRow> Siblings = CollectSiblings(Storage, OutPlan.GroupRow, SourceRows);
		if (Siblings.IsEmpty())
		{
			// No siblings means user attempted to move an entire group, as emptied groups lose their row; in all cases this is either invalid or a no-op.
			return false;
		}

		int32 InsertBelowIndex = INDEX_NONE;
		if (OutPlan.InsertBelowRow != InvalidRowHandle)
		{
			InsertBelowIndex = Siblings.IndexOfByPredicate([&OutPlan](const FSortableRow& Sibling)
			{
				return Sibling.Row == OutPlan.InsertBelowRow;
			});

			// Nothing to insert relative to when the row dropped onto is no longer one of the group's children
			if (InsertBelowIndex == INDEX_NONE)
			{
				return false;
			}
		}

		if (!ComputeInsertBounds(Siblings, InsertBelowIndex, OutPlan.Dragged.Num(), OutPlan.UpperBound, OutPlan.LowerBound))
		{
			OutError = LOCTEXT("PrioritiesTooClose", "Priorities too close. Right-click to Renormalize.");
			return false;
		}

		OutPlan.PriorityLayer = GetGroupPriorityLayer(Storage, OutPlan.GroupRow);
		return true;
	}
} // namespace ReorderDropLocals

FMeshPartitionModifierReorderDropHandler::FMeshPartitionModifierReorderDropHandler(
	TWeakPtr<Editor::DataStorage::ITableViewer> InTableViewer,
	TWeakObjectPtr<UTypedElementSelectionSet> InSelectionSet)
	: UE::Editor::FWidgetDropHandler(MoveTemp(InSelectionSet))
	, TableViewer(MoveTemp(InTableViewer))
{
}

Editor::DataStorage::RowHandle FMeshPartitionModifierReorderDropHandler::GetDropTarget(
	Editor::DataStorage::ICoreProvider& Storage) const
{
	using namespace Editor::DataStorage;

	if (const TSharedPtr<ITableViewer> TableViewerPtr = TableViewer.Pin())
	{
		const RowHandle TableViewerRow = TableViewerPtr->GetWidgetRowHandle();

		if (const FTableViewerDropInfoColumn* DropInfoColumn = Storage.GetColumn<FTableViewerDropInfoColumn>(TableViewerRow))
		{
			if (Storage.IsRowAvailable(DropInfoColumn->DropTarget))
			{
				return DropInfoColumn->DropTarget;
			}
		}
	}

	return Editor::DataStorage::InvalidRowHandle;
}

TOptional<UE::Editor::FWidgetDropHandler::FDropResult> FMeshPartitionModifierReorderDropHandler::Start(
	Editor::DataStorage::ICoreProvider& Storage,
	UDropOperationSystem& DropSystem,
	const FGeometry& Geometry,
	const FDragDropEvent& InputEvent,
	FDragDropOperation& Operation)
{
	if (CurrentOperation)
	{
		Stop(Storage, DropSystem);
	}

	CurrentOperation = &Operation;

	if (!PrepareInput(Storage, DropSystem, Operation))
	{
		Stop(Storage, DropSystem);
		return {};
	}

	(void)UpdateParameters(Storage, Geometry, InputEvent);
	SetRowsFromParameters(Storage, InputRows.GetRows());

	return ResetOperations(Storage, DropSystem);
}

UE::Editor::FWidgetDropHandler::EUpdateParameters FMeshPartitionModifierReorderDropHandler::UpdateParameters(
	Editor::DataStorage::ICoreProvider& Storage,
	const FGeometry& Geometry,
	const FDragDropEvent& InputEvent)
{
	const Editor::DataStorage::RowHandle TargetRow = GetDropTarget(Storage);
	const bool bTargetChanged = LastTargetRow != TargetRow;
	LastTargetRow = TargetRow;

	return bTargetChanged ? EUpdateParameters::ResetOperations : EUpdateParameters::NoChanges;
}

void FMeshPartitionModifierReorderDropHandler::SetRowsFromParameters(
	Editor::DataStorage::ICoreProvider& Storage,
	Editor::DataStorage::FRowHandleArrayView Rows) const
{
	using namespace Editor::DataStorage::Operations;

	for (const Editor::DataStorage::RowHandle Row : Rows)
	{
		Storage.AddColumn(Row, FDropTargetColumn{ .Value = LastTargetRow });
	}

	FWidgetDropHandler::SetRowsFromParameters(Storage, Rows);
}

void FMeshPartitionModifierReorderDropHandler::Stop(
	Editor::DataStorage::ICoreProvider& Storage,
	UDropOperationSystem& DropSystem)
{
	LastTargetRow = Editor::DataStorage::InvalidRowHandle;
	FWidgetDropHandler::Stop(Storage, DropSystem);
}

UE::Editor::FWidgetDropHandler::FDropResult FMeshPartitionModifierReorderDropHandler::ResetOperations(
	Editor::DataStorage::ICoreProvider& Storage,
	UDropOperationSystem& DropSystem)
{
	ReorderDropLocals::FDropPlan Plan;
	FText Error;
	bIsValidDrop = ReorderDropLocals::BuildDropPlan(Storage, InputRows.GetRows(), Plan, Error);
	return { bIsValidDrop, MoveTemp(Error) };
}

int32 FMeshPartitionModifierReorderDropHandler::ExecuteDrop(
	Editor::DataStorage::ICoreProvider& Storage,
	UDropOperationSystem& DropSystem,
	Editor::DataStorage::FRowHandleArrayView Input)
{
	using namespace ReorderDropLocals;

	FDropPlan Plan;
	FText Error;
	if (!BuildDropPlan(Storage, Input, Plan, Error))
	{
		return 0;
	}

	FScopedTransaction Transaction(LOCTEXT("ReorderModifiers", "Reorder Modifiers"));

	const int32 NumDragged = Plan.Dragged.Num();
	const double Step = (Plan.UpperBound - Plan.LowerBound) / static_cast<double>(NumDragged + 1);

	for (int32 DraggedIndex = 0; DraggedIndex < NumDragged; ++DraggedIndex)
	{
		const double NewSubPriority = Plan.UpperBound - Step * static_cast<double>(DraggedIndex + 1);
		WritePriorityEntry(Storage, Plan.Dragged[DraggedIndex].Entry, NewSubPriority, Plan.PriorityLayer);
	}

	return NumDragged;
}

} // namespace UE::MeshPartition

#undef LOCTEXT_NAMESPACE
