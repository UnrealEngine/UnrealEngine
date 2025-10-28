// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "TedsTableViewerModel.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/Views/STableRow.h"

namespace UE::Editor::DataStorage
{
	class ITableViewer;
}

namespace UE::Editor::DataStorage
{
	class STedsTableViewer;
	
	/** Widget that represents a row in the table viewer.  Generates widgets for each column on demand. */
	class STedsTableViewerRow
		: public SMultiColumnTableRow< TableViewerItemPtr >
	{

	public:

		SLATE_BEGIN_ARGS( STedsTableViewerRow )
			: _ParentWidgetRowHandle(InvalidRowHandle)
			, _Padding(FMargin(0.f, 4.f))
			, _ItemHeight()
		{}

		/** The list item for this row */
		SLATE_ARGUMENT( TableViewerItemPtr, Item )

		SLATE_ARGUMENT( RowHandle, ParentWidgetRowHandle )

		SLATE_ATTRIBUTE( FMargin, Padding )
			
		/** The height of the list item */
		SLATE_ATTRIBUTE( float, ItemHeight )

		SLATE_END_ARGS()
		
		/** Construct function for this widget */
		void Construct( const FArguments& InArgs, TSharedRef<STableViewBase> OwnerTableView, TSharedRef<FTedsTableViewerModel> InTableViewerModel, TWeakPtr<const ITableViewer> InTableViewer);

		/** Overridden from SMultiColumnTableRow.  Generates a widget for this column of the tree row. */
		virtual TSharedRef<SWidget> GenerateWidgetForColumn( const FName& ColumnName ) override;

	protected:

		/** Add some common columns to the widget row for each cell widget created */
		virtual void SetupWidgetColumns(ICoreProvider& InStorage, const RowHandle& InUIRowHandle);

	private:
		/** Get the current ItemHeight as an OptionalSize for the Box HeightOverride */
		FOptionalSize GetCurrentItemHeight() const;

		/** Drag & Drop handlers */
		void HandleOnDragEnter(const FDragDropEvent& DragDropEvent);
		void HandleOnDragLeave(const FDragDropEvent& DragDropEvent);
		FReply HandleOnDragDetected(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent);
		FReply HandleOnAcceptDrop(const FDragDropEvent& DragDropEvent, EItemDropZone DropZone, TableViewerItemPtr Item);


	protected:
		TAttribute<float> ItemHeight;
		RowHandle ParentWidgetRowHandle = InvalidRowHandle;
		TSharedPtr<FTedsTableViewerModel> TableViewerModel;
		TWeakPtr<const ITableViewer> WeakTableViewer;
		TableViewerItemPtr Item;

		FDragDropOperation* ValidDropOperation = nullptr; // Not for use, just to denote if a valid drop operation is hovering.
	};

	/** Widget that represents a row in the hierarchy viewers.  Generates widgets for each column and adds an expander arrow to the very first column. */
	class SHierarchyViewerRow : public STedsTableViewerRow
	{
	public:
		virtual TSharedRef<SWidget> GenerateWidgetForColumn( const FName& ColumnName ) override;

	protected:
		virtual void SetupWidgetColumns(ICoreProvider& InStorage, const RowHandle& InUIRowHandle) override;
	};
} // namespace UE::Editor::DataStorage
