// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Widgets/SWindow.h"

#include "CineAssemblySchema.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/Text/SInlineEditableTextBlock.h"
#include "Widgets/Views/SListView.h"

/** Mode that configures the UI based on the intended user interactions with the Cine Assembly Schema asset */
enum class ESchemaConfigMode : uint8
{
	CreateNew,
	Edit
};

/** Row widget for the asset list view */
class SSchemaAssetTableRow : public STableRow<TSharedPtr<FString>>
{
public:
	/** Editable text widget stored in this row to easily trigger edit mode */
	TSharedPtr<SInlineEditableTextBlock> TextBlock;
};

/**
 * A window for configuring the properties of a UCineAssemblySchema
 */
class SCineAssemblySchemaWindow : public SWindow
{
public:
	SCineAssemblySchemaWindow() = default;

	SLATE_BEGIN_ARGS(SCineAssemblySchemaWindow) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, UCineAssemblySchema* InSchema, ESchemaConfigMode InConfigMode);

	/** Whether a new asset should be created after closing this window */
	bool ShouldCreateNewAsset() { return bShouldCreateNewAsset; }

private:
	/** Creates the panel that displays the tab menu */
	TSharedRef<SWidget> MakeMenuPanel();

	/** Creates the panel that displays the content for each tab */
	TSharedRef<SWidget> MakeContentPanel();

	/** Creates the buttons on the bottom of the window */
	TSharedRef<SWidget> MakeButtonsPanel();

	/** Creates the content for the Assets tab */
	TSharedRef<SWidget> MakeAssetTabContent();

	/** Creates the content for the Hierarchy tab */
	TSharedRef<SWidget> MakeHierarchyTabContent();

	/** Closes the window and indicates that a new asset should be created by the asset factory */
	FReply OnCreateAssetClicked();

	/** Closes the window and indicates that no assets should be created by the asset factory */
	FReply OnCancelClicked();

	/** Adds a new entry to the asset list, which will appear in the list view, and will be added to the schema when the window closes */
	FReply OnAddAssetClicked();

	/** Generates a row in the asset list view */
	TSharedRef<ITableRow> OnGenerateAssetRow(TSharedPtr<FString> InItem, const TSharedRef<STableViewBase>& OwnerTable);

	/** Callback when the asset list view rebuilds itself, used to make the textbox in the most recently added row editable */
	void OnAssetListRebuilt();

	/** Create the context menu when the asset list view is right-clicked */
	TSharedPtr<SWidget> MakeAssetListContextMenu();

	/** Callback when one of the properties of the schema being configured changes */
	void OnSchemaPropertiesChanged(const FPropertyChangedEvent& PropertyChangedEvent);

	/** Callback when this window is about to be closed */
	void OnSchemaWindowClosed(const TSharedRef<SWindow>& InWindow);

	/** Finds the row for the input item and puts its textblock into edit mode */
	void StartRename(TSharedPtr<FString> ItemToRename);

	/** Validate the text entered by the user to ensure it will be a valid asset name */
	bool ValidateAssetName(const FText& InText, FText& OutErrorMessage);

private:
	/** Switcher that controls which tab widget is currently visible */
	TSharedPtr<SWidgetSwitcher> TabSwitcher;

	/** Whether a new asset should be created after closing this window */
	bool bShouldCreateNewAsset = false;

	/** Transient object used only by this UI to configure the properties of the new asset that will get created by the factory */
	UCineAssemblySchema* SchemaToConfigure = nullptr;

	/** Mode that configures the UI based on the intended user interactions with the Cine Assembly schema asset */
	ESchemaConfigMode Mode = ESchemaConfigMode::CreateNew;

	/** Whether the schema asset being configured needs to be renamed */
	bool bPendingRename = false;

	/** List items sources for the asset list view */
	TArray<TSharedPtr<FString>> AssetList;

	/** List view of assets that will be associate with the schema */
	TSharedPtr<SListView<TSharedPtr<FString>>> AssetListView;
};
