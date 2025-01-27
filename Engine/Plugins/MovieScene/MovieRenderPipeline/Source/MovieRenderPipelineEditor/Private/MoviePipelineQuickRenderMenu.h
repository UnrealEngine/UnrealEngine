// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Graph/MovieGraphQuickRenderSettings.h"

struct FToolMenuContext;
class SWidget;
class SWindow;
class UToolMenu;

/** Generates the Quick Render button, options menu, and settings dialog. */
class FMoviePipelineQuickRenderMenu
{
public:
	FMoviePipelineQuickRenderMenu() = default;

	/** Determines if the Quick Render button should be visible. */
	static bool IsVisible();

	/** Adds the Quick Render button to the specified tool menu. */
	static void AddQuickRenderButtonToToolMenu(UToolMenu* InMenu);

	/** Removes the Quick Render button from the specified tool menu. */
	static void RemoveQuickRenderButtonToolMenu(UToolMenu* InMenu);

private:
	static void LoadQuickRenderSettings();
	
	static void QuickRenderButtonPressed();
	
	static TSharedRef<SWidget> GenerateQuickRenderOptionsMenu();
	static void OpenQuickRenderSettingsWindow(const FToolMenuContext& InToolMenuContext);
	static TSharedRef<SWidget> GenerateQuickRenderSettingsWindowToolbar();

	static void GenerateModesMenuSection(UToolMenu* InMenu);
	static void GenerateQuickRenderMenuSection(UToolMenu* InMenu);
	static void GenerateQuickRenderConfigurationMenuSection(UToolMenu* InMenu);
	static void GenerateCreateMenuSection(UToolMenu* InMenu);
	static void GenerateSettingsMenuSection(UToolMenu* InMenu);

private:
	inline static const FName QuickRenderToolbarId = TEXT("MovieRenderGraphQuickRender");
	inline static TWeakPtr<SWindow> WeakQuickRenderSettingsWindow;

	inline static TStrongObjectPtr<UMovieGraphQuickRenderSettings> QuickRenderSettings = nullptr;

	inline static TArray<TSharedPtr<FName>> QuickRenderSettingsCategories;
};
