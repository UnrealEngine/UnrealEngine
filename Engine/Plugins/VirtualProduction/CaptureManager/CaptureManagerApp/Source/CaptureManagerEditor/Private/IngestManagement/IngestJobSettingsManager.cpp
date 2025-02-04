// Copyright Epic Games, Inc. All Rights Reserved.

#include "IngestJobSettingsManager.h"

namespace UE::CaptureManager
{

FIngestJobSettingsManager::FIngestJobSettingsManager()
{
	SelectedPreset = Presets.Emplace_GetRef(NewObject<UDefaultJobPreset>()).Get();
}

TArray<FText> FIngestJobSettingsManager::GetPresetDisplayNames() const
{
	FScopeLock Lock(&CriticalSection);

	TArray<FText> Names;
	Names.Reserve(Presets.Num());

	for (const TStrongObjectPtr<const UIngestJobSettingsBase>& Preset : Presets)
	{
		Names.Emplace(Preset->DisplayName);
	}

	return Names;
}

bool FIngestJobSettingsManager::SelectPresetByDisplayName(const FText& DisplayName)
{
	FScopeLock Lock(&CriticalSection);

	const TStrongObjectPtr<const UIngestJobSettingsBase>* Preset = Presets.FindByPredicate(
		[&DisplayName](const TStrongObjectPtr<const UIngestJobSettingsBase>& InPreset)
		{
			return InPreset && InPreset->DisplayName.CompareTo(DisplayName) == 0;
		}
	);

	if (Preset)
	{
		SelectedPreset = Preset->Get();
		return true;
	}

	return false;
}

const UIngestJobSettingsBase& FIngestJobSettingsManager::GetSelectedPreset() const
{
	FScopeLock Lock(&CriticalSection);
	check(SelectedPreset);
	return *SelectedPreset;
}

TObjectPtr<UIngestJobSettingsBase> FIngestJobSettingsManager::CreateSettingsFromSelectedPreset(const FGuid& JobGuid)
{
	FScopeLock Lock(&CriticalSection);

	TStrongObjectPtr<UIngestJobSettingsBase>& Object = Settings.Emplace_GetRef(DuplicateObject(SelectedPreset.Get(), nullptr));
	Object->JobGuid = JobGuid;
	return Object.Get();
}

int32 FIngestJobSettingsManager::RemoveSettings(const TArray<FGuid>& JobGuids)
{
	FScopeLock Lock(&CriticalSection);

	const int32 NumRemoved = Settings.RemoveAll(
		[&JobGuids](const TStrongObjectPtr<UIngestJobSettingsBase>& Entry)
		{
			return JobGuids.Contains(Entry->JobGuid);
		}
	);

	return NumRemoved;
}

TObjectPtr<UIngestJobSettingsBase> FIngestJobSettingsManager::GetSettings(const FGuid& JobGuid) const
{
	FScopeLock Lock(&CriticalSection);

	const TStrongObjectPtr<UIngestJobSettingsBase>* Found = Settings.FindByPredicate(
		[&JobGuid](const TStrongObjectPtr<const UIngestJobSettingsBase>& Entry)
		{
			return Entry->JobGuid == JobGuid;
		}
	);

	if (Found)
	{
		return Found->Get();
	}

	return nullptr;
}

} // namespace UE::CaptureManager