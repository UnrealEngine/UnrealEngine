// Copyright Epic Games, Inc. All Rights Reserved.

#include "MeshPartitionModifierReorderDropHandler.h"

#include "Columns/LayerOutlinerColumns.h"
#include "DragAndDrop/DropOperationInput.h"
#include "DragAndDrop/DropOperationSystem.h"
#include "Elements/Columns/TypedElementCompatibilityColumns.h"
#include "Elements/Columns/TypedElementMiscColumns.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"
#include "ITedsTableViewer.h"
#include "MeshPartitionModifierComponent.h"
#include "ScopedTransaction.h"
#include "TedsOperationInput.h"
#include "TedsTableViewerWidgetColumns.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Widgets/Notifications/SNotificationList.h"

#define LOCTEXT_NAMESPACE "MeshPartitionModifierReorderDropHandler"

namespace UE::MeshPartition
{

/** Minimum priority gap required per inserted item during reorder. */
static constexpr double MinGapPerItem = 1e-6;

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

bool FMeshPartitionModifierReorderDropHandler::CanInsertAtTarget(
	Editor::DataStorage::ICoreProvider& Storage,
	Editor::DataStorage::RowHandle TargetRow,
	int32 NumDragged,
	const TSet<Editor::DataStorage::RowHandle>& DraggedSourceRows) const
{
	using namespace Editor::DataStorage;

	const bool bTargetIsLayer = Storage.HasColumns<FIsMegaMeshDefinitionLayerTag>(TargetRow);

	// Dropping on a layer header always succeeds (fabricates space above the top sibling).
	if (bTargetIsLayer)
	{
		return true;
	}

	// Find the target's parent layer.
	const FMegaMeshRowParentColumn* TargetParentColumn = Storage.GetColumn<FMegaMeshRowParentColumn>(TargetRow);
	if (!TargetParentColumn)
	{
		return false;
	}

	const RowHandle TargetLayerRow = TargetParentColumn->Parent;
	if (TargetLayerRow == InvalidRowHandle)
	{
		return false;
	}

	const FMegaMeshRowParentColumn* LayerParentColumn = Storage.GetColumn<FMegaMeshRowParentColumn>(TargetLayerRow);
	if (!LayerParentColumn)
	{
		return false;
	}

	// Build sorted sibling list, excluding dragged rows.
	struct FSiblingEntry
	{
		double Priority;
		uint32 SortKey;
		RowHandle Row;
	};
	TArray<FSiblingEntry> SiblingsByPriority;
	SiblingsByPriority.Reserve(LayerParentColumn->ChildrenSet.Num());

	for (const TPair<RowHandle, int32>& Child : LayerParentColumn->ChildrenSet)
	{
		const RowHandle SiblingRow = Child.Key;
		if (DraggedSourceRows.Contains(SiblingRow))
		{
			continue;
		}

		const FTypedElementUObjectColumn* SiblingObjectColumn = Storage.GetColumn<FTypedElementUObjectColumn>(SiblingRow);
		if (!SiblingObjectColumn)
		{
			continue;
		}

		const UModifierComponent* Sibling = Cast<UModifierComponent>(SiblingObjectColumn->Object);
		if (!Sibling)
		{
			continue;
		}

		uint32 SortKey = 0;
		if (const FMegaMeshModifierSortColumn* SortColumn = Storage.GetColumn<FMegaMeshModifierSortColumn>(SiblingRow))
		{
			SortKey = SortColumn->SortKey;
		}

		SiblingsByPriority.Add({ Sibling->GetPriority(), SortKey, SiblingRow });
	}

	// Table rows are sorted in descending priority order
	SiblingsByPriority.Sort([](const FSiblingEntry& A, const FSiblingEntry& B)
	{
		if (A.Priority != B.Priority)
		{
			return A.Priority > B.Priority;
		}
		return A.SortKey > B.SortKey;
	});

	if (SiblingsByPriority.IsEmpty())
	{
		return true;
	}

	const int32 TargetIndex = SiblingsByPriority.IndexOfByPredicate([TargetRow](const FSiblingEntry& Entry)
	{
		return Entry.Row == TargetRow;
	});

	// Inserting below the bottom-most sibling always succeeds (fabricates space below).
	if (TargetIndex == INDEX_NONE || TargetIndex == SiblingsByPriority.Num() - 1)
	{
		return true;
	}

	// Inserting between TargetIndex and TargetIndex+1: check gap.
	const double Gap = SiblingsByPriority[TargetIndex].Priority - SiblingsByPriority[TargetIndex + 1].Priority;
	return Gap / static_cast<double>(NumDragged + 1) >= MinGapPerItem;
}

UE::Editor::FWidgetDropHandler::FDropResult FMeshPartitionModifierReorderDropHandler::ResetOperations(
	Editor::DataStorage::ICoreProvider& Storage,
	UDropOperationSystem& DropSystem)
{
	using namespace Editor::DataStorage;
	using namespace Editor::DataStorage::Operations;

	for (const RowHandle InputRow : InputRows.GetRows())
	{
		const RowHandle SourceRow = Utilities::GetSourceRow(Storage, InputRow);
		if (SourceRow == InvalidRowHandle || !Storage.HasColumns<FIsMegaMeshModifierTag>(SourceRow))
		{
			bIsValidDrop = false;
			return { false };
		}

		const RowHandle TargetRow = Utilities::GetDropTargetRow(Storage, InputRow);
		if (TargetRow == InvalidRowHandle || TargetRow == SourceRow)
		{
			bIsValidDrop = false;
			return { false };
		}

		const bool bTargetIsModifier = Storage.HasColumns<FIsMegaMeshModifierTag>(TargetRow);
		const bool bTargetIsLayer = Storage.HasColumns<FIsMegaMeshDefinitionLayerTag>(TargetRow);
		if (!bTargetIsModifier && !bTargetIsLayer)
		{
			bIsValidDrop = false;
			return { false };
		}
	}

	// Check whether there is enough priority gap at the insertion point.
	TSet<RowHandle> DraggedSourceRows;
	DraggedSourceRows.Reserve(InputRows.GetRows().Num());
	for (const RowHandle InputRow : InputRows.GetRows())
	{
		DraggedSourceRows.Add(Utilities::GetSourceRow(Storage, InputRow));
	}

	const RowHandle TargetRow = Utilities::GetDropTargetRow(Storage, InputRows.GetRows()[0]);
	if (!CanInsertAtTarget(Storage, TargetRow, InputRows.GetRows().Num(), DraggedSourceRows))
	{
		bIsValidDrop = false;
		return { false, LOCTEXT("PrioritiesTooClose", "Priorities too close. Right-click to Renormalize.") };
	}

	bIsValidDrop = true;
	return { true };
}

int32 FMeshPartitionModifierReorderDropHandler::ExecuteDrop(
	Editor::DataStorage::ICoreProvider& Storage,
	UDropOperationSystem& DropSystem,
	Editor::DataStorage::FRowHandleArrayView Input)
{
	using namespace Editor::DataStorage;
	using namespace Editor::DataStorage::Operations;

	// Resolve all dragged modifiers upfront so we can compute priorities for the batch.
	struct FDraggedModifier
	{
		UModifierComponent* Modifier;
		RowHandle SourceRow;
		double OriginalPriority;
		uint32 SortKey;
	};
	TArray<FDraggedModifier> DraggedModifiers;
	DraggedModifiers.Reserve(Input.Num());

	for (const RowHandle InputRow : Input)
	{
		const RowHandle SourceRow = Utilities::GetSourceRow(Storage, InputRow);
		if (SourceRow == InvalidRowHandle)
		{
			continue;
		}

		const FTypedElementUObjectColumn* SourceObjectColumn = Storage.GetColumn<FTypedElementUObjectColumn>(SourceRow);
		if (!SourceObjectColumn)
		{
			continue;
		}

		UModifierComponent* Modifier = Cast<UModifierComponent>(SourceObjectColumn->Object);
		if (!Modifier)
		{
			continue;
		}

		uint32 SortKey = 0;
		if (const FMegaMeshModifierSortColumn* SortColumn = Storage.GetColumn<FMegaMeshModifierSortColumn>(SourceRow))
		{
			SortKey = SortColumn->SortKey;
		}

		DraggedModifiers.Add({ Modifier, SourceRow, Modifier->GetPriority(), SortKey });
	}

	if (DraggedModifiers.IsEmpty())
	{
		return 0;
	}

	// Sort dragged modifiers by their original priority descending (highest = topmost visual row)
	// to preserve relative visual order when assigning new priorities.
	DraggedModifiers.Sort([](const FDraggedModifier& A, const FDraggedModifier& B)
	{
		if (A.OriginalPriority != B.OriginalPriority)
		{
			return A.OriginalPriority > B.OriginalPriority;
		}
		return A.SortKey > B.SortKey;
	});

	// Use the first input row to determine the shared drop target (all share the same LastTargetRow).
	const RowHandle TargetRow = Utilities::GetDropTargetRow(Storage, Input[0]);
	if (TargetRow == InvalidRowHandle)
	{
		return 0;
	}

	const bool bTargetIsLayer = Storage.HasColumns<FIsMegaMeshDefinitionLayerTag>(TargetRow);

	RowHandle TargetLayerRow = InvalidRowHandle;
	if (bTargetIsLayer)
	{
		TargetLayerRow = TargetRow;
	}
	else
	{
		const FMegaMeshRowParentColumn* TargetParentColumn = Storage.GetColumn<FMegaMeshRowParentColumn>(TargetRow);
		if (TargetParentColumn)
		{
			TargetLayerRow = TargetParentColumn->Parent;
		}
	}

	if (TargetLayerRow == InvalidRowHandle)
	{
		return 0;
	}

	const FMegaMeshLayerNameColumn* LayerNameColumn = Storage.GetColumn<FMegaMeshLayerNameColumn>(TargetLayerRow);
	if (!LayerNameColumn)
	{
		return 0;
	}

	const FName NewLayerName = LayerNameColumn->Name;

	const FMegaMeshRowParentColumn* LayerParentColumn = Storage.GetColumn<FMegaMeshRowParentColumn>(TargetLayerRow);
	if (!LayerParentColumn)
	{
		return 0;
	}

	// Build a set of all dragged source rows for fast exclusion from the sibling list.
	TSet<RowHandle> DraggedSourceRows;
	DraggedSourceRows.Reserve(DraggedModifiers.Num());
	for (const FDraggedModifier& Dragged : DraggedModifiers)
	{
		DraggedSourceRows.Add(Dragged.SourceRow);
	}

	// Collect siblings in the target layer, excluding all dragged modifiers.
	// Sort by visual order: descending priority first, SortKey as tiebreaker.
	// SortKey determines visual position when priorities are equal (higher SortKey = higher in table).
	struct FSiblingEntry
	{
		double Priority;
		uint32 SortKey;
		RowHandle Row;
	};
	TArray<FSiblingEntry> SiblingsByPriority;
	SiblingsByPriority.Reserve(LayerParentColumn->ChildrenSet.Num());

	for (const TPair<RowHandle, int32>& Child : LayerParentColumn->ChildrenSet)
	{
		const RowHandle SiblingRow = Child.Key;
		if (DraggedSourceRows.Contains(SiblingRow))
		{
			continue;
		}

		const FTypedElementUObjectColumn* SiblingObjectColumn = Storage.GetColumn<FTypedElementUObjectColumn>(SiblingRow);
		if (!SiblingObjectColumn)
		{
			continue;
		}

		const UModifierComponent* Sibling = Cast<UModifierComponent>(SiblingObjectColumn->Object);
		if (!Sibling)
		{
			continue;
		}

		uint32 SortKey = 0;
		if (const FMegaMeshModifierSortColumn* SortColumn = Storage.GetColumn<FMegaMeshModifierSortColumn>(SiblingRow))
		{
			SortKey = SortColumn->SortKey;
		}

		SiblingsByPriority.Add({ Sibling->GetPriority(), SortKey, SiblingRow });
	}

	SiblingsByPriority.Sort([](const FSiblingEntry& A, const FSiblingEntry& B)
	{
		if (A.Priority != B.Priority)
		{
			return A.Priority > B.Priority;
		}
		return A.SortKey > B.SortKey;
	});

	// Compute the priority range for inserting N dragged modifiers.
	// We need N evenly spaced values in an open interval (LowerBound, UpperBound).
	const int32 NumDragged = DraggedModifiers.Num();
	double UpperBound = 0.0;
	double LowerBound = 0.0;

	if (SiblingsByPriority.IsEmpty())
	{
		// Empty layer: space from (NumDragged, 0) so the first modifier gets the highest value.
		UpperBound = static_cast<double>(NumDragged);
		LowerBound = 0.0;
	}
	else if (bTargetIsLayer)
	{
		// Dropping on layer header: insert above the current top modifier.
		UpperBound = SiblingsByPriority[0].Priority + static_cast<double>(NumDragged + 1);
		LowerBound = SiblingsByPriority[0].Priority;
	}
	else
	{
		const int32 TargetIndex = SiblingsByPriority.IndexOfByPredicate([TargetRow](const FSiblingEntry& Entry)
		{
			return Entry.Row == TargetRow;
		});

		if (TargetIndex == INDEX_NONE || TargetIndex == SiblingsByPriority.Num() - 1)
		{
			// Insert below the bottom-most sibling.
			UpperBound = SiblingsByPriority.Last().Priority;
			LowerBound = SiblingsByPriority.Last().Priority - static_cast<double>(NumDragged + 1);
		}
		else
		{
			// Insert between TargetIndex and TargetIndex+1.
			UpperBound = SiblingsByPriority[TargetIndex].Priority;
			LowerBound = SiblingsByPriority[TargetIndex + 1].Priority;

			// Check if there is enough room for N distinct values.
			const double Gap = UpperBound - LowerBound;
			if (Gap / static_cast<double>(NumDragged + 1) < MinGapPerItem)
			{
				// This should not normally be reached since ResetOperations rejects this
				// case during the drag, but guard against it as a safety net.
				return 0;
			}
		}
	}

	// Assign evenly spaced priorities within (LowerBound, UpperBound).
	// DraggedModifiers[0] has the highest original priority and should get the highest new priority.
	FScopedTransaction Transaction(LOCTEXT("ReorderModifier", "Reorder Modifier"));

	const double Step = (UpperBound - LowerBound) / static_cast<double>(NumDragged + 1);
	int32 Result = 0;

	for (int32 DraggedIndex = 0; DraggedIndex < NumDragged; ++DraggedIndex)
	{
		FDraggedModifier& Dragged = DraggedModifiers[DraggedIndex];
		const double NewPriority = UpperBound - Step * static_cast<double>(DraggedIndex + 1);

		Dragged.Modifier->Modify();

		if (Dragged.Modifier->GetPriorityLayer() != NewLayerName)
		{
			Dragged.Modifier->SetPriorityLayer(NewLayerName);
		}
		Dragged.Modifier->SetPriority(NewPriority);

		Storage.AddColumns<FTypedElementSyncFromWorldTag>(Dragged.SourceRow);
		Dragged.Modifier->OnChanged(Dragged.Modifier->ComputeBounds(), EChangeType::StateChange);
		++Result;
	}

	return Result;
}

bool FMeshPartitionModifierReorderDropHandler::ExecuteDropSingle(
	Editor::DataStorage::ICoreProvider& Storage,
	UDropOperationSystem& DropSystem,
	Editor::DataStorage::RowHandle InputRow)
{
	// Multi-row logic is handled entirely in ExecuteDrop. This override exists
	// only to satisfy the virtual interface; it should not be called directly.
	return false;
}

} // namespace UE::MeshPartition

#undef LOCTEXT_NAMESPACE
