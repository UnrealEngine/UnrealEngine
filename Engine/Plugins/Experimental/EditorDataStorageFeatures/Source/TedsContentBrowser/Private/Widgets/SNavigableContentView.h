// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "ContentSources/IContentSource.h"
#include "DataStorage/Handles.h"
#include "DataStorage/Queries/Description.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "Framework/Views/ITypedTableView.h"
#include "Input/Reply.h"
#include "Internationalization/Text.h"
#include "Layout/Visibility.h"
#include "Misc/Optional.h"
#include "Templates/SharedPointer.h"
#include "UObject/NameTypes.h"
#include "UObject/WeakObjectPtr.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/Navigation/SBreadcrumbTrail.h"
#include "Widgets/SCompoundWidget.h"

class SWidget;
class UScriptStruct;

namespace UE::Editor::DataStorage
{
	class ICoreProvider;
	class ITableViewer;
	class SHierarchyViewer;

	namespace QueryStack
	{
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
		, _Storage(nullptr)
		{}
		// The table view type to use, currently only supports list and tile
		SLATE_ARGUMENT(ETableViewMode::Type, TableViewMode)

		// The Columns that the table viewer will display
		SLATE_ARGUMENT(TArray<TWeakObjectPtr<const UScriptStruct>>, Columns)

		// The widget purpose used by the table viewer to display the widgets in the cells
		SLATE_ARGUMENT(UE::Editor::DataStorage::IUiProvider::FPurposeID, CellWidgetPurpose)

		SLATE_ARGUMENT(UE::Editor::DataStorage::ICoreProvider*, Storage)

		// The query that populates the table viewer. With a hierarchy, the table viewer shows the rows of this query
		// that are children of the current navigable row. Include the navigable rows in this query to show them too.
		SLATE_ARGUMENT(UE::Editor::DataStorage::FQueryDescription, QueryDescription)

		// The navigation tree to show beside the table viewer. The view is flat when this is unset.
		SLATE_ARGUMENT(TOptional<UE::Editor::ContentBrowser::FTableViewerInitParams::FHierarchyParams>, Hierarchy)

		// Runs when a row is double-clicked, unless the row is navigable
		SLATE_ARGUMENT(UE::Editor::ContentBrowser::FTableViewerInitParams::FOnItemDoubleClicked, OnItemDoubleClicked)

		// Builds the right-click menu from the selected rows
		SLATE_ARGUMENT(UE::Editor::ContentBrowser::FTableViewerInitParams::FOnItemsContextMenuOpening, OnContextMenuOpening)

		// Returns the label of a row. When unset, the label is the name in the FAssetNameColumn of the row
		SLATE_ARGUMENT(UE::Editor::ContentBrowser::FTableViewerInitParams::FGetItemLabel, GetItemLabel)

		// Returns false to hide a row of QueryDescription from the table viewer. When unset, the table viewer shows every row
		SLATE_ARGUMENT(UE::Editor::ContentBrowser::FTableViewerInitParams::FShouldShowItem, ShouldShowItem)
	SLATE_END_ARGS()

	void Construct(const FArguments& Arguments);

	virtual ~SNavigableContentView() override = default;

protected:
	//~ Begin SWidget Interface
	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;
	//~ End SWidget Interface

private:
	// Returns a new table viewer, populated by MakeTableViewerQueryStack
	TSharedPtr<UE::Editor::DataStorage::ITableViewer> MakeTableViewer(const FArguments& Arguments);

	// Returns a new query stack for the table viewer: the rows of QueryDescription below the last row of CurrentPath,
	// or every row of QueryDescription without a hierarchy
	TSharedRef<UE::Editor::DataStorage::QueryStack::IRowNode> MakeTableViewerQueryStack() const;

	// Returns a new query stack for the navigation tree: every navigable row below RootLocation
	TSharedRef<UE::Editor::DataStorage::QueryStack::IRowNode> MakeNavigationTreeQueryStack() const;

	void BindTableViewerDoubleClick(
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::ContentBrowser::FTableViewerInitParams::FOnItemDoubleClicked& OnItemDoubleClicked);
	void BindTableViewerContextMenu(
		UE::Editor::DataStorage::RowHandle WidgetRow,
		const UE::Editor::ContentBrowser::FTableViewerInitParams::FOnItemsContextMenuOpening& OnContextMenuOpening);

	TSharedRef<SWidget> MakeHierarchyView(const TSharedRef<SWidget>& TableViewerWidget);

	// Adds the FContentSourceViewParamsColumn to the widget row of a view, so the widgets of its rows can read it
	void AddViewParamsColumn(UE::Editor::DataStorage::RowHandle WidgetRow) const;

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

	// Returns the label of the given row, or "All" for RootLocation when its row has no label
	FText GetCrumbLabel(UE::Editor::DataStorage::RowHandle Row) const;

	void OnNavigationTreeSelectionChanged(UE::Editor::DataStorage::RowHandle Row, ESelectInfo::Type SelectInfo);

	void SelectCurrentRowInTree();

	// Hides the view while RootLocation is not an assigned row, so the user cannot browse the rows of a removed root
	EVisibility GetHierarchyViewVisibility() const;

private:
	UE::Editor::DataStorage::ICoreProvider* Storage = nullptr;

	TOptional<UE::Editor::ContentBrowser::FTableViewerInitParams::FHierarchyParams> Hierarchy;

	// The row mapped to the RootLocationKey of Hierarchy. The tree does not show this row, and the user cannot
	// navigate above it.
	UE::Editor::DataStorage::RowHandle RootLocation = UE::Editor::DataStorage::InvalidRowHandle;

	UE::Editor::DataStorage::FQueryDescription QueryDescription;

	UE::Editor::ContentBrowser::FTableViewerInitParams::FGetItemLabel GetItemLabel;

	UE::Editor::ContentBrowser::FTableViewerInitParams::FShouldShowItem ShouldShowItem;

	TSharedPtr<UE::Editor::DataStorage::ITableViewer> TableViewer;

	// The rows from RootLocation (first entry) down to the current row (last entry). Empty while the
	// RootLocationKey of Hierarchy is not mapped.
	TArray<UE::Editor::DataStorage::RowHandle> CurrentPath;

	TSharedPtr<SBreadcrumbTrail<UE::Editor::DataStorage::RowHandle>> BreadcrumbTrail;

	TSharedPtr<UE::Editor::DataStorage::SHierarchyViewer> NavigationTree;

	// True while this widget sets the tree selection itself, so the selection change does not navigate again
	bool bSuppressTreeSelectionNavigation = false;
};
