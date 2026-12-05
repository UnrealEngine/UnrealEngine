// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Containers/Map.h"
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
	bool bShowSourcesPanel = true;

	UPROPERTY()
	bool bShowAllFolder = false;

	/** The state of the tree area of the sources panel */
	UPROPERTY()
	bool bTreeAreaExpanded = true;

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

/** The saved settings of each SNavigableContentView, in the per-project settings of the user, as UContentBrowserFavoriteProjectSettings */
UCLASS(Config = EditorPerProjectUserSettings)
class UNavigableContentViewSettings : public UObject
{
	GENERATED_BODY()

public:
	/** Returns the class default object, which the engine loads from the per-project settings of the user. A change reaches the file only on SaveConfig */
	static UNavigableContentViewSettings* Get();

	/** The settings of each view, by the SettingsName of the view */
	UPROPERTY(Config)
	TMap<FName, FNavigableContentViewSavedSettings> Views;
};
