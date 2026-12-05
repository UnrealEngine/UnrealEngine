// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Delegates/Delegate.h"
#include "Containers/UnrealString.h"
#include "UObject/NameTypes.h"
#include "UObject/Object.h"
#include "UObject/ObjectMacros.h"

#include "NavigableContentViewSettings.generated.h"

/** The saved settings of one view type of SNavigableContentView */
USTRUCT()
struct FNavigableContentViewTypeSettings
{
	GENERATED_BODY()

	/** An EThumbnailSize */
	UPROPERTY()
	int32 ThumbnailSize = 0;

	/** The names of the hidden columns of the List or the Column view */
	UPROPERTY()
	TArray<FName> HiddenColumnNames;
};

/** The saved settings of one SNavigableContentView */
USTRUCT()
struct FNavigableContentViewSavedSettings
{
	GENERATED_BODY()

	/** The version of these settings when they were saved. The view reads only the settings of the current version */
	static constexpr int32 CurrentVersion = 1;

	/** 0 for settings saved with no version */
	UPROPERTY()
	int32 Version = 0;

	/** An EAssetViewType::Type */
	UPROPERTY()
	int32 ViewType = 0;

	/** The settings of each view type, by EAssetViewType::Type */
	UPROPERTY()
	TMap<int32, FNavigableContentViewTypeSettings> ViewTypes;

	UPROPERTY()
	float ZoomScale = 0.f;

	/** The direction of the Sort button of the Grid view */
	UPROPERTY()
	bool bSortGridDescending = false;

	/** The settings of the Show section of the Settings menu */
	UPROPERTY()
	bool bShowFolders = true;

	UPROPERTY()
	bool bShowFavorites = true;

	UPROPERTY()
	bool bShowSourcesPanel = true;

	UPROPERTY()
	bool bShowAllFolder = false;

	/** The state of the areas of the sources panel, and their shares of the panel */
	UPROPERTY()
	bool bTreeAreaExpanded = true;

	UPROPERTY()
	bool bFavoritesAreaExpanded = true;

	UPROPERTY()
	float TreeAreaSize = 0.8f;

	UPROPERTY()
	float FavoritesAreaSize = 0.2f;

	/** The queries of the badges of the search box, in their order, such as "type:mesh" or "not(type:mesh)" */
	UPROPERTY()
	TArray<FString> SearchQueries;

	/** The queries of SearchQueries of the badges which are off */
	UPROPERTY()
	TArray<FString> InactiveSearchQueries;

	/** The paths of the current folders, the current row first, which the next view goes to */
	UPROPERTY()
	TArray<FString> CurrentFolderPaths;
};

/** The favorites of one content source in the order of the user */
USTRUCT()
struct FNavigableContentViewFavorites
{
	GENERATED_BODY()

	/** The paths of the favorites in the view, with a '/' at the end for a folder */
	UPROPERTY()
	TArray<FString> PathKeys;
};

/** The saved settings of each SNavigableContentView, in the per-project settings of the user, as UContentBrowserFavoriteProjectSettings */
UCLASS(Config = EditorPerProjectUserSettings)
class UNavigableContentViewSettings : public UObject
{
	GENERATED_BODY()

public:
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnFavoritesChanged, FName /* ContentSourceName */);

	/** Returns the class default object, which the engine loads from the per-project settings of the user. A change reaches the file only on SaveConfig */
	static UNavigableContentViewSettings* Get();

	/** The settings of each view, by the SettingsName of the view */
	UPROPERTY(Config)
	TMap<FName, FNavigableContentViewSavedSettings> Views;

	/** The favorites of each content source, by the name of the content source, for every view */
	UPROPERTY(Config)
	TMap<FName, FNavigableContentViewFavorites> Favorites;

	/** Broadcasts the name of the content source of Favorites after a change of its favorites or of their order */
	FOnFavoritesChanged OnFavoritesChanged;
};
