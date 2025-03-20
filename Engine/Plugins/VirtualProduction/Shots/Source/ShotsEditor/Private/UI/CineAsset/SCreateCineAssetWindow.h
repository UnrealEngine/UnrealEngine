// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Widgets/SCompoundWidget.h"

#include "CineAssetProperties.h"
#include "Widgets/Layout/SSplitter.h"
#include "Widgets/SWindow.h"

/**
 * A window for configuring the properties of new cine asset before that asset is created
 */
class SCreateCineAssetWindow : public SWindow
{
public:
	SCreateCineAssetWindow() = default;

	SLATE_BEGIN_ARGS(SCreateCineAssetWindow) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

	/** Whether a new asset should be created after closing this window */
	bool ShouldCreateNewAsset() { return bShouldCreateNewAsset; }

	/** Returns the properties needed to configure for the asset that is about to be created */
	FCineAssetProperties GetCineAssetProperties() { return CineAssetProperties; }

private:
	/** Creates the menu on the left side of the production wizard */
	TSharedRef<SWidget> MakeCineTemplatePanel();

	/** Creates the menu on the left side of the production wizard */
	TSharedRef<SWidget> MakeDetailsPanel();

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

	/** The properties needed to configure for the asset that is about to be created */
	FCineAssetProperties CineAssetProperties;
};
