// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "DataStorage/Handles.h"
#include "DataStorage/MapKey.h"
#include "DataStorage/Queries/Conditions.h"
#include "DataStorage/Queries/Description.h"
#include "Elements/Interfaces/TypedElementDataStorageUiInterface.h"
#include "Framework/Views/ITypedTableView.h"
#include "Internationalization/Text.h"
#include "Misc/Optional.h"
#include "Styling/SlateColor.h"
#include "Templates/Function.h"
#include "Templates/SharedPointer.h"
#include "Textures/SlateIcon.h"
#include "UObject/NameTypes.h"

class SWidget;

namespace UE::Editor::ContentBrowser
{
	/*
	 * Init Params used by the STedsTableViewer displayed in place of the legacy Content Browser when this content source is active
	 */
	struct FTableViewerInitParams
	{
		using FOnItemDoubleClicked = TFunction<void(UE::Editor::DataStorage::RowHandle Row)>;

		using FOnItemsContextMenuOpening = TFunction<TSharedPtr<SWidget>(TConstArrayView<UE::Editor::DataStorage::RowHandle> SelectedRows)>;

		using FGetItemLabel = TFunction<FText(UE::Editor::DataStorage::RowHandle Row)>;

		using FShouldShowItem = TFunction<bool(UE::Editor::DataStorage::RowHandle Row)>;

		struct FHierarchyParams
		{
			// The relation that links a row to its parent row. Must be valid. Register it with bEnableSubjectChangedColumn,
			// so the navigation tree updates when a row moves to a new parent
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

		// The query that populates the table viewer. With a hierarchy, the table viewer shows the rows of this query
		// that are children of the current navigable row. Include the navigable rows in this query to show them too.
		DataStorage::FQueryDescription QueryDescription;

		// The columns shown in the table viewer
		TArray<TWeakObjectPtr<const UScriptStruct>> Columns;

		// The widget purposes used by the table viewer to display the widgets in the cells
		DataStorage::IUiProvider::FPurposeID CellWidgetPurpose;

		// The table view type to use, currently only supports list and tile
		ETableViewMode::Type TableViewMode = ETableViewMode::Type::List;

		// The navigation tree shown beside the table viewer. The table viewer is flat when this is unset.
		TOptional<FHierarchyParams> Hierarchy;

		// Runs when a row is double-clicked, unless Hierarchy is set and the row is navigable. A double-click on a
		// navigable row navigates to it.
		FOnItemDoubleClicked OnItemDoubleClicked;

		// Builds the right-click menu from the rows selected at the moment of the click, navigable rows
		// included. Return null for no menu.
		FOnItemsContextMenuOpening OnContextMenuOpening;

		// Returns the label of a row, shown on its tile, in the navigation tree and in the breadcrumb, and used to sort the
		// rows when Hierarchy is set. When unset, the label is the name in the FAssetNameColumn of the row. Runs on worker
		// threads while the rows sort, so read only TEDS columns
		FGetItemLabel GetItemLabel;

		// Returns false to hide a row of QueryDescription from the table viewer, for a test which the query cannot express,
		// such as a test which follows a relation. When unset, the table viewer shows every row of the query
		FShouldShowItem ShouldShowItem;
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
	};
}
