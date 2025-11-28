// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once
#include "Containers/Array.h"
#include "Containers/Map.h"
#include "Containers/UnrealString.h"
#include "Internationalization/Text.h"
#include "UObject/NameTypes.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SWidget.h"
#include "HomeScreenCommon.generated.h"

UENUM()
enum class EMainSectionMenu : uint8
{
	None,
	Home,
	News,
	GettingStarted,
	SampleProjects
};

UENUM()
enum class EAutoLoadProject
{
	HomeScreen UMETA(DisplayName = "Home Panel"),
	LastProject UMETA(DisplayName = "Most Recent Project"),
	MAX UMETA(Hidden)
};

/**
 * Struct containing information on the MainSections in the HomeScreen
 */
struct FHomeScreenSectionLink
{
	FString BeforeLocaleURL;
	FString AfterLocaleURL;
	FString AfterLocaleNoProjectURL;
};

using FHomeScreenSectionToLinkMap = TMap<EMainSectionMenu, FHomeScreenSectionLink>;

/**
 * Struct containing information of ResourceAndCommunity section entries in the HomeScreen
 */
struct FHomeScreenResourceCommunityEntry
{
	FString Link;
	FText DisplayName;
	FName IconBrushName;
};

/** Setting used to create the HomeScreen, if leaved empty the defaults are used instead */
struct FHomeScreenWidgetSettings
{
	FHomeScreenWidgetSettings()
		: bAlwaysShowRecentList(false)
		, RecentProjectListWidget(SNullWidget::NullWidget)
		, UnrealLogoBrush(nullptr)
	{
	}

	/** 
	 * Section x Link connection, if leaved empty it will use the UE default section x links.
	 * If at least 1 is populated it will use this instead, every missing section are skipped from being created in this case
	 */
	FHomeScreenSectionToLinkMap SectionLinks;

	/**
	 * Additional Resource entry to add to the default ones
	 */
	TArray<FHomeScreenResourceCommunityEntry> ResourcesEntries;

	/**
	 * Whether the recent project list should always be displayed without checking for their presence.
	 */
	bool bAlwaysShowRecentList;

	/**
	 * Widget displaying the recent project list.
	 */
	TSharedRef<SWidget> RecentProjectListWidget;

	/**
	 * Brush representing the icon for the Unreal Logo.
	 */
	const FSlateBrush* UnrealLogoBrush;
};
