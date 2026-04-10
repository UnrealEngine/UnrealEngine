// Copyright Epic Games, Inc. All Rights Reserved.
#include "AudioInsightsSettings.h"

#if WITH_EDITOR
#include "Misc/ConfigCacheIni.h"
#include "Misc/Paths.h"
#endif // WITH_EDITOR

FString UAudioInsightsSettings::GetAudioInsightsConfigFilename()
{
#if WITH_EDITOR
	const FName ConfigName = UAudioInsightsSettings::StaticClass()->ClassConfigName;
	return FConfigCacheIni::GetDestIniFilename(*ConfigName.ToString(), nullptr, *FPaths::EngineEditorSettingsDir());
#else
	return GetConfigFilename(GetMutableDefault<UAudioInsightsSettings>());
#endif
}
