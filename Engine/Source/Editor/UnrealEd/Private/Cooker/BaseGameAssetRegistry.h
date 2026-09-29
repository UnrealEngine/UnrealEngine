// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AssetRegistry/AssetRegistryState.h"
#include "Async/Mutex.h"
#include "Containers/Array.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "Cooker/CookTypes.h"
#include "HAL/Event.h"
#include "Templates/RefCounting.h"
#include "Templates/UniquePtr.h"
#include "UObject/NameTypes.h"

class UCookOnTheFlyServer;

namespace UE::Cook
{

/** Return the leaf filename of the AssetRegistry.bin file written by the cooker. */
const FString& GetAssetRegistryFilename();

class FBaseGameAssetRegistry : public FRefCountedObject
{
public:

	/**
	 * Returns the root path under which to look for DevelopmentAssetRegistry for the given Release version.
	 * Considers commandline arguments that override the release root location.
	 */
	static FString GetBasedOnReleaseVersionAssetRegistryPath(const FString& ReleaseVersion,
		const FString& PlatformName);
	/**
	 * Returns the root path under which to store the created DevelopmentAssetRegistry for the given Release
	 * version. Considers commandline arguments that override the release root location.
	 */
	static FString GetCreateReleaseVersionAssetRegistryPath(const FString& ReleaseVersion,
		const FString& PlatformName);

private:
	/**
	 * Returns the root path under which to find or store DevelopmentAssetRegistry for the given Release
	 * version, with optional override location from commandline.
	 */
	static FString GetReleaseVersionAssetRegistryPath(const FString& ReleaseVersion, const FString& PlatformName,
		const FString& RootOverride);
};

} // namespace UE::Cook
