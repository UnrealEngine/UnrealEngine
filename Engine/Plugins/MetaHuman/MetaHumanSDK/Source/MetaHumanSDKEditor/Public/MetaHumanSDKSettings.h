// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UObject/Object.h"

#include "MetaHumanSDKSettings.generated.h"

/**
 * Project Settings for the MetaHuman SDK
 */
UCLASS(defaultconfig, config = MetaHumanSDK, meta = (DisplayName = "MetaHuman SDK"))
class METAHUMANSDKEDITOR_API UMetaHumanSDKSettings : public UObject
{
	GENERATED_BODY()

public:
	// The URL for fetching version information and release notes
	UPROPERTY(Config)
	FString VersionServiceBaseUrl;

	// The asset path for importing Cinematic MetaHumans.
	UPROPERTY(EditAnywhere, Config, Category = "MetaHuman Import Paths", meta = (ContentDir, DisplayName = "Cinematic Characters"))
	FDirectoryPath CinematicImportPath{TEXT("/Game/MetaHumans")};

	// The asset path for importing Optimized MetaHumans.
	UPROPERTY(EditAnywhere, Config, Category = "MetaHuman Import Paths", meta = (ContentDir, DisplayName = "Optimized Characters"))
	FDirectoryPath OptimizedImportPath{TEXT("/Game/MetaHumans")};

	// The asset path for finding MetaHuman Character Assets for Packaging.
	UPROPERTY(EditAnywhere, Config, Category = "MetaHuman Packaging Paths", meta = (ContentDir, DisplayName = "Characters"))
	FDirectoryPath CharacterPackagingPath{TEXT("/Game/Characters")};

	// The asset path for finding MetaHuman Clothing Assets for Packaging.
	UPROPERTY(EditAnywhere, Config, Category = "MetaHuman Packaging Paths", meta = (ContentDir, DisplayName = "Clothing"))
	FDirectoryPath ClothingPackagingPath{TEXT("/Game/Clothing")};

	// The asset path for finding MetaHuman Groom Assets for Packaging.
	UPROPERTY(EditAnywhere, Config, Category = "MetaHuman Packaging Paths", meta = (ContentDir, DisplayName = "Grooms"))
	FDirectoryPath GroomPackagingPath{TEXT("/Game/Grooms")};
};
