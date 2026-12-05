// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/Ticker.h"
#include "Containers/UnrealString.h"
#include "ContentSources/Columns/ContentSourcesColumns.h"
#include "ContentSources/IContentSource.h"
#include "DataStorage/Handles.h"
#include "DataStorage/Queries/Description.h"
#include "Delegates/Delegate.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "IContentBrowserSingleton.h"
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
#include "Widgets/Views/ColumnSortMode.h"

class FNavigableContentViewSpec;
class SBox;
class SWidget;
class UScriptStruct;
enum class EThumbnailSize : uint8;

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

namespace TedsContentBrowser::Private
{
	class FChangedRowsNode;
	class FContentSourceSearch;
	class FRowSearchNode;
	class FRowTextSearch;
	struct FRowSearchText;

	/** The sort of one column of the header of the List or the Column view */
	struct FHeaderColumnSort
	{
		FName ColumnId;
		EColumnSortPriority::Type Priority = EColumnSortPriority::Primary;
		EColumnSortMode::Type Mode = EColumnSortMode::Ascending;
	};

	/** Returns true if the value of one of Rows can have changed with ChangedItems, the rows of IContentSource::OnItemsChanged */
	inline bool IsAnyRowChanged(TConstArrayView<UE::Editor::DataStorage::RowHandle> ChangedItems, TConstArrayView<UE::Editor::DataStorage::RowHandle> Rows)
	{
		if (ChangedItems.IsEmpty())
		{
			return true;
		}
		// Rows can be every shown row of a view, so the changed rows go in a set first
		const TSet<UE::Editor::DataStorage::RowHandle> ChangedRows(ChangedItems);
		return Rows.ContainsByPredicate([&ChangedRows](UE::Editor::DataStorage::RowHandle Row)
		{
			return ChangedRows.Contains(Row);
		});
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
 * a navigation tree on the left, and the table viewer shows the child rows of the current row. The settings menu picks the
 * view type, as in SAssetView: Grid (tiles), List (larger thumbnails) or Column. The List and the Column views show the columns
 * of the content source, each view with its own hidden columns
 */
class SNavigableContentView : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SNavigableContentView)
		: _InitialViewType(EAssetViewType::Column)
		, _ShowViewSettings(false)
		, _CellWidgetPurpose(UE::Editor::DataStorage::IUiProvider::FPurposeInfo("General", "Cell", NAME_None).GeneratePurposeID())
		, _TileWidgetPurpose(UE::Editor::DataStorage::IUiProvider::FPurposeInfo("ContentBrowser", "TileLabel", NAME_None).GeneratePurposeID())
		, _Storage(nullptr)
		{}
		// The view type shown until the user picks another: Tile, List or Column
		SLATE_ARGUMENT(EAssetViewType::Type, InitialViewType)

		// Adds the Settings menu, which picks the view type and the thumbnail size, and the name column of the List and the
		// Column views
		SLATE_ARGUMENT(bool, ShowViewSettings)

		// The key of the settings of the view in UNavigableContentViewSettings, unique to each Content Browser tab and content source. The
		// view loads its settings on construction and saves them on each change. None saves nothing
		SLATE_ARGUMENT(FName, SettingsName)

		// The columns shown by the List and the Column views, in their order
		SLATE_ARGUMENT(TArray<UE::Editor::ContentBrowser::FTableViewerInitParams::FColumnParams>, Columns)

		// The column whose cell constructor gives the name of each row. Unset uses the first of Columns
		SLATE_ARGUMENT(TWeakObjectPtr<const UScriptStruct>, NameColumn)

		// The widget purpose used by the List and the Column views to display the widgets in the cells
		SLATE_ARGUMENT(UE::Editor::DataStorage::IUiProvider::FPurposeID, CellWidgetPurpose)

		// The widget purpose used by the Grid view to display the tile of each row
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

	virtual ~SNavigableContentView() override;

	EAssetViewType::Type GetViewType() const;

	// Shows the rows in a new table viewer of the given view type: Tile, List or Column
	void SetViewType(EAssetViewType::Type InViewType);

	// Returns the thumbnail size of the current view type. Each view type has its own
	EThumbnailSize GetThumbnailSize() const;

	void SetThumbnailSize(EThumbnailSize InThumbnailSize);

	// Makes the thumbnails SizeSteps sizes larger, or smaller for a negative SizeSteps, from Tiny to Huge
	void ResizeThumbnails(int32 SizeSteps);

	// Zooms the thumbnails for one notch of Ctrl+mouse wheel, up for a WheelDirection of 1 and down for -1, as SAssetView: a
	// smooth zoom in the Grid view, a whole size in the List and Column views or with Shift
	void ZoomThumbnails(int32 WheelDirection, bool bIsShiftDown);

	// Returns the key of the settings of the view in UNavigableContentViewSettings, or None for a view which saves nothing
	FName GetSettingsName() const;

	// The search of the view, its text and its badges, which its search panel shows
	TSharedRef<TedsContentBrowser::Private::FContentSourceSearch> GetSearch() const;

	// Returns the hint of the search box, such as "Search Fruits" for the current folder Fruits
	FText GetSearchHintText() const;

	// Broadcasts the rows of IContentSource::OnItemsChanged, after the view tests its search again and sorts its rows again
	UE::Editor::ContentBrowser::FOnItemsChanged OnItemsChanged;

protected:
	//~ Begin SWidget Interface
	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;
	// Ctrl+mouse wheel over the table viewer changes the thumbnail size, as in SAssetView
	virtual FReply OnMouseWheel(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnPreviewMouseButtonDown(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent) override;
	virtual FReply OnPreviewKeyDown(const FGeometry& MyGeometry, const FKeyEvent& InKeyEvent) override;
	//~ End SWidget Interface

private:
	friend class ::FNavigableContentViewSpec;

	// Finds the searchers of the cell constructor of each column in CellWidgetPurpose, and the sorter of NameColumn
	void FindColumnSearchersAndNameSorter();

	// Returns the text of the first of Searchers which gives one for Row
	static FString ReadCellText(
		const UE::Editor::DataStorage::ICoreProvider& Storage,
		TConstArrayView<TSharedPtr<const UE::Editor::DataStorage::FColumnSearcherInterface>> Searchers,
		UE::Editor::DataStorage::RowHandle Row);

	// Returns the name of Row, from the searchers of NameColumn
	FString GetItemName(UE::Editor::DataStorage::RowHandle Row) const;

	// Returns the path of Row from the root, such as "/Fruits/Apple", each name after a '/', or "/" for the root. Empty for a row
	// outside the tree, or inside an item, which the view does not show
	FString GetItemPath(UE::Editor::DataStorage::RowHandle Row) const;

	// Returns true for a row which a folder of the tree lists, for the search of all the levels below the current folder: no
	// FHideRowFromUITag on the row, and only folders with no FHideRowFromUITag between it and the current folder
	bool IsListedInFolder(UE::Editor::DataStorage::RowHandle Row) const;

	// Updates the search on a change of the content source, and broadcasts OnItemsChanged
	void OnContentSourceItemsChanged(TConstArrayView<UE::Editor::DataStorage::RowHandle> ChangedItems);

	// Updates the search of the rows on a change of the Content Browser settings, such as the search of the paths
	void OnContentBrowserSettingChanged(FName PropertyName);

	// Shows the search text in the names of the table viewer
	void UpdateHighlightText();

	// Returns the text search of the search text, or null for an empty search text
	TSharedPtr<const TedsContentBrowser::Private::FRowTextSearch> MakeTextSearch() const;

	// Returns the text of Row which TextSearch tests: its name, its path when the search tests paths, and the text of each column
	// which the search names
	TedsContentBrowser::Private::FRowSearchText ReadRowSearchText(
		UE::Editor::DataStorage::RowHandle Row,
		const TedsContentBrowser::Private::FRowTextSearch& TextSearch) const;

	// Returns true while the search tests rows
	bool IsSearching() const;

	// Returns true while the search tests rows or the name sort runs
	bool IsSearchingOrSorting() const;

	// Returns the fraction of the rows which the search tested
	TOptional<float> GetSearchProgress() const;

	// Updates ShownRows and keeps the selected rows selected once the new rows list them. With bHoldsLastRows, as for a change of the
	// search, it shows the last rows until the new search and sort end
	void UpdateShownRowsKeepingSelection(bool bHoldsLastRows = false);

	// Selects Rows once the table viewer lists them, over the next ticks
	void SelectRowsOnNextTick(TArray<UE::Editor::DataStorage::RowHandle> Rows);

	// Returns the selected rows of the table viewer, and the rows which wait for SelectRowsOnNextTick
	TArray<UE::Editor::DataStorage::RowHandle> GetSelectedAndPendingRows() const;

	// Returns the item count at the bottom of the view, as SAssetView::GetAssetCountText
	FText GetItemCountText() const;
	static FText FormatItemCountText(int32 ItemCount, int32 SelectedCount);

	// The widgets of a panel which MakePanel makes: Container holds the panel, and Panel is the widget which its constructor makes
	struct FPanelWidgets
	{
		TSharedRef<SWidget> Container;
		TWeakPtr<SWidget> Panel;
	};

	// Returns the panel of the view made by the constructor of Purpose, on a widget row with an FNavigableContentViewColumn
	FPanelWidgets MakePanel(const UE::Editor::DataStorage::IUiProvider::FPurposeID& Purpose);

	// Returns the search panel, the progress bar, the table viewer and the item count, below the Up button and the breadcrumb of a
	// view with a hierarchy and the Settings menu with ShowViewSettings
	TSharedRef<SWidget> MakeContentPanel();

	TSharedRef<SWidget> MakeSettingsMenu();

	// Returns the menu of the Sort button of the Grid view, as SAssetView::PopulateSortingButtonMenu
	TSharedRef<SWidget> MakeSortMenu();

	void SetSortGridDescending(bool bDescending);

	// Returns a new table viewer of ViewType, populated by ShownRows
	TSharedPtr<UE::Editor::DataStorage::ITableViewer> MakeTableViewer();

	// Returns the table viewer of the List view or the Column view, with the columns of the content source
	TSharedRef<UE::Editor::DataStorage::ITableViewer> MakeListTableViewer();

	// Returns the sorts of the header of a table viewer of the List or the Column view, the primary sort first
	static TArray<TedsContentBrowser::Private::FHeaderColumnSort> ReadHeaderSorts(const TSharedRef<UE::Editor::DataStorage::ITableViewer>& Viewer);

	// Sorts the header of a table viewer of the List or the Column view by Sorts, as a click on each header does
	static void ApplyHeaderSorts(const TSharedRef<UE::Editor::DataStorage::ITableViewer>& Viewer, TConstArrayView<TedsContentBrowser::Private::FHeaderColumnSort> Sorts);

	// Returns the edge length of a thumbnail of the current view type, in slate units
	float GetThumbnailSizeValue() const;

	// Gives the thumbnail size and its edge length to the widget row of the table viewer, which its thumbnails read
	void UpdateThumbnailSizeColumns();

	// Reads the settings saved under SettingsName in UNavigableContentViewSettings, and keeps the current ones if none are saved
	void LoadSettings();

	// Writes the current settings under SettingsName in UNavigableContentViewSettings, in memory only, as SContentBrowser::SaveSettings
	// writes GConfig. The destructor writes them to disk
	void SaveSettings();

	// Keeps the search text for the next view of SettingsName in this editor session. Not saved to disk
	void SaveSessionState();

	// Restores the search text which SaveSessionState kept for SettingsName
	void RestoreSessionState();

	// Replaces ShownRows with a new query stack from MakeTableViewerQueryStack
	void UpdateShownRows();

	// Returns a new query stack for the table viewer: the rows of QueryDescription below the last row of CurrentPath, or every
	// row of QueryDescription without a hierarchy, without ExcludedItems, sorted by name, in reverse in the Grid view with
	// bSortGridDescending
	TSharedRef<UE::Editor::DataStorage::QueryStack::IRowNode> MakeTableViewerQueryStack();

	// Returns a new query stack for the navigation tree: every navigable row below RootLocation
	TSharedRef<UE::Editor::DataStorage::QueryStack::IRowNode> MakeNavigationTreeQueryStack() const;

	void BindTableViewerDoubleClick(UE::Editor::DataStorage::RowHandle WidgetRow);

	void BindContextMenu(const TSharedRef<UE::Editor::DataStorage::ITableViewer>& Viewer);

	// Returns the menu which FillItemContextMenu of the content source fills, or null when it adds no entry
	TSharedPtr<SWidget> MakeItemContextMenu(TConstArrayView<UE::Editor::DataStorage::RowHandle> SelectedRows) const;

	TSharedRef<SWidget> MakeHierarchyView();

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

	EAssetViewType::Type ViewType = EAssetViewType::Column;

	bool bShowViewSettings = false;

	FName SettingsName;

	// The thumbnail size of each view type, with the defaults of SAssetView
	TMap<EAssetViewType::Type, EThumbnailSize> ThumbnailSizes = {
		{ EAssetViewType::Tile, EThumbnailSize::Medium },
		{ EAssetViewType::List, EThumbnailSize::Medium },
		{ EAssetViewType::Column, EThumbnailSize::Tiny } };

	// The hidden columns of the List and the Column views
	TMap<EAssetViewType::Type, TArray<FName>> HiddenColumnNames;

	// The sorts of the header of the last List or Column view, which the next one takes, as the sort manager of SAssetView outlives
	// its list
	TArray<TedsContentBrowser::Private::FHeaderColumnSort> HeaderSorts;

	// The direction of the Sort button of the Grid view. The List and Column views sort by their headers
	bool bSortGridDescending = false;

	// The place of the Grid thumbnails between the smallest and the largest edge length of the thumbnail size, from 0 to 1, as
	// SAssetView::ZoomScale
	float ZoomScale = 0.f;

	TArray<UE::Editor::ContentBrowser::FTableViewerInitParams::FColumnParams> Columns;

	TWeakObjectPtr<const UScriptStruct> NameColumn;

	UE::Editor::DataStorage::IUiProvider::FPurposeID CellWidgetPurpose;

	UE::Editor::DataStorage::IUiProvider::FPurposeID TileWidgetPurpose;

	// The searchers of the cell constructor of NameColumn, which give the name of a row
	TArray<TSharedPtr<const UE::Editor::DataStorage::FColumnSearcherInterface>> NameSearchers;

	// The column types of each key of the search text, the display name of the column type, as the header of the column shows it
	TMap<FName, TArray<TWeakObjectPtr<const UScriptStruct>>> ColumnTypesBySearchKey;

	// The searchers of the cell constructor of each column
	TMap<TWeakObjectPtr<const UScriptStruct>, TArray<TSharedPtr<const UE::Editor::DataStorage::FColumnSearcherInterface>>> ColumnSearchersByType;

	// The search text and the badges. Shared, because the filter menu of the search panel binds to it
	TSharedPtr<TedsContentBrowser::Private::FContentSourceSearch> Search;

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

	// True if the search of ShownRows tests the paths, from the Content Browser setting
	bool bShownRowsSearchPaths = false;

	// The node of ShownRows which tests the search text and the badges. Null while neither filters the rows
	TSharedPtr<TedsContentBrowser::Private::FRowSearchNode> SearchNode;

	// The rows of all the levels below the current folder, while a search lists them. Null otherwise
	TSharedPtr<TedsContentBrowser::Private::FChangedRowsNode> AllLevelRows;

	// The rows above the name sort of ShownRows, which give the rows a new revision for a value changed in place
	TSharedPtr<TedsContentBrowser::Private::FChangedRowsNode> ChangedRows;

	// Holds the widget of TableViewer, which SetViewType replaces
	TSharedPtr<SBox> TableViewerBox;

	// The search panel, which the tests read
	TWeakPtr<SWidget> SearchPanel;

	// The rows which SelectRowsOnNextTick selects once the table viewer lists them
	TArray<UE::Editor::DataStorage::RowHandle> PendingSelectedRows;

	FTSTicker::FDelegateHandle PendingSelectionTicker;

	// The rows from RootLocation (first entry) down to the current row (last entry). Empty while the
	// RootLocationKey of Hierarchy is not mapped.
	TArray<UE::Editor::DataStorage::RowHandle> CurrentPath;

	TSharedPtr<SBreadcrumbTrail<UE::Editor::DataStorage::RowHandle>> BreadcrumbTrail;

	TSharedPtr<UE::Editor::DataStorage::SHierarchyViewer> NavigationTree;

	// True while this widget sets the tree selection itself, so the selection change does not navigate again
	bool bSuppressTreeSelectionNavigation = false;
};
