// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Widgets/WidgetDropHandler.h"

namespace UE::Editor::DataStorage
{
	class ITableViewer;
}

namespace UE::Editor::DataStorage::Widgets
{
	class FTableViewerWidgetDropHandler : public FWidgetDropHandler
	{
	public:

		FTableViewerWidgetDropHandler(TWeakPtr<ITableViewer> InTableViewer);
		virtual ~FTableViewerWidgetDropHandler() override = default;

	protected:
		virtual EUpdateInput UpdateInput(ICoreProvider& Storage, const FGeometry& Geometry, const FDragDropEvent& InputEvent) override;
		RowHandle GetDropTarget(ICoreProvider& Storage) const;
		virtual void Stop(ICoreProvider& Storage) override;
	private:
		TWeakPtr<ITableViewer> TableViewer;
		RowHandle LastTargetRow = InvalidRowHandle;
	};
}
