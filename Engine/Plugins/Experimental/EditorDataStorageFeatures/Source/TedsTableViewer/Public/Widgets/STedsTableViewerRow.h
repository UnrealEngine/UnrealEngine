// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "TedsTableViewerModel.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/Views/STableRow.h"

namespace UE::Editor::DataStorage
{
	class ITableViewer;

	class STedsTableViewerRow;
	class SHierarchyViewerRow;
}

template <>
struct TWidgetTypeTraits<UE::Editor::DataStorage::STedsTableViewerRow>
{
	static constexpr bool SupportsInvalidation() { return true; }
};

template <>
struct TWidgetTypeTraits<UE::Editor::DataStorage::SHierarchyViewerRow>
{
	static constexpr bool SupportsInvalidation() { return true; }
};

namespace UE::Editor::DataStorage
{
	class STedsTableViewer;
	
	/** Widget that represents a row in the table viewer. Generates widgets for each column on demand. */
	class STedsTableViewerRow
		: public SMultiColumnTableRow< TableViewerItemPtr >
	{

	public:

		SLATE_BEGIN_ARGS( STedsTableViewerRow )
			: _WidgetRowHandle(InvalidRowHandle)
			, _TableViewerWidgetRowHandle(InvalidRowHandle)
			, _Padding(FMargin(0.f, 4.f))
			, _ItemHeight()
			, _ShowWires(false)
			, _ShowDropIndicator(false)
			, _GenerateToolTip(false)
			, _IsReadOnly(false)
		{}

		/** The list item for this row */
		SLATE_ARGUMENT( TableViewerItemPtr, Item )

		/** Widget row representing this table viewer row in the UI */
		SLATE_ARGUMENT( RowHandle, WidgetRowHandle )

		/** Widget row representing the whole table viewer widget */
		SLATE_ARGUMENT( RowHandle, TableViewerWidgetRowHandle )

		/** The amount of padding to use */
		SLATE_ATTRIBUTE( FMargin, Padding )
			
		/** The height of the list item */
		SLATE_ATTRIBUTE( float, ItemHeight )

		/** Whether to draw when showing hierarchies */
		SLATE_ARGUMENT( bool, ShowWires )

		/** When true, shows STableRow's built-in drop indicator during drag-and-drop */
		SLATE_ARGUMENT( bool, ShowDropIndicator )

		/** When true, each row builds an SRowToolTip bound to its data Item and tags every cell widget row with FTedsTableViewerHasTooltipTag.
			Slate resolves tooltips per hover: a cell's own SetToolTip wins when hovering that cell, the row tooltip shows when hovering uncovered row space. 
			Cell widget factories can opt out of installing their own tooltip by checking FTedsTableViewerHasTooltipTag on their widget row. */
		SLATE_ARGUMENT( bool, GenerateToolTip )

		/** When true, renders the row as disabled and blocks interaction with cell content (unless the column opts out via IsReadOnlyExemptName) */
		SLATE_ARGUMENT( bool, IsReadOnly )

		SLATE_END_ARGS()
		
		/** Construct function for this widget */
		TEDSTABLEVIEWER_API void Construct( const FArguments& InArgs, TSharedRef<STableViewBase> OwnerTableView, TSharedRef<FTedsTableViewerModel> InTableViewerModel, TWeakPtr<const ITableViewer> InTableViewer);

		/** Overridden from SMultiColumnTableRow. Generates a widget for this column of the tree row. */
		TEDSTABLEVIEWER_API virtual TSharedRef<SWidget> GenerateWidgetForColumn( const FName& ColumnName ) override;

		/** Overridden from SWidget. Forces the row (and everything painted beneath it) to render disabled when read-only */
		TEDSTABLEVIEWER_API virtual int32 OnPaint( const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
			FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled ) const override;

	protected:

		/** Add some common columns to the widget row for each cell widget created */
		TEDSTABLEVIEWER_API void SetupWidgetColumns(ICoreProvider& InStorage, const RowHandle& InUIRowHandle);

		/** Get the current ItemHeight as an OptionalSize for the Box HeightOverride. */
		TEDSTABLEVIEWER_API FOptionalSize GetCurrentItemHeight() const;

	private:
		/** Drag & Drop handlers */
		void HandleOnDragEnter(const FDragDropEvent& DragDropEvent);
		void HandleOnDragLeave(const FDragDropEvent& DragDropEvent);
		FReply HandleOnDragDetected(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent);
		FReply HandleOnDrop(const FDragDropEvent& DragDropEvent);

	protected:
		TAttribute<float> ItemHeight;
		RowHandle WidgetRowHandle = InvalidRowHandle;
		RowHandle TableViewerWidgetRowHandle = InvalidRowHandle;
		TSharedPtr<FTedsTableViewerModel> TableViewerModel;
		TWeakPtr<const ITableViewer> WeakTableViewer;
		TableViewerItemPtr Item;
		bool bShowWires = false;
		bool bShowDropIndicator = false;
		bool bHasRowToolTip = false;
		bool bIsReadOnly = false;
	};

	/** Widget that represents a row in the hierarchy viewers. Generates widgets for each column and adds an expander arrow to the very first column. */
	class SHierarchyViewerRow : public STedsTableViewerRow
	{
	public:
		virtual TSharedRef<SWidget> GenerateWidgetForColumn( const FName& ColumnName ) override;
	};
} // namespace UE::Editor::DataStorage
