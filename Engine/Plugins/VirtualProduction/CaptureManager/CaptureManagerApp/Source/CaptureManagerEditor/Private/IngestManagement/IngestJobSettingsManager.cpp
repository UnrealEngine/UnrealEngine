// Copyright Epic Games, Inc. All Rights Reserved.

#include "IngestJobSettingsManager.h"

namespace UE::CaptureManager
{

namespace Private
{
static TArray<TStrongObjectPtr<const UIngestJobSettingsBase>> GetIngestJobPresets()
{
	TArray<TStrongObjectPtr<const UIngestJobSettingsBase>> Presets;
	Presets.Emplace(NewObject<UDefaultJobPreset>());
	return Presets;
}
} // namespace UE::CaptureManager::Private

FIngestJobSettingsManager::FIngestJobSettingsManager() :
	Presets(Private::GetIngestJobPresets())
{
	check(!Presets.IsEmpty());

	if (!Presets.IsEmpty())
	{
		SelectedPreset = Presets[0].Get();
	}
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

TStrongObjectPtr<const UIngestJobSettingsBase> FIngestJobSettingsManager::GetSelectedPreset() const
{
	FScopeLock Lock(&CriticalSection);
	return TStrongObjectPtr<const UIngestJobSettingsBase>(SelectedPreset);
}

void FIngestJobSettingsManager::ApplyJobSpecificSettings(const FGuid& InJobGuid, const FIngestJob::FSettings& InSettings)
{
	FScopeLock Lock(&CriticalSection);

	TStrongObjectPtr<UIngestJobSettingsBase>& Object = Settings.Emplace_GetRef(DuplicateObject(SelectedPreset, nullptr));
	Object->JobGuid = InJobGuid;
	Object->AudioFileNamePrefix = InSettings.AudioSettings.FileNamePrefix;
	Object->AudioFormat = InSettings.AudioSettings.Format;
	Object->UploadHostName = InSettings.UploadHostName;
	Object->WorkingDirectory = FDirectoryPath(InSettings.WorkingDirectory);
	Object->DownloadFolder = FDirectoryPath(InSettings.DownloadFolder);
	Object->ImageFileNamePrefix = InSettings.VideoSettings.FileNamePrefix;
	Object->ImageFormat = InSettings.VideoSettings.Format;
	Object->ImagePixelFormat = InSettings.VideoSettings.ImagePixelFormat;
	Object->ImageRotation = InSettings.VideoSettings.ImageRotation;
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

TArray<TWeakObjectPtr<UIngestJobSettingsBase>> FIngestJobSettingsManager::GetSettings(const TArray<FGuid>& InJobGuids) const
{
	FScopeLock Lock(&CriticalSection);

	TArray<TWeakObjectPtr<UIngestJobSettingsBase>> JobSettings;
	JobSettings.Reserve(InJobGuids.Num());

	for (const TStrongObjectPtr<UIngestJobSettingsBase>& Entry : Settings)
	{
		if (InJobGuids.Contains(Entry->JobGuid))
		{
			JobSettings.Emplace(Entry.Get());
		}
	}

	return JobSettings;
}

} // namespace UE::CaptureManager