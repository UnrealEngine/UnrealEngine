// Copyright Epic Games, Inc. All Rights Reserved.

#include "WorldBookmarkBrowserSettings.h"

TObjectPtr<UWorldBookmarkBrowserSettings> UWorldBookmarkBrowserSettings::Instance = nullptr;

UWorldBookmarkBrowserSettings& UWorldBookmarkBrowserSettings::Get()
{
	if (!Instance)
	{
		Instance = NewObject<UWorldBookmarkBrowserSettings>();
		Instance->LoadEditorConfig();
		Instance->AddToRoot();
	}

	return *Instance;
}

void UWorldBookmarkBrowserSettings::ApplySettingsChanges()
{
	SaveEditorConfig();
	OnSettingsChangedDelegate.Broadcast();
}

UWorldBookmarkBrowserSettings::FWorldBookmarkBrowserSettingChanged& UWorldBookmarkBrowserSettings::OnSettingsChanged()
{
	UWorldBookmarkBrowserSettings& Settings = Get();
	return Settings.OnSettingsChangedDelegate;
}

bool UWorldBookmarkBrowserSettings::GetShowOnlyBookmarksForCurrentWorld()
{
	return Get().bShowOnlyBookmarksForCurrentWorld;
}

void UWorldBookmarkBrowserSettings::ToggleShowOnlyBookmarksForCurrentWorld()
{
	UWorldBookmarkBrowserSettings& Settings = Get();
	Settings.bShowOnlyBookmarksForCurrentWorld = !Settings.bShowOnlyBookmarksForCurrentWorld;
	Settings.ApplySettingsChanges();
}

bool UWorldBookmarkBrowserSettings::GetShowOnlyUncontrolledBookmarks()
{
	return Get().bShowOnlyUncontrolledBookmarks;
}

void UWorldBookmarkBrowserSettings::ToggleShowOnlyUncontrolledBookmarks()
{
	UWorldBookmarkBrowserSettings& Settings = Get();
	Settings.bShowOnlyUncontrolledBookmarks = !Settings.bShowOnlyUncontrolledBookmarks;
	Settings.ApplySettingsChanges();
}

bool UWorldBookmarkBrowserSettings::GetShowOnlyFavoriteBookmarks()
{
	return Get().bShowOnlyFavoriteBookmarks;
}

void UWorldBookmarkBrowserSettings::ToggleShowOnlyFavoriteBookmarks()
{
	UWorldBookmarkBrowserSettings& Settings = Get();
	Settings.bShowOnlyFavoriteBookmarks = !Settings.bShowOnlyFavoriteBookmarks;
	Settings.ApplySettingsChanges();
}

bool UWorldBookmarkBrowserSettings::GetShowOnlyLastRecentlyUsedBookmarks()
{
	return Get().bShowOnlyLastRecentlyUsedBookmarks;
}

void UWorldBookmarkBrowserSettings::ToggleShowOnlyLastRecentlyUsedBookmarks()
{
	UWorldBookmarkBrowserSettings& Settings = Get();
	Settings.bShowOnlyLastRecentlyUsedBookmarks = !Settings.bShowOnlyLastRecentlyUsedBookmarks;
	Settings.ApplySettingsChanges();
}

int32 UWorldBookmarkBrowserSettings::GetMaxLastRecentlyUsedItems()
{
	return Get().MaxLastRecentlyUsedItems;
}

void UWorldBookmarkBrowserSettings::SetMaxLastRecentlyUsedItems(int32 InMaxLastRecentlyUsedItems)
{
	UWorldBookmarkBrowserSettings& Settings = Get();
	if (Settings.MaxLastRecentlyUsedItems != InMaxLastRecentlyUsedItems)
	{
		Settings.MaxLastRecentlyUsedItems = InMaxLastRecentlyUsedItems;
		Settings.ApplySettingsChanges();
	}
}