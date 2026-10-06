// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Misc/EnumClassFlags.h"

class FAssetRegistryState;
class FCookedPackageStore;
class FString;
namespace UE::Cook { class FCookMetadataState; }

enum class ECookMetadataFiles
{
	None = 0,
	AssetRegistry = 1,
	CookMetadata = 2,
	All = 4
};
ENUM_CLASS_FLAGS(ECookMetadataFiles);

/**
 * Search InCookedDir for the Metadata folder that contains the DevelopmentAssetRegistry.
 * If not found, search also in InPackageStore's zenserver project info if non-null and it has a zen client.
 * Returns empty if not found.
 */
FString FindMetadataFilesDir(FCookedPackageStore* InPackageStore, const FString& InCookedDir);

ECookMetadataFiles FindAndLoadMetadataFiles(
	FCookedPackageStore* InPackageStore,
	const FString& InCookedDir, ECookMetadataFiles InRequiredFiles, 
	FAssetRegistryState& OutAssetRegistry, FString* OutAssetRegistryFileName /*optional, set on success*/,
	UE::Cook::FCookMetadataState* OutCookMetadata, FString* OutCookMetadataFileName /*optional, set on success or need*/);
