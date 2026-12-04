// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "ContentSources/Columns/ContentSourcesColumns.h"
#include "ContentSources/IContentSource.h"
#include "DataStorage/Handles.h"
#include "DataStorage/Queries/Description.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "Framework/Views/ITypedTableView.h"
#include "Input/Reply.h"
#include "Internationalization/Text.h"
#include "Layout/Visibility.h"
#include "Misc/Optional.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"
#include "UObject/WeakObjectPtr.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/Navigation/SBreadcrumbTrail.h"
#include "Widgets/SCompoundWidget.h"

class FNavigableContentViewSpec;
class SWidget;
class UScriptStruct;

namespace UE::Editor::DataStorage
{
	class FColumnSearcherInterface;
	class FColumnSorterInterface;
	class ICoreProvider;
	class ITableViewer;
	class SHierarchyViewer;

	namespace QueryStack
	{
		class FRowSortNode;
		class IRowNode;
	}
}

class SNavigableContentView;

template <>
struct TWidgetTypeTraits<SNavigableContentView>
{
	static constexpr bool SupportsInvalidation() { return true; }
};

/**
 * Widget to show the rows of a content source in a table viewer. When the content source has a hierarchy, it also builds
 * a navigation tree on the left, and the table viewer shows the child rows of the current row.
 */
class SNavigableContentView : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNavigableContentView)
		: _TableViewMode(ETableViewMode::Type::List)
		, _CellWidgetPurpose(UE::Editor::DataStorage::IUiProvider::FPurposeInfo("General", "Cell", NAME_None).GeneratePurposeID())
		, _TileWidgetPurpose(UE::Editor::DataStorage::IUiProvider::FPurposeInfo("ContentBrowser", "TileLabel", NAME_None).GeneratePurposeID())
		, _Storage(nullptr)
		{}
		// The table view type to use, currently only supports list and tile
		SLATE_ARGUMENT(ETableViewMode::Type, TableViewMode)

		// The columns of the List view, in their order
		SLATE_ARGUMENT(TArray<UE::Editor::ContentBrowser::FTableViewerInitParams::FColumnParams>, Columns)

		// The column whose cell constructor gives the name of each row. Unset uses the first of Columns
		SLATE_ARGUMENT(TWeakObjectPtr<const UScriptStruct>, NameColumn)

		// The widget purpose used by the List view to display the widgets in the cells
		SLATE_ARGUMENT(UE::Editor::DataStorage::IUiProvider::FPurposeID, CellWidgetPurpose)

		// The widget purpose used by the Tile view to display the tile of each row
		SLATE_ARGUMENT(UE::Editor::DataStorage::IUiProvider::FPurposeID, TileWidgetPurpose)

		SLATE_ARGUMENT(UE::Editor::DataStorage::ICoreProvider*, Storage)

		// The query that populates the table viewer. With a hierarchy, the table viewer shows the rows of this query
		// that are children of the current navigable row. Include the navigable rows in this query to show them too.
		SLATE_ARGUMENT(UE::Editor::DataStorage::FQueryDescription, QueryDescription)

		// The navigation tree to show beside the table viewer. The view is flat when this is unset.
		SLATE_ARGUMENT(TOptional<UE::Editor::ContentBrowser::FTableViewerInitParams::FHierarchyParams>, Hierarchy)

		// Returns true to hide a row of QueryDescription. When unset, the table viewer shows every row
		SLATE_ARGUMENT(TFunction<bool(UE::Editor::DataStorage::RowHandle)>, ExcludedItems)

		// The content source of the view, which opens the items and fills their context menu. Must be set
		SLATE_ARGUMENT(TSharedPtr<UE::Editor::ContentBrowser::IContentSource>, ContentSource)
	SLATE_END_ARGS()

	void Construct(const FArguments& Arguments);

	virtual ~SNavigableContentView() override = default;

protected:
	//~ Begin SWidget Interface
	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;
	//~ End SWidget Interface

private:
	friend class ::FNavigableContentViewSpec;

	// Finds the searchers and the sorter of the cell constructor of NameColumn in CellWidgetPurpose
	void FindNameSearchersAndSorter();

	// Returns the text of the first of Searchers which gives one for Row
	static FString ReadCellText(
		const UE::Editor::DataStorage::ICoreProvider& Storage,
		TConstArrayView<TSharedPtr<const UE::Editor::DataStorage::FColumnSearcherInterface>> Searchers,
		UE::Editor::DataStorage::RowHandle Row);

	// Returns the name of Row, from the searchers of NameColumn
	FString GetItemName(UE::Editor::DataStorage::RowHandle Row) const;

	// Returns a new table viewer, populated by ShownRows
	TSharedPtr<UE::Editor::DataStorage::ITableViewer> MakeTableViewer();

	// Replaces ShownRows with a new query stack from MakeTableViewerQueryStack
	void UpdateShownRows();

	// Returns a new query stack for the table viewer: the rows of QueryDescription below the last row of CurrentPath, or every
	// row of QueryDescription without a hierarchy, without ExcludedItems, sorted by name
	TSharedRef<UE::Editor::DataStorage::QueryStack::IRowNode> MakeTableViewerQueryStack();

	// Returns true while the name sort of ShownRows runs
	bool IsSorting() const;

	// Returns a new query stack for the navigation tree: every navigable row below RootLocation
	TSharedRef<UE::Editor::DataStorage::QueryStack::IRowNode> MakeNavigationTreeQueryStack() const;

	void BindTableViewerDoubleClick(UE::Editor::DataStorage::RowHandle WidgetRow);

	void BindContextMenu(const TSharedRef<UE::Editor::DataStorage::ITableViewer>& Viewer);

	// Returns the menu which FillItemContextMenu of the content source fills, or null when it adds no entry
	TSharedPtr<SWidget> MakeItemContextMenu(TConstArrayView<UE::Editor::DataStorage::RowHandle> SelectedRows) const;

	TSharedRef<SWidget> MakeHierarchyView(const TSharedRef<SWidget>& TableViewerWidget);

	// Returns the FContentSourceViewParamsColumn of the widget row of a view, so the widgets of its rows can read it
	FContentSourceViewParamsColumn MakeViewParamsColumn() const;

	// Navigates to the given row and updates the relevant views
	void NavigateTo(UE::Editor::DataStorage::RowHandle Row);

	// If a row of the current path is gone, is no longer navigable or has moved, navigates to the deepest row of the
	// path that is still navigable, at its new place
	void OnNavigableRowsChanged();

	// Walks up the NavigationHierarchy from the given row. Returns the chain from RootLocation down to that row,
	// both included. Returns an empty array if the row is outside RootLocation (a row moved out of it), or while the
	// RootLocationKey of Hierarchy is not mapped.
	TArray<UE::Editor::DataStorage::RowHandle> BuildPathFromRoot(UE::Editor::DataStorage::RowHandle Row) const;

	bool IsNavigableRow(UE::Editor::DataStorage::RowHandle Row) const;

	// Returns the immediate child rows of the given row, based on the NavigationHierarchy
	TArray<UE::Editor::DataStorage::RowHandle> GetChildRows(UE::Editor::DataStorage::RowHandle Row) const;

	bool HasNavigableChildRows(UE::Editor::DataStorage::RowHandle Row) const;

	bool CanNavigateUp() const;

	FReply OnNavigateUpClicked();

	void OnBreadcrumbClicked(const UE::Editor::DataStorage::RowHandle& Row);

	bool CrumbHasNavigableChildRows(const UE::Editor::DataStorage::RowHandle& Row) const;

	TSharedRef<SWidget> MakeCrumbMenu(const UE::Editor::DataStorage::RowHandle& Row);

	// Rebuilds the trail from CurrentPath, one crumb per entry
	void RebuildBreadcrumbs();

	// Returns the name of the given row, or "All" for RootLocation
	FText GetCrumbLabel(UE::Editor::DataStorage::RowHandle Row) const;

	void OnNavigationTreeSelectionChanged(UE::Editor::DataStorage::RowHandle Row, ESelectInfo::Type SelectInfo);

	void SelectCurrentRowInTree();

	// Hides the view while RootLocation is not an assigned row, so the user cannot browse the rows of a removed root
	EVisibility GetHierarchyViewVisibility() const;

private:
	UE::Editor::DataStorage::ICoreProvider* Storage = nullptr;

	TSharedPtr<UE::Editor::ContentBrowser::IContentSource> ContentSource;

	ETableViewMode::Type TableViewMode = ETableViewMode::Type::List;

	TArray<UE::Editor::ContentBrowser::FTableViewerInitParams::FColumnParams> Columns;

	TWeakObjectPtr<const UScriptStruct> NameColumn;

	UE::Editor::DataStorage::IUiProvider::FPurposeID CellWidgetPurpose;

	UE::Editor::DataStorage::IUiProvider::FPurposeID TileWidgetPurpose;

	// The searchers of the cell constructor of NameColumn, which give the name of a row
	TArray<TSharedPtr<const UE::Editor::DataStorage::FColumnSearcherInterface>> NameSearchers;

	// The sorter of the cell constructor of NameColumn, which sorts the rows by name. Null when the constructor has none
	TSharedPtr<const UE::Editor::DataStorage::FColumnSorterInterface> NameSorter;

	TOptional<UE::Editor::ContentBrowser::FTableViewerInitParams::FHierarchyParams> Hierarchy;

	// The row mapped to the RootLocationKey of Hierarchy. The tree does not show this row, and the user cannot
	// navigate above it.
	UE::Editor::DataStorage::RowHandle RootLocation = UE::Editor::DataStorage::InvalidRowHandle;

	UE::Editor::DataStorage::FQueryDescription QueryDescription;

	TFunction<bool(UE::Editor::DataStorage::RowHandle)> ExcludedItems;

	TSharedPtr<UE::Editor::DataStorage::ITableViewer> TableViewer;

	// The rows of the table viewer
	TSharedPtr<UE::Editor::DataStorage::QueryStack::IRowNode> ShownRows;

	// The name sort of ShownRows. Null without NameSorter
	TSharedPtr<UE::Editor::DataStorage::QueryStack::FRowSortNode> NameSortNode;

	// The rows from RootLocation (first entry) down to the current row (last entry). Empty while the
	// RootLocationKey of Hierarchy is not mapped.
	TArray<UE::Editor::DataStorage::RowHandle> CurrentPath;

	TSharedPtr<SBreadcrumbTrail<UE::Editor::DataStorage::RowHandle>> BreadcrumbTrail;

	TSharedPtr<UE::Editor::DataStorage::SHierarchyViewer> NavigationTree;

	// True while this widget sets the tree selection itself, so the selection change does not navigate again
	bool bSuppressTreeSelectionNavigation = false;
};
