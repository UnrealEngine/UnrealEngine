// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Graph/MovieGraphQuickRenderSettings.h"
#include "Textures/SlateIcon.h"

struct FToolMenuContext;
class SWidget;
class SWindow;
class UToolMenu;

/** Generates the Quick Render button, options menu, and settings dialog. */
class FMoviePipelineQuickRenderMenu
{
public:
	FMoviePipelineQuickRenderMenu() = default;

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
	static void GenerateOutputMenuSection(UToolMenu* InMenu);
	static void GenerateSettingsMenuSection(UToolMenu* InMenu);

	static FSlateIcon GetIconForQuickRenderMode(EMovieGraphQuickRenderMode QuickRenderMode);

	/** Populates the QuickRenderModeSettings member with the settings for the provided mode. */
	static void InitQuickRenderModeSettingsFromMode(const EMovieGraphQuickRenderMode QuickRenderMode);

	/** Updates the variable assignments for the graph preset in the currently active mode. */
	static void UpdateVariableAssignmentsForCurrentGraph();

	// ---- UI state getters and setters ----------------------------------------------------------------------

	/** Gets the mode that the Quick Render button is currently in. */
	static EMovieGraphQuickRenderButtonMode GetQuickRenderButtonMode();

	/** Sets the mode that the Quick Render button is currently using. */
	static void SetQuickRenderButtonMode(const EMovieGraphQuickRenderButtonMode NewButtonMode);

	/** Gets the mode that Quick Render will use when starting a new render. */
	static EMovieGraphQuickRenderMode GetQuickRenderMode();

	/** Sets the mode that Quick Render will use when starting a new render. */
	static void SetQuickRenderMode(const EMovieGraphQuickRenderMode NewMode);

	/** Gets whether Quick Render should show the Settings dialog before a render starts. */
	static bool GetShouldShowSettingsBeforeRender();

	/** Sets whether Quick Render should show the Settings dialog before a render starts. */
	static void SetShouldShowSettingsBeforeRender(const bool bNewValue);

	// --------------------------------------------------------------------------------------------------------

private:
	/** The name of the section that Quick Render settings are stored in within the target ini file. */
	inline static const TCHAR* QuickRenderIniSection = TEXT("MovieRenderPipeline.QuickRender");

	/** Ini setting name for: What mode the Quick Render button is using. */
	inline static const TCHAR* QuickRenderIniSettingName_ButtonMode = TEXT("ButtonMode");

	/** Ini setting name for: The mode that Quick Render will use when a render begins. Generally dictates the level sequence and camera(s) that will be used. */
	inline static const TCHAR* QuickRenderIniSettingName_Mode = TEXT("Mode");

	/** Ini setting name for: Whether the settings dialog should be shown before a Quick Render is started. */
	inline static const TCHAR* QuickRenderIniSettingName_ShowSettingsBeforeQuickRender = TEXT("bShowSettingsBeforeQuickRender");

	/** The ID of the Quick Render toolbar that's added to the viewport toolbar. */
	inline static const FName QuickRenderToolbarId = TEXT("MovieRenderGraphQuickRender");

	/** Weak pointer to the Settings window widget. */
	inline static TWeakPtr<SWindow> WeakQuickRenderSettingsWindow;

	/** Weak pointer to the details panel within the Settings window. */
	inline static TWeakPtr<class IDetailsView> WeakDetailsPanel;

	/** The settings for the currently-active mode within Quick Render. */
	inline static TStrongObjectPtr<UMovieGraphQuickRenderModeSettings> QuickRenderModeSettings = nullptr;

	/** All of the different mode names that are available to be used. */
	inline static TArray<TSharedPtr<FName>> QuickRenderModes;

	/** The Quick Render mode that the Settings window is currently using (vs. the mode that's active in the toolbar). */
	inline static EMovieGraphQuickRenderMode SettingsWindowQuickRenderMode;
};
