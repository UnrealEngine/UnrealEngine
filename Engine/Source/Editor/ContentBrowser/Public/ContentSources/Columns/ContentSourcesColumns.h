// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "ContentSources/IContentSource.h"
#include "Elements/Interfaces/TypedElementDataStorageInterface.h"

#include "ContentSourcesColumns.generated.h"

/**
 * Column added to a widget row that contains a pointer to the content source the widget belongs to
 */
USTRUCT(meta = (DisplayName = "Content Source"))
struct FContentSourceColumn : public FEditorDataStorageColumn
{
	GENERATED_BODY()
	
	TWeakPtr<UE::Editor::ContentBrowser::IContentSource> ContentSource;
};

/**
 * Column added to the widget row of each view of a content source, with the init params of the content source for the
 * widgets of the view
 */
USTRUCT(meta = (DisplayName = "Content Source View Params"))
struct FContentSourceViewParamsColumn : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	// Returns the label of a row: the GetItemLabel of the content source, or the name in the FAssetNameColumn of the row
	// when the content source has none. In a shared pointer so TEDS can move the column, as the delegates of
	// FWidgetDoubleClickedColumn
	TSharedPtr<const UE::Editor::ContentBrowser::FTableViewerInitParams::FGetItemLabel> GetItemLabel;

	// The conditions of the navigable rows, shown as folders. Empty when the content source has no hierarchy
	UE::Editor::DataStorage::Queries::FConditions NavigableConditions;

	// The tint of the folder icon in the navigation tree, for a navigable row without an FSlateColorColumn
	FSlateColor FolderColor = FSlateColor::UseForeground();
};