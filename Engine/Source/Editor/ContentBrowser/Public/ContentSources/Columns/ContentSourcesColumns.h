// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

	// The instance name of the Content Browser which shows the widget, such as ContentBrowserTab1. None outside a Content Browser
	UE_INTERNAL FName ContentBrowserName;
};

/**
 * Added to the widget row of a content source's view to show rows from outside the Content Browser. The view opens a folder row,
 * or goes to the folder of the other rows and selects them, then removes the column
 */
USTRUCT(meta = (DisplayName = "Content Source Sync Request"))
struct UE_INTERNAL FContentSourceSyncRequestColumn final : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	TArray<UE::Editor::DataStorage::RowHandle> Rows;
};

/**
 * Column added to the widget row of each view of a content source, with the init params of the content source for the
 * widgets of the view
 */
USTRUCT(meta = (DisplayName = "Content Source View Params"))
struct FContentSourceViewParamsColumn : public FEditorDataStorageColumn
{
	GENERATED_BODY()

	// The conditions of the navigable rows, shown as folders. Empty when the content source has no hierarchy
	UE::Editor::DataStorage::Queries::FConditions NavigableConditions;

	// The tint of the folder icon in the navigation tree, for a navigable row without an FSlateColorColumn
	FSlateColor NavigableRowColor = FSlateColor::UseForeground();

	// The root row of the navigation tree. Invalid when the content source has no hierarchy
	UE::Editor::DataStorage::RowHandle RootRow = UE::Editor::DataStorage::InvalidRowHandle;

	// The name of the root row
	FText RootDisplayName;
};

/**
 * On a navigable row whose content the user can't edit, such as the code of a dependency. The navigation tree shows it after its other
 * siblings, with its name in the subdued foreground
 */
USTRUCT(meta = (DisplayName = "Read-only navigable row"))
struct FReadOnlyNavigableRowTag final : public FEditorDataStorageTag
{
	GENERATED_BODY()
};
