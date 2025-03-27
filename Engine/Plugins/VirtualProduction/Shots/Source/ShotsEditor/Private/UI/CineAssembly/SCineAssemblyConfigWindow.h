// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Widgets/SCompoundWidget.h"

#include "CineAssembly.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/SWindow.h"

/** Mode that configures the UI based on the intended user interactions with the Cine Assembly asset */
enum class ECineAssemblyConfigMode : uint8
{
	CreateNew,
	Edit
};

/**
 * A window for configuring the properties of a UCineAssembly asset
 */
class SCineAssemblyConfigWindow : public SWindow
{
public:
	SCineAssemblyConfigWindow() = default;

	SLATE_BEGIN_ARGS(SCineAssemblyConfigWindow) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, UCineAssembly* InCineAssembly, ECineAssemblyConfigMode InConfigMode);

	/** Whether a new asset should be created after closing this window */
	bool ShouldCreateNewAsset() { return bShouldCreateNewAsset; }

private:
	/** Creates the panel that displays the available Cine Assembly templates */
	TSharedRef<SWidget> MakeCineTemplatePanel();

	/** Creates the panel that holds the various tabs with properties of the Cine Assembly */
	TSharedRef<SWidget> MakeInfoPanel();

	/** Creates the buttons on the bottom of the window */
	TSharedRef<SWidget> MakeButtonsPanel();

	/** Creates the widget to display for the Details tab */
	TSharedRef<SWidget> MakeDetailsWidget();

	/** Creates the widget to display for the Notes tab */
	TSharedRef<SWidget> MakeNotesWidget();

	/** Cycles backwards through the available panels */
	FReply OnCreateAssetClicked();

	/** Cycles forwards through the available panels */
	FReply OnCancelClicked();

private:
	/** Switcher that controls which tab widget is currently visible */
	TSharedPtr<SWidgetSwitcher> TabSwitcher;

	/** Whether a new asset should be created after closing this window */
	bool bShouldCreateNewAsset = false;

	/** Transient object used only by this UI to configure the properties of the new asset that will get created by the Factory */
	UCineAssembly* CineAssemblyToConfigure = nullptr;

	/** Mode that configures the UI based on the intended user interactions with the Cine Assembly asset */
	ECineAssemblyConfigMode Mode = ECineAssemblyConfigMode::CreateNew;
};
