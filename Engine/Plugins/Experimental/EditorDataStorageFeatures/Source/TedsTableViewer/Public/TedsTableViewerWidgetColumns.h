// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "DataStorage/CommonTypes.h"
#include "Framework/SlateDelegates.h"
#include "ITedsTableViewer.h"

#include "TedsTableViewerWidgetColumns.generated.h"

/**
* Column added to a widget row when an external widget manages exclusive selection for the widget referenced by the row,
 * such as an owning SListView or STreeView
 */
USTRUCT(meta = (DisplayName = "Widget with externally managed exclusive selection"))
struct FExternalWidgetExclusiveSelectionColumn : public FEditorDataStorageColumn
{
	GENERATED_BODY()
	/** Delegate to execute to check the status of if the widget is the only selected between multiple widgets
	 * Only needs to be hooked up if an external widget is managing selection on multiple widgets, such
	 * as a SListView or STreeView.
	 *
	 * E.g usage: Enables renaming by clicking the label twice if the widget is editable.
	 * @see SInlineEditableTextBlock::IsSelected
	 */
	FIsSelected IsSelectedExclusively;
};

/**
 * Column on table viewer row that contains a reference to the ITableViewer
 */
USTRUCT(meta = (DisplayName = "Table Viewer reference"))
struct FTedsTableViewerReferenceColumn : public FEditorDataStorageColumn
{
	GENERATED_BODY()
	
	TWeakPtr<UE::Editor::DataStorage::ITableViewer> TableViewerWeak;
};

/**
 * Column on the table viewer row with the delegate that executes when selection is changed
 */
USTRUCT(meta = (DisplayName = "On Table Viewer selection changed"))
struct FTedsTableViewerSelectionChangedColumn : public FEditorDataStorageColumn
{
	GENERATED_BODY()
	
	FSimpleMulticastDelegate OnSelectionChanged;
};

/**
 * Column on the table viewer row with the delegate that executes to rename the selected rows
 * TEDS UI TODO: Can we use a generic column for actions/events instead of one hardcoded for rename?
 */
USTRUCT(meta = (DisplayName = "On Table Viewer selection changed"))
struct FTedsTableViewerRenameSelectionColumn : public FEditorDataStorageColumn
{
	GENERATED_BODY()
	
	FSimpleMulticastDelegate OnRenameSelection;
};

namespace UE::Editor::DataStorage
{
	using FTableViewerReferenceColumn = FTedsTableViewerReferenceColumn;
	using FTableViewerSelectionChangedColumn = FTedsTableViewerSelectionChangedColumn;
	using FTableViewerRenameSelectionColumn = FTedsTableViewerRenameSelectionColumn;
}