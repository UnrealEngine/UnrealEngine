// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "TedsTableViewerModel.h"
#include "Widgets/Views/SListView.h"
#include "Widgets/Views/STableRow.h"

namespace UE::Editor::DataStorage
{
	class ITableViewer;

	class STedsTableViewerRow;
	class SHierarchyViewerRow;

	/**
	 * Wraps a row's generated content (all of its cells) before the row takes it, so a viewer's owner can put its own
	 * widget around a whole row, e.g. a background that follows the row's hover and selection state.
	 * Receives the row's item, the row itself, and the content to wrap. Must return the content or a widget containing it.
	 */
	DECLARE_DELEGATE_RetVal_ThreeParams(TSharedRef<SWidget>, FOnWrapTableViewerRowContent,
		RowHandle /*Item*/, const TSharedRef<ITableRow>& /*Row*/, const TSharedRef<SWidget>& /*Content*/);

	/** Where a hierarchy row puts its expander arrow. */
	enum class EHierarchyViewerExpanderPlacement : uint8
	{
		/** In the primary column's cell, so inside any OnWrapRowContent wrapper. */
		InPrimaryColumn,
		/**
		 * Ahead of the row's content, outside any OnWrapRowContent wrapper, so a custom row background starts after the indent.
		 * The indent narrows the row's whole set of cells, so columns stay aligned across tree levels only when the primary
		 * column is the leftmost column and the only Fill column, and only while that column has room left after the indent.
		 * Other Fill columns, and columns left of the primary one, move with depth; once the primary column is squeezed to
		 * nothing, a deeper row's remaining cells shift right by its extra indent.
		 */
		BeforeRowContent,
	};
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
	
	/**
	 * Called before each cell widget is built, after the viewer has set up the cell's widget row, so a viewer's owner can add columns
	 * to the cells it cares about.
	 */
	DECLARE_DELEGATE_TwoParams(FOnSetupTableViewerCellWidgetRow, ICoreProvider& /*Storage*/, RowHandle /*CellWidgetRow*/);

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
			, _Style(nullptr)
			, _ExpanderPlacement(EHierarchyViewerExpanderPlacement::InPrimaryColumn)
			, _ExpanderIndentAmount(12.0f)
			, _ExpanderPadding(FMargin(6.0f, 0.0f, 0.0f, 0.0f))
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

		/** Style for the row. Unset uses "SceneOutliner.TableViewRow". */
		SLATE_STYLE_ARGUMENT( FTableRowStyle, Style )

		/** Optional wrapper around the row's generated content. See FOnWrapTableViewerRowContent. */
		SLATE_EVENT( FOnWrapTableViewerRowContent, OnWrapRowContent )

		/** Hierarchy rows only: where the expander arrow goes */
		SLATE_ARGUMENT( EHierarchyViewerExpanderPlacement, ExpanderPlacement )

		/** Hierarchy rows only: indent per tree level, in slate units */
		SLATE_ARGUMENT( float, ExpanderIndentAmount )

		/** Hierarchy rows only: padding around the expander arrow */
		SLATE_ARGUMENT( FMargin, ExpanderPadding )

		/** Hierarchy rows only: foreground for the expander arrow. Unset inherits the row's foreground. */
		SLATE_ATTRIBUTE( FSlateColor, ExpanderForegroundColor )

		/** Called before each cell is built. */
		SLATE_EVENT( FOnSetupTableViewerCellWidgetRow, OnSetupCellWidgetRow )

		SLATE_END_ARGS()
		
		/** Construct function for this widget */
		TEDSTABLEVIEWER_API void Construct( const FArguments& InArgs, TSharedRef<STableViewBase> OwnerTableView, TSharedRef<FTedsTableViewerModel> InTableViewerModel, TWeakPtr<const ITableViewer> InTableViewer);

		/** Overridden from SMultiColumnTableRow. Generates a widget for this column of the tree row. */
		TEDSTABLEVIEWER_API virtual TSharedRef<SWidget> GenerateWidgetForColumn( const FName& ColumnName ) override;

		/** Overridden from SWidget. Forces the row (and everything painted beneath it) to render disabled when read-only */
		TEDSTABLEVIEWER_API virtual int32 OnPaint( const FPaintArgs& Args, const FGeometry& AllottedGeometry, const FSlateRect& MyCullingRect,
			FSlateWindowElementList& OutDrawElements, int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled ) const override;

		/** Whether this row can be selected: false while its UI row has FTedsTableViewerUnselectableRowTag */
		TEDSTABLEVIEWER_API bool IsSelectable() const;

	protected:

		/**
		 * Overridden from SMultiColumnTableRow. Applies OnWrapRowContent to the row's content, puts MakeLeadingRowContent ahead of it,
		 * then wraps the result in any TableViewer.Row decorators matching the row's UI row.
		 */
		TEDSTABLEVIEWER_API virtual void ConstructChildren(ETableViewMode::Type InOwnerTableMode, const TAttribute<FMargin>& InPadding,
			const TSharedRef<SWidget>& InContent) override;

		/** Widget placed ahead of the row's content, outside any OnWrapRowContent wrapper. None by default. */
		TEDSTABLEVIEWER_API virtual TSharedPtr<SWidget> MakeLeadingRowContent();

		/** Overridden from STableRow. None while the row is unselectable. */
		TEDSTABLEVIEWER_API virtual ESelectionMode::Type GetSelectionMode() const override;

		/**
		 * Overridden from STableRow. An unselectable row handles its own left and right clicks, so they don't reach the list as clicks on empty
		 * space, which would clear the selection. The expander arrow handles its own clicks first, so the row still expands and collapses.
		 */
		TEDSTABLEVIEWER_API virtual FReply OnMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
		TEDSTABLEVIEWER_API virtual FReply OnMouseButtonUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;

		/** Add some common columns to the widget row for each cell widget created, then call OnSetupCellWidgetRow */
		TEDSTABLEVIEWER_API void SetupWidgetColumns(ICoreProvider& InStorage, const RowHandle& InUIRowHandle);

		/** Get the current ItemHeight as an OptionalSize for the Box HeightOverride. */
		TEDSTABLEVIEWER_API FOptionalSize GetCurrentItemHeight() const;

		/** Whether a cell's content is enabled: false when read-only gating disabled it, or while the row is unselectable */
		TEDSTABLEVIEWER_API bool IsCellEnabled(bool bReadOnlyCellEnabled) const;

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
		FOnWrapTableViewerRowContent OnWrapRowContent;
		EHierarchyViewerExpanderPlacement ExpanderPlacement = EHierarchyViewerExpanderPlacement::InPrimaryColumn;
		float ExpanderIndentAmount = 12.0f;
		FMargin ExpanderPadding = FMargin(6.0f, 0.0f, 0.0f, 0.0f);
		TAttribute<FSlateColor> ExpanderForegroundColor;
		FOnSetupTableViewerCellWidgetRow OnSetupCellWidgetRow;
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

	protected:
		virtual TSharedPtr<SWidget> MakeLeadingRowContent() override;

	private:
		TSharedRef<SWidget> MakeExpander();
	};
} // namespace UE::Editor::DataStorage
