// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "UObject/NameTypes.h"

namespace UE::ToolsetRegistry
{
	inline constexpr const TCHAR* SeedAssetName = TEXT("ToolsetManifestSeed");
	inline constexpr const TCHAR* GeneratedManifestName = TEXT("ToolsetManifest");

	inline FString GetSeedPackageName(FName PluginName)
	{
		return FString::Printf(TEXT("/%s/%s"), *PluginName.ToString(), SeedAssetName);
	}

	inline FString GetCookedManifestObjectPath(FName PluginName)
	{
		return FString::Printf(TEXT("%s/_Generated_/%s.%s"),
			*GetSeedPackageName(PluginName), GeneratedManifestName, GeneratedManifestName);
	}
}
