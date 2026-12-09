// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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
 * Drop handler that reorders modifier components/clusters within or across priority layers by dragging
 * rows in the Mesh Partition Outliner. Modifiers are ordered DESCENDING by sub-priority: 
 * topmost row = highest value, bottommost row = lowest value.
 * Clustered modifiers can only be reordered within their cluster.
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

private:
	Editor::DataStorage::RowHandle GetDropTarget(Editor::DataStorage::ICoreProvider& Storage) const;

	TWeakPtr<Editor::DataStorage::ITableViewer> TableViewer;
	Editor::DataStorage::RowHandle LastTargetRow = Editor::DataStorage::InvalidRowHandle;
};

} // namespace UE::MeshPartition
