// Copyright Epic Games, Inc. All Rights Reserved.

#include "Providers/SubmixAssetProvider.h"

#if WITH_EDITOR
#include "IAudioInsightsModule.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AudioDeviceManager.h"
#include "AudioMixerDevice.h"
#include "Sound/SoundSubmix.h"

namespace UE::Audio::Insights
{
	FSubmixAssetProvider::FSubmixAssetProvider()
	{
		FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry");

		AssetRegistryModule.Get().OnAssetAdded().AddRaw(this, &FSubmixAssetProvider::OnAssetAdded);
		AssetRegistryModule.Get().OnAssetRemoved().AddRaw(this, &FSubmixAssetProvider::OnAssetRemoved);
		AssetRegistryModule.Get().OnFilesLoaded().AddRaw(this, &FSubmixAssetProvider::OnFilesLoaded);

		FAudioDeviceManagerDelegates::OnAudioDeviceCreated.AddRaw(this, &FSubmixAssetProvider::OnActiveAudioDeviceChanged);
		FAudioDeviceManagerDelegates::OnAudioDeviceDestroyed.AddRaw(this, &FSubmixAssetProvider::OnActiveAudioDeviceChanged);

		FTraceAuxiliary::OnTraceStarted.AddRaw(this, &FSubmixAssetProvider::OnTraceStarted);
	}

	FSubmixAssetProvider::~FSubmixAssetProvider()
	{
		if (FAssetRegistryModule* AssetRegistryModule = FModuleManager::GetModulePtr<FAssetRegistryModule>("AssetRegistry"))
		{
			AssetRegistryModule->Get().OnAssetAdded().RemoveAll(this);
			AssetRegistryModule->Get().OnAssetRemoved().RemoveAll(this);
			AssetRegistryModule->Get().OnFilesLoaded().RemoveAll(this);
		}

		FAudioDeviceManagerDelegates::OnAudioDeviceCreated.RemoveAll(this);
		FAudioDeviceManagerDelegates::OnAudioDeviceDestroyed.RemoveAll(this);

		FTraceAuxiliary::OnTraceStarted.RemoveAll(this);
	}

	void FSubmixAssetProvider::OnAssetAdded(const FAssetData& InAssetData)
	{
		if (bAreFilesLoaded && InAssetData.AssetClassPath == FTopLevelAssetPath(USoundSubmix::StaticClass()))
		{
			constexpr bool bShouldNotify = true;
			AddSubmixAsset(InAssetData, bShouldNotify);
		}
	}

	void FSubmixAssetProvider::OnAssetRemoved(const FAssetData& InAssetData)
	{
		if (InAssetData.AssetClassPath == FTopLevelAssetPath(USoundSubmix::StaticClass()))
		{
			RemoveSubmixAsset(InAssetData);
		}
	}

	void FSubmixAssetProvider::OnFilesLoaded()
	{
		bAreFilesLoaded = true;
		UpdateSubmixAssetNames();
	}

	void FSubmixAssetProvider::OnActiveAudioDeviceChanged(::Audio::FDeviceId InDeviceId)
	{
		UpdateSubmixAssetNames();
	}

	void FSubmixAssetProvider::OnTraceStarted(FTraceAuxiliary::EConnectionType TraceType, const FString& TraceDestination)
	{
		UpdateSubmixAssetNames();
	}

	void FSubmixAssetProvider::RequestEntriesUpdate()
	{
		UpdateSubmixAssetNames();
	}
	
	void FSubmixAssetProvider::AddSubmixAsset(const FAssetData& InAssetData, const bool bInShouldNotify)
	{
		const bool bIsSubmixEntryAlreadAdded = SubmixAssetEntries.ContainsByPredicate(
			[AssetName = InAssetData.GetObjectPathString()](const TSharedPtr<FSubmixDashboardEntry>& SubmixDashboardEntry)
			{
				return SubmixDashboardEntry->Name == AssetName;
			});

		if (!bIsSubmixEntryAlreadAdded)
		{
			const IAudioInsightsModule& AudioInsightsModule = IAudioInsightsModule::GetEditorChecked();
			const ::Audio::FDeviceId AudioDeviceId = AudioInsightsModule.GetDeviceId();

			TSharedPtr<FSubmixDashboardEntry>& SubmixDashboardEntry = SubmixAssetEntries.Add_GetRef(MakeShared<FSubmixDashboardEntry>());
			SubmixDashboardEntry->Timestamp = FPlatformTime::Seconds() - GStartTime;
			SubmixDashboardEntry->SubmixId  = GetTypeHash(InAssetData.GetObjectPathString());
			SubmixDashboardEntry->Name      = InAssetData.GetObjectPathString();

			if (const FAudioDeviceManager* AudioDeviceManager = FAudioDeviceManager::Get())
			{
				if (const ::Audio::FMixerDevice* MixerDevice = static_cast<const ::Audio::FMixerDevice*>(AudioDeviceManager->GetAudioDeviceRaw(AudioDeviceId)))
				{
					SubmixDashboardEntry->AudioMeterInfo->NumChannels = MixerDevice->GetNumDeviceChannels();
				}
			}

			if (bInShouldNotify)
			{
				OnSubmixAssetAdded.ExecuteIfBound(SubmixDashboardEntry);
			}
		}
	}

	void FSubmixAssetProvider::RemoveSubmixAsset(const FAssetData& InAssetData)
	{
		const TSharedPtr<FSubmixDashboardEntry>* FoundSubmixDashboardEntry = SubmixAssetEntries.FindByPredicate(
			[AssetName = InAssetData.GetObjectPathString()](const TSharedPtr<FSubmixDashboardEntry>& InSubmixDashboardEntry)
			{
				return InSubmixDashboardEntry->Name == AssetName;
			});

		if (FoundSubmixDashboardEntry)
		{
			const TSharedPtr<FSubmixDashboardEntry> SubmixDashboardEntry = *FoundSubmixDashboardEntry;

			if (SubmixDashboardEntry.IsValid())
			{
				const uint32 SubmixId = SubmixDashboardEntry->SubmixId;

				SubmixAssetEntries.Remove(SubmixDashboardEntry);

				OnSubmixAssetRemoved.ExecuteIfBound(SubmixId);
			}
		}
	}

	void FSubmixAssetProvider::UpdateSubmixAssetNames()
	{
		// Get all USoundSubmix assets
		TArray<FAssetData> AssetDataArray;

		FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry");
		AssetRegistryModule.Get().GetAssetsByClass(FTopLevelAssetPath(USoundSubmix::StaticClass()), AssetDataArray);

		// Build SubmixAssetEntries
		SubmixAssetEntries.Reset();

		constexpr bool bShouldNotify = false;
		for (const FAssetData& AssetData : AssetDataArray)
		{
			AddSubmixAsset(AssetData, bShouldNotify);
		}

		SubmixAssetEntries.Sort([](const TSharedPtr<FSubmixDashboardEntry>& A, const TSharedPtr<FSubmixDashboardEntry>& B)
		{
			return A->GetDisplayName().CompareToCaseIgnored(B->GetDisplayName()) < 0;
		});

		OnSubmixAssetListUpdated.ExecuteIfBound(SubmixAssetEntries);
	}
} // namespace UE::Audio::Insights

#endif // WITH_EDITOR
