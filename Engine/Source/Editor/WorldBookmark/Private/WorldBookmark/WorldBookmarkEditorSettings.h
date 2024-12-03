// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Delegates/Delegate.h"
#include "Engine/DeveloperSettings.h"
#include "WorldBookmark/WorldBookmark.h"
#include "WorldBookmarkEditorSettings.generated.h"


UCLASS(config = Editor, DefaultConfig, meta = (DisplayName = "World Bookmark"))
class UWorldBookmarkEditorSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	DECLARE_MULTICAST_DELEGATE(UWorldBookmarkEditorSettingsChanged)

	static FOnSettingsChanged& OnSettingsChanged();

	static const FWorldBookmarkCategory& GetCategory(const FGuid& InCategoryGuid);
	static void AddCategory(const FWorldBookmarkCategory& InCategory);

	static const TArray<FWorldBookmarkCategory>& GetCategories();

protected:
	virtual void PostEditChangeProperty(struct FPropertyChangedEvent& PropertyChangedEvent) override;

private:
	UPROPERTY(config, EditAnywhere, Category = "Bookmark Categories", meta=(NoElementDuplicate, EditFixedOrder))
	TArray<FWorldBookmarkCategory> Categories;
};


UCLASS(config = EditorPerProjectUserSettings, meta = (DisplayName = "World Bookmark"))
class UWorldBookmarkEditorPerProjectUserSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	UWorldBookmarkEditorPerProjectUserSettings();

	/** When enabled, the default bookmark will be applied when loading a level */
	UPROPERTY(config, EditAnywhere, Category="Default Level Bookmark")
	bool bEnableDefaultBookmarks;
};
