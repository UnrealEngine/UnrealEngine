// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "Templates/SharedPointer.h"
#include "Textures/SlateIcon.h"

class SWidget;

FSlateIcon GetFavoriteWorldBookmarkIcon(bool bIsFavorite);
FSlateIcon GetRecentlyUsedWorldBookmarkIcon();
TSharedRef<SWidget> CreateIconWidget(const FSlateIcon& SlateIcon);
