// Copyright Epic Games, Inc. All Rights Reserved.

#include "AIAssistantCurrentConfig.h"

#include "CoreGlobals.h"
#include "Misc/ConfigCacheIni.h"

#include "AIAssistantConfig.h"

namespace UE::AIAssistant
{
	FCurrentConfig::FCurrentConfig(const FString& EditorIniFilename)
	{
		GConfig->GetBool(TEXT("AIAssistant"), TEXT("bIsEnabled"), bIsEnabled, EditorIniFilename);
	}

	// Load or reload the static configuration.
	TSharedPtr<const FConfig> FCurrentConfig::Load()
	{
		auto LoadedConfig = MakeShared<const FConfig>(FConfig::Load());
		Config = LoadedConfig;
		return LoadedConfig;
	}

	// Get the currently loaded configuration.
	TSharedPtr<const FConfig> FCurrentConfig::GetOrLoad()
	{
		auto LoadedConfig = Config;
		if (LoadedConfig) return LoadedConfig;
		return Load();
	}
}