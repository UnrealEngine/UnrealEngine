// Copyright Epic Games, Inc. All Rights Reserved.
#include "WorldBookmark/WorldBookmarkCommands.h"
#include "WorldBookmark/WorldBookmarkStyle.h"

#define LOCTEXT_NAMESPACE "WorldBookmarkCommands"

FWorldBookmarkCommands::FWorldBookmarkCommands()
	: TCommands<FWorldBookmarkCommands>
	(
		"WorldBookmark",
		LOCTEXT("WorldBookmark", "World Bookmark"),
		NAME_None,
		FWorldBookmarkStyle::Get().GetStyleSetName()
	)
{}

void FWorldBookmarkCommands::RegisterCommands()
{
	UI_COMMAND(LoadBookmark, "Load Bookmark", "Load this bookmark and apply it's state to the world.", EUserInterfaceActionType::Button, FInputChord());
	UI_COMMAND(UpdateBookmark, "Update Bookmark", "Update this bookmark using the current state of the world.", EUserInterfaceActionType::Button, FInputChord());
	UI_COMMAND(AddToFavorite, "Add to Favorite", "Add this bookmark to your favorites.", EUserInterfaceActionType::Button, FInputChord());
	UI_COMMAND(RemoveFromFavorite, "Remove from Favorite", "Remove this bookmark from your favorites.", EUserInterfaceActionType::Button, FInputChord());
}

#undef LOCTEXT_NAMESPACE
