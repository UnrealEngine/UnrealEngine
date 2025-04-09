// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "UIngestJobSettings.h"

#include "IngestJob.h"

namespace UE::CaptureManager
{

class FIngestJobSettingsManager
{
public:
	FIngestJobSettingsManager();

	TArray<FText> GetPresetDisplayNames() const;
	bool SelectPresetByDisplayName(const FText& DisplayName);

	TStrongObjectPtr<const UIngestJobSettingsBase> GetSelectedPreset() const;
	void ApplyJobSpecificSettings(const FGuid& InJobGuid, const FIngestJob::FSettings& InSettings);
	TArray<TWeakObjectPtr<UIngestJobSettingsBase>> GetSettings(const TArray<FGuid>& InJobGuids) const;

	int32 RemoveSettings(const TArray<FGuid>& InJobGuids);

private:
	mutable FCriticalSection CriticalSection;
	const UIngestJobSettingsBase* SelectedPreset = nullptr;
	const TArray<TStrongObjectPtr<const UIngestJobSettingsBase>> Presets;
	TArray<TStrongObjectPtr<UIngestJobSettingsBase>> Settings;
};
}