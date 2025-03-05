// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Widgets/SCompoundWidget.h"

class SDockTab;
class SWindow;
class FTabManager;
class FSpawnTabArgs;

class SSlateGallery : public SCompoundWidget
{
public:

	SLATE_BEGIN_ARGS(SSlateGallery) { }
	SLATE_END_ARGS()
	
	void Construct(const FArguments& InArgs, const TSharedRef<SDockTab>& ConstructUnderMajorTab, const TSharedPtr<SWindow>& ConstructUnderWindow);

private:

	void RegisterTabSpawners();
	TSharedRef<SDockTab> SpawnColorsTab(const FSpawnTabArgs& Args);
	TSharedRef<SDockTab> SpawnIconsTab(const FSpawnTabArgs& Args);
	TSharedRef<SDockTab> SpawnFontsTab(const FSpawnTabArgs& Args);
	TSharedRef<SDockTab> SpawnButtonsTab(const FSpawnTabArgs& Args);
	TSharedRef<SDockTab> SpawnCheckboxesTab(const FSpawnTabArgs& Args);

private:

	// Holds the tab manager that manages the front-end's tabs.
	TSharedPtr<FTabManager> TabManager;
};