// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Widgets/SWindow.h"

#include "CineAssemblySchema.h"
#include "Widgets/Layout/SWidgetSwitcher.h"

/** Mode that configures the UI based on the intended user interactions with the Cine Assembly Schema asset */
enum class ESchemaConfigMode : uint8
{
	CreateNew,
	Edit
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

	/** Closes the window and indicates that a new asset should be created by the asset factory */
	FReply OnCreateAssetClicked();

	/** Closes the window and indicates that no assets should be created by the asset factory */
	FReply OnCancelClicked();

	/** Callback when one of the properties of the schema being configured changes */
	void OnSchemaPropertiesChanged(const FPropertyChangedEvent& PropertyChangedEvent);

	/** Callback when this window is about to be closed */
	void OnSchemaWindowClosed(const TSharedRef<SWindow>& InWindow);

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
};
