// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"
#include "WorldBookmarkEditorSettings.generated.h"

UCLASS(config = EditorPerProjectUserSettings, meta = (DisplayName = "World Bookmark"))
class UWorldBookmarkEditorPerProjectUserSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	UWorldBookmarkEditorPerProjectUserSettings();

	/** When enabled, the default bookmark will be applied when loading a level */
	UPROPERTY(config, EditAnywhere, Category="Default Bookmark")
	bool bEnableDefaultBookmarks;
};
