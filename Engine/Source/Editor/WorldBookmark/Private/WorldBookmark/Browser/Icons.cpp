// Copyright Epic Games, Inc. All Rights Reserved.

#include "WorldBookmark/Browser/Icons.h"

#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBox.h"
#include "WorldBookmark/WorldBookmarkStyle.h"

FSlateIcon GetFavoriteWorldBookmarkIcon(bool bIsFavorite)
{
	const FName FavoriteIconName = bIsFavorite ? "WorldBookmark.IsFavorite" : "WorldBookmark.IsNotFavorite";
	return FSlateIcon(FWorldBookmarkStyle::Get().GetStyleSetName(), FavoriteIconName);
}

FSlateIcon GetRecentlyUsedWorldBookmarkIcon()
{
	const FName RecentlyUsedIconName = "WorldBookmark.RecentlyUsed";
	return FSlateIcon(FWorldBookmarkStyle::Get().GetStyleSetName(), RecentlyUsedIconName);
}

TSharedRef<SWidget> CreateIconWidget(const FSlateIcon& SlateIcon)
{
	return SNew(SBox)
		.Padding(2.0f)
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Center)
		[
			SNew(SImage)
				.DesiredSizeOverride(FVector2D(20, 20))
				.ColorAndOpacity(FSlateColor::UseForeground())
				.Image(SlateIcon.GetIcon())
		];
}
