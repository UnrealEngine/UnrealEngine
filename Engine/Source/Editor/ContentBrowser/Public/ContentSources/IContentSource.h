// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "DataStorage/Handles.h"
#include "DataStorage/MapKey.h"
#include "DataStorage/Queries/Conditions.h"
#include "DataStorage/Queries/Description.h"
#include "Delegates/Delegate.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "Framework/Views/ITypedTableView.h"
#include "IContentBrowserSingleton.h"
#include "Internationalization/Text.h"
#include "Misc/Optional.h"
#include "Styling/SlateColor.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Textures/SlateIcon.h"
#include "UObject/NameTypes.h"

class FMenuBuilder;
class SWidget;

namespace UE::Editor::ContentBrowser
{
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnItemsChanged, TConstArrayView<DataStorage::RowHandle> /*ChangedItems*/);

	/*
	 * Init Params used by the view (SNavigableContentView) displayed in place of the legacy Content Browser when this content source is active
	 */
	struct FTableViewerInitParams
	{
		struct FHierarchyParams
		{
			// The relation that links a row to its parent row. Must be valid. Register it with bEnableSubjectChangedColumn,
			// so the navigation tree updates when a row moves to a new parent. Broadcast OnItemsChanged for a moved row too, so a
			// search tests it again
			DataStorage::RelationTypeHandle NavigationHierarchy = DataStorage::InvalidRelationTypeHandle;

			// The conditions that determine what rows are navigable. The navigation tree shows them, and
			// a double-click on one opens it. Must not be empty
			DataStorage::Queries::FConditions NavigableConditions;

			// The mapping domain of RootLocationKey
			FName RootLocationDomain;

			// The key of the root row whose content is shown. The tree does not show this row, and the user
			// cannot navigate above it. Must be mapped
			DataStorage::FMapKey RootLocationKey;

			// The heading shown above the navigation tree. No heading if left empty
			FText TreeTitle;

			// The tint of the folder icon in the navigation tree, for a navigable row without an FSlateColorColumn
			FSlateColor FolderColor = FSlateColor::UseForeground();
		};

		struct UE_INTERNAL FColumnParams
		{
			// The TEDS column type shown in this column. Its cell constructor in CellWidgetPurpose makes the cell, and gives the sort and
			// the search of the column
			TWeakObjectPtr<const UScriptStruct> Type;

			// Hides the column in the Column view until the user shows it
			bool bHiddenInColumnView = false;

			// Hides the column in the List view until the user shows it
			bool bHiddenInListView = false;

			// If false, the column is always visible and cannot be hidden
			bool bCanBeHidden = true;
		};

		// The defaulted members copy the deprecated members with no deprecation warning
		PRAGMA_DISABLE_DEPRECATION_WARNINGS
		FTableViewerInitParams() = default;
		FTableViewerInitParams(const FTableViewerInitParams&) = default;
		FTableViewerInitParams(FTableViewerInitParams&&) = default;
		FTableViewerInitParams& operator=(const FTableViewerInitParams&) = default;
		FTableViewerInitParams& operator=(FTableViewerInitParams&&) = default;
		~FTableViewerInitParams() = default;
		PRAGMA_ENABLE_DEPRECATION_WARNINGS

		// The query that populates the table viewer. With a hierarchy, the table viewer shows the rows of this query
		// that are children of the current navigable row. Include the navigable rows in this query to show them too.
		DataStorage::FQueryDescription QueryDescription;

		// Return true to hide the given item from the view, regardless of the query. The view runs the test again on each update of
		// its rows. Leave unset to show all items
		UE_INTERNAL TFunction<bool(DataStorage::RowHandle Row)> ExcludedItems;

		// The columns shown in the table viewer
		UE_DEPRECATED(6.0, "Use ColumnParams.")
		TArray<TWeakObjectPtr<const UScriptStruct>> Columns;

		// The columns of both the List and Column Views, in the order they will show. Unless NameColumn specifies a column, the first
		// column of this array is considered the Name Column
		UE_INTERNAL TArray<FColumnParams> ColumnParams;

		// The column which gives the name of each row. The view shows this name in the breadcrumb, and sorts the rows and the
		// navigation tree by it. The tiles and the tree show the label of the ContentBrowser.Item.Label purpose instead. Leave unset
		// to use the first column of ColumnParams. The column must be in ColumnParams, and its cell constructor must give a
		// searcher, and a sorter which puts the navigable rows first
		UE_INTERNAL TWeakObjectPtr<const UScriptStruct> NameColumn;

		// The widget purpose used by the List and the Column views to display the widgets in the cells
		DataStorage::IUiProvider::FPurposeID CellWidgetPurpose;

		// The widget purpose used by the Grid view to display the tile of each row. The default purpose, ContentBrowser.TileLabel,
		// makes the whole tile, not only its label
		UE_INTERNAL DataStorage::IUiProvider::FPurposeID TileWidgetPurpose = DataStorage::IUiProvider::FPurposeInfo("ContentBrowser", "TileLabel", NAME_None).GeneratePurposeID();

		// The table view type to use, currently only supports list and tile
		UE_DEPRECATED(6.0, "Use InitialViewMode.")
		ETableViewMode::Type TableViewMode = ETableViewMode::Type::List;

		// The initial view mode of the table viewer
		UE_INTERNAL EAssetViewType::Type InitialViewMode = EAssetViewType::Column;

		// Shows the menu of the view settings (view type, thumbnail sizes), and turns on what they control: Ctrl+wheel zoom, the
		// thumbnail size of the rows of the List and the Column views and their row tooltips. The view saves its view type and sizes
		// only with it
		UE_INTERNAL bool bShowViewSettings = false;

		// The navigation tree shown beside the table viewer. The table viewer is flat when this is unset
		TOptional<FHierarchyParams> Hierarchy;
	};

	/*
	 * A Content Source is a construct that can customize the look and behavior of the content browser through TEDS (Editor Data Storage) intended
	 * to replace the legacy asset specific content browser.
	 * Currently supports displaying an STedsTableViewer driven by a query specified by the content source in place of the legacy content browser
	 * layout and widgets
	 * Content Sources can be registered with IContentBrowserSingleton which will cause them to be displayed in a vertical toolbar next to the
	 * Content Browser allowing a user to select and activate them.
	 * 
	 * NOTE: This API is experimental and subject to change
	 */
	class IContentSource
	{
	public:
		virtual ~IContentSource() = default;

		// Get the internal name of the content source
		virtual FName GetName() = 0;

		// Get the user facing name of the content source
		virtual FText GetDisplayName() = 0;

		// Get an icon representing the content source
		virtual FSlateIcon GetIcon() = 0;

		// Get the init params used by the TEDS Table Viewer when this content source is active
		virtual void GetAssetViewInitParams(FTableViewerInitParams& OutInitParams) = 0;

		// Called when this content source is switched in
		virtual void OnContentSourceEnabled() {}

		// Called when this content source is swapped out
		virtual void OnContentSourceDisabled() {}

		// Runs when a non-navigable row is double-clicked. A double-click on a navigable row navigates to it
		UE_INTERNAL virtual bool OnItemDoubleClicked(DataStorage::RowHandle Row)
		{
			return false;
		}

		// Adds the entries of the right-click menu of the rows selected at the moment of the click, navigable rows included.
		// Returns true if it added an entry. No menu shows when nothing is added
		UE_INTERNAL virtual bool FillItemContextMenu(FMenuBuilder& MenuBuilder, TConstArrayView<DataStorage::RowHandle> SelectedRows)
		{
			return false;
		}

		// Event to be broadcast on the game thread with the rows which change in place (a value, a tag or the parent), as TEDS doesn't
		// send events for value change inside a column. For a change of another row which the name of a row reads, give the row which
		// the view shows. An empty array means that any row can have changed, such as after a compile. The view then tests its search
		// again and sorts its rows again. Do not broadcast from inside a handler of this event
		UE_INTERNAL FOnItemsChanged& OnItemsChanged()
		{
			return ItemsChangedEvent;
		}

	private:
		FOnItemsChanged ItemsChangedEvent;
	};
}
