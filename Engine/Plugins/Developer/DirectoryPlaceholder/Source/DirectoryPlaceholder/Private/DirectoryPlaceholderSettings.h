// Copyright Epic Games, Inc. All Rights Reserved.
#pragma  once

#include "Engine/DeveloperSettings.h"

#include "DirectoryPlaceholderSettings.generated.h"


/**
 * Directory Placeholder Settings
 */
UCLASS(config = EditorPerProjectUserSettings)
class UDirectoryPlaceholderSettings : public UDeveloperSettings
{
	GENERATED_BODY()

public:
	UDirectoryPlaceholderSettings() = default;

	/** If enabled, Directory Placeholder assets will be automatically created in new folders, and automatically deleted from folders being deleted */
	UPROPERTY(Config, EditAnywhere, Category = "Default")
	bool bAutomaticallyCreatePlaceholders = true;

	/** 
	 * Directory Placeholder assets will not be automatically created in new folders under any of the paths in this list.
	 * Use content browser paths, such as "/Game/MyFolder/" or "/MyPlugin/MyFolder/".
	 */
	UPROPERTY(Config, EditAnywhere, Category = "Default")
	TArray<FString> ExcludePaths;
};
