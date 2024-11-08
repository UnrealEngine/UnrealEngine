// Copyright Epic Games, Inc. All Rights Reserved.

#include "WorldBookmark/Browser/Columns.h"

#include "Internationalization/Internationalization.h"

#define LOCTEXT_NAMESPACE "WorldBookmarkBrowser"

namespace WorldBookmarkBrowserColumn
{
	const FColumnDefinition Favorite =
	{
		TEXT("Favorite"),
		LOCTEXT("Column_Favorite_Text", "Favorite"),
		LOCTEXT("Column_Favorite_Tooltip", "Favorite")
	};

	const FColumnDefinition RecentlyUsed =
	{
		TEXT("RecentlyUsed"),
		LOCTEXT("Column_RecentlyUsed_Text", "Recently Used"),
		LOCTEXT("Column_RecentlyUsed_Tooltip", "Recently Used")
	};

	const FColumnDefinition Label =
	{
		TEXT("Label"),
		LOCTEXT("Column_Label_Text", "Name"),
		LOCTEXT("Column_Label_Tooltip", "World Bookmark name")
	};

	const FColumnDefinition World =
	{
		TEXT("World"),
		LOCTEXT("Column_World_Text", "World"),
		LOCTEXT("Column_World_Tooltip", "World Name")
	};

	const TArray<FName> DefaultHiddenColumns = { World.Id };
}

#undef LOCTEXT_NAMESPACE
