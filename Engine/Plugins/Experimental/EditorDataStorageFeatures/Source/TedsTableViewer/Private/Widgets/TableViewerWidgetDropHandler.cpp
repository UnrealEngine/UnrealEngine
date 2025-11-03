// Copyright Epic Games, Inc. All Rights Reserved.

#include "TableViewerWidgetDropHandler.h"

#include "ITedsTableViewer.h"
#include "TedsDropOperationsColumns.h"
#include "TedsTableViewerWidgetColumns.h"

namespace UE::Editor::DataStorage::Widgets
{
	FTableViewerWidgetDropHandler::FTableViewerWidgetDropHandler(TWeakPtr<ITableViewer> InTableViewer)
		: FWidgetDropHandler(nullptr) // The table viewer does not operate on selection sets
		, TableViewer(MoveTemp(InTableViewer))
	{
	}

	FWidgetDropHandler::EUpdateInput FTableViewerWidgetDropHandler::UpdateInput(ICoreProvider& Storage, const FGeometry& Geometry,
		const FDragDropEvent& InputEvent)
	{
		RowHandle TargetRow = GetDropTarget(Storage);

		bool bTargetRowChanged = LastTargetRow != TargetRow;

		if (bTargetRowChanged)
		{
			for (FDropEntry& Entry : DropEntries)
			{
				Storage.AddColumn(Entry.InputRow, DragAndDrop::FTargetColumn{ .Value = TargetRow });
			}
			LastTargetRow = TargetRow;
			return EUpdateInput::ResetOperations;
		}
		return EUpdateInput::NoChanges;
	}

	RowHandle FTableViewerWidgetDropHandler::GetDropTarget(ICoreProvider& Storage) const
	{
		if (TSharedPtr<ITableViewer> TableViewerPtr = TableViewer.Pin())
		{
			RowHandle TableViewerRow = TableViewerPtr->GetWidgetRowHandle();

			// If we are dragging onto a specific row, that's the target
			if (FTableViewerDropInfoColumn* DropInfoColumn = Storage.GetColumn<FTableViewerDropInfoColumn>(TableViewerRow))
			{
				if (Storage.IsRowAvailable(DropInfoColumn->DropTarget))
				{
					return DropInfoColumn->DropTarget;
				}
			}
			// Otherwise if we have a valid "root" row, that is our drop target
			if (FHierarchyViewerRootColumn* RootColumn = Storage.GetColumn<FHierarchyViewerRootColumn>(TableViewerRow))
			{
				return RootColumn->Root;
			}
		}

		return InvalidRowHandle;
	}

	void FTableViewerWidgetDropHandler::Stop(ICoreProvider& Storage)
	{
		LastTargetRow = InvalidRowHandle;
		
		if (TSharedPtr<ITableViewer> TableViewerPtr = TableViewer.Pin())
		{
			Storage.RemoveColumn<FTableViewerDropInfoColumn>(TableViewerPtr->GetWidgetRowHandle());
		}

		FWidgetDropHandler::Stop(Storage);
	}
}
