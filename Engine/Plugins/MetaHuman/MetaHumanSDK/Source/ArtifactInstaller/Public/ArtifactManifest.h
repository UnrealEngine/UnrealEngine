// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "ArtifactManifest.generated.h"

/** One file to install. Its destination is a string, not an asset reference that would pull the file into the cook. */
USTRUCT(BlueprintType, MinimalAPI)
struct FArtifactManifestEntry
{
	GENERATED_BODY()

	ARTIFACTINSTALLER_API FArtifactManifestEntry();
	ARTIFACTINSTALLER_API ~FArtifactManifestEntry();
	ARTIFACTINSTALLER_API FArtifactManifestEntry(const FArtifactManifestEntry&);
	ARTIFACTINSTALLER_API FArtifactManifestEntry(FArtifactManifestEntry&&);
	ARTIFACTINSTALLER_API FArtifactManifestEntry& operator=(const FArtifactManifestEntry&);
	ARTIFACTINSTALLER_API FArtifactManifestEntry& operator=(FArtifactManifestEntry&&);

	/** ID of the item in the artifact download service. */
	UPROPERTY(EditAnywhere, Category = "Artifact")
	FString ItemId;

	/** Exact version string from the service. It is case-sensitive, not a version range. */
	UPROPERTY(EditAnywhere, Category = "Artifact")
	FString Version;

	/** Mounted content file path, for example /MyPlugin/Folder/File.ext. Include the extension if the file has one. */
	UPROPERTY(EditAnywhere, Category = "Artifact")
	FString DestinationPath;
};

/** Data asset listing the files an editor feature needs. Each entry pins the version and selects its destination mount. */
UCLASS(BlueprintType, MinimalAPI)
class UArtifactManifest : public UDataAsset
{
	GENERATED_BODY()

public:
	/** Files required by this manifest. Destinations must be unique regardless of case. */
	UPROPERTY(EditAnywhere, Category = "Artifact")
	TArray<FArtifactManifestEntry> Entries;

	/**
	 * Checks that the list has at least one entry, each entry is valid, and destinations are unique.
	 * Set bProduction to false to allow authoring placeholders. This check does not touch disk or the service.
	 */
	ARTIFACTINSTALLER_API bool Validate(TArray<FString>& OutErrors, bool bProduction = true) const;

	/**
	 * Checks that the fields are nonempty and the destination uses mounted file path syntax. With bProduction set
	 * to false, it also accepts the authoring placeholders <ITEM_ID_PENDING> and <VERSION_PENDING>.
	 */
	static ARTIFACTINSTALLER_API bool ValidateFile(const FArtifactManifestEntry& File, FString& OutError, bool bProduction = true);
};
