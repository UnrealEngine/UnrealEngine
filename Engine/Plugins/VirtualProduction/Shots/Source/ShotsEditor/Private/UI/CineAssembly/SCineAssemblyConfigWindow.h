// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Widgets/SCompoundWidget.h"

#include "CineAssembly.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/SWindow.h"

/**
 * A window for configuring the properties of a UCineAssembly asset
 */
class SCineAssemblyConfigWindow : public SWindow
{
public:
	SCineAssemblyConfigWindow() = default;

	SLATE_BEGIN_ARGS(SCineAssemblyConfigWindow) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs, UCineAssembly* InCineAssembly);

	/** Whether a new asset should be created after closing this window */
	bool ShouldCreateNewAsset() { return bShouldCreateNewAsset; }

private:
	/** Creates the menu on the left side of the production wizard */
	TSharedRef<SWidget> MakeCineTemplatePanel();

	/** Creates the menu on the left side of the production wizard */
	void MakeDetailsPanel();

	/** Creates the buttons on the bottom of the production wizard */
	TSharedRef<SWidget> MakeButtonsPanel();

	/** Cycles backwards through the available panels */
	FReply OnCreateAssetClicked();

	/** Cycles forwards through the available panels */
	FReply OnCancelClicked();

private:
	/** Slots for the content panels */
	SSplitter::FSlot* CineTemplatePanelSlot = nullptr;
	SSplitter::FSlot* DetailsPanelSlot = nullptr;

	/** Whether a new asset should be created after closing this window */
	bool bShouldCreateNewAsset = false;

	/** Transient object used only by this UI to configure the properties of the new asset that will get created by the Factory */
	UCineAssembly* CineAssemblyToConfigure = nullptr;
};
