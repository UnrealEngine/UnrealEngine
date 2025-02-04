// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UIngestJobSettings.h"

namespace UE::CaptureManager
{

class FIngestJobSettingsManager
{
public:
	FIngestJobSettingsManager();

	TArray<FText> GetPresetDisplayNames() const;
	bool SelectPresetByDisplayName(const FText& DisplayName);
	const UIngestJobSettingsBase& GetSelectedPreset() const;

	TObjectPtr<UIngestJobSettingsBase> CreateSettingsFromSelectedPreset(const FGuid& JobGuid);
	TObjectPtr<UIngestJobSettingsBase> GetSettings(const FGuid& JobGuid) const;
	int32 RemoveSettings(const TArray<FGuid>& JobGuids);

private:
	mutable FCriticalSection CriticalSection;
	TObjectPtr<const UIngestJobSettingsBase> SelectedPreset;
	TArray<TStrongObjectPtr<const UIngestJobSettingsBase>> Presets;
	TArray<TStrongObjectPtr<UIngestJobSettingsBase>> Settings;
};

}