// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Containers/UnrealString.h"
#include "UObject/NameTypes.h"

namespace UE::ToolsetRegistry
{
	inline constexpr const TCHAR* SeedPackageName = TEXT("/ToolsetRegistry/ToolsetManifestSeed");
	inline constexpr const TCHAR* GeneratedManifestName = TEXT("ToolsetManifest");

	inline FString GetCookedManifestObjectPath(FName PluginName)
	{
		return FString::Printf(TEXT("%s/_Generated_/%s.%s"),
			SeedPackageName, *PluginName.ToString(), GeneratedManifestName);
	}
}
