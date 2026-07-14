// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DataStorage/Handles.h"
#include "DragAndDrop/Widgets/WidgetDropHandler.h"

namespace UE::Editor::DataStorage
{
	class ITableViewer;
}

namespace UE::MeshPartition
{

/**
 * Drop handler that reorders modifier components within or across priority layers by dragging
 * rows in the Mesh Partition Outliner. Modifiers are ordered DESCENDING by sub-priority: 
 * topmost row = highest value, bottommost row = lowest value.
 */
class FMeshPartitionModifierReorderDropHandler final : public UE::Editor::FWidgetDropHandler
{
public:
	FMeshPartitionModifierReorderDropHandler(
		TWeakPtr<Editor::DataStorage::ITableViewer> InTableViewer,
		TWeakObjectPtr<UTypedElementSelectionSet> InSelectionSet);

protected:
	virtual TOptional<FDropResult> Start(
		Editor::DataStorage::ICoreProvider& Storage,
		UDropOperationSystem& DropSystem,
		const FGeometry& Geometry,
		const FDragDropEvent& InputEvent,
		FDragDropOperation& Operation) override;

	virtual FDropResult ResetOperations(
		Editor::DataStorage::ICoreProvider& Storage,
		UDropOperationSystem& DropSystem) override;

	virtual EUpdateParameters UpdateParameters(
		Editor::DataStorage::ICoreProvider& Storage,
		const FGeometry& Geometry,
		const FDragDropEvent& InputEvent) override;

	virtual void SetRowsFromParameters(
		Editor::DataStorage::ICoreProvider& Storage,
		Editor::DataStorage::FRowHandleArrayView Rows) const override;

	virtual void Stop(
		Editor::DataStorage::ICoreProvider& Storage,
		UDropOperationSystem& DropSystem) override;

	virtual int32 ExecuteDrop(
		Editor::DataStorage::ICoreProvider& Storage,
		UDropOperationSystem& DropSystem,
		Editor::DataStorage::FRowHandleArrayView Input) override;

	virtual bool ExecuteDropSingle(
		Editor::DataStorage::ICoreProvider& Storage,
		UDropOperationSystem& DropSystem,
		Editor::DataStorage::RowHandle InputRow) override;

private:
	Editor::DataStorage::RowHandle GetDropTarget(Editor::DataStorage::ICoreProvider& Storage) const;

	/** Check whether there is enough priority gap at the target insertion point for NumDragged items. */
	bool CanInsertAtTarget(
		Editor::DataStorage::ICoreProvider& Storage,
		Editor::DataStorage::RowHandle TargetRow,
		int32 NumDragged,
		const TSet<Editor::DataStorage::RowHandle>& DraggedSourceRows) const;

	TWeakPtr<Editor::DataStorage::ITableViewer> TableViewer;
	Editor::DataStorage::RowHandle LastTargetRow = Editor::DataStorage::InvalidRowHandle;
};

} // namespace UE::MeshPartition
