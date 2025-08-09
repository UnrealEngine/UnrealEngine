// Copyright Epic Games, Inc. All Rights Reserved.

#include "Providers/AudioBusAssetProvider.h"

#if WITH_EDITOR
#include "IAudioInsightsModule.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AudioDeviceManager.h"
#include "AudioMixerDevice.h"
#include "Sound/AudioBus.h"

namespace UE::Audio::Insights
{
	FAudioBusAssetProvider::FAudioBusAssetProvider()
	{
		FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry");

		AssetRegistryModule.Get().OnAssetAdded().AddRaw(this, &FAudioBusAssetProvider::OnAssetAdded);
		AssetRegistryModule.Get().OnAssetRemoved().AddRaw(this, &FAudioBusAssetProvider::OnAssetRemoved);
		AssetRegistryModule.Get().OnFilesLoaded().AddRaw(this, &FAudioBusAssetProvider::OnFilesLoaded);

		FAudioDeviceManagerDelegates::OnAudioDeviceCreated.AddRaw(this, &FAudioBusAssetProvider::OnActiveAudioDeviceChanged);
		FAudioDeviceManagerDelegates::OnAudioDeviceDestroyed.AddRaw(this, &FAudioBusAssetProvider::OnActiveAudioDeviceChanged);

		FTraceAuxiliary::OnTraceStarted.AddRaw(this, &FAudioBusAssetProvider::OnTraceStarted);
	}

	FAudioBusAssetProvider::~FAudioBusAssetProvider()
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

	void FAudioBusAssetProvider::OnAssetAdded(const FAssetData& InAssetData)
	{
		if (bAreFilesLoaded && InAssetData.AssetClassPath == FTopLevelAssetPath(UAudioBus::StaticClass()))
		{
			constexpr bool bShouldNotify = true;
			AddAudioBusAsset(InAssetData, bShouldNotify);
		}
	}

	void FAudioBusAssetProvider::OnAssetRemoved(const FAssetData& InAssetData)
	{
		if (InAssetData.AssetClassPath == FTopLevelAssetPath(UAudioBus::StaticClass()))
		{
			RemoveAudioBusAsset(InAssetData);
		}
	}

	void FAudioBusAssetProvider::OnFilesLoaded()
	{
		bAreFilesLoaded = true;
		UpdateAudioBusAssetNames();
	}

	void FAudioBusAssetProvider::OnActiveAudioDeviceChanged(::Audio::FDeviceId InDeviceId)
	{
		UpdateAudioBusAssetNames();
	}

	void FAudioBusAssetProvider::OnTraceStarted(FTraceAuxiliary::EConnectionType TraceType, const FString& TraceDestination)
	{
		UpdateAudioBusAssetNames();
	}

	void FAudioBusAssetProvider::RequestEntriesUpdate()
	{
		UpdateAudioBusAssetNames();
	}
	
	void FAudioBusAssetProvider::AddAudioBusAsset(const FAssetData& InAssetData, const bool bInShouldNotify)
	{
		const bool bIsAudioBusEntryAlreadAdded = AudioBusAssetEntries.ContainsByPredicate(
			[AssetName = InAssetData.GetObjectPathString()](const TSharedPtr<FAudioBusDashboardEntry>& AudioBusDashboardEntry)
			{
				return AudioBusDashboardEntry->Name == AssetName;
			});

		if (!bIsAudioBusEntryAlreadAdded)
		{
			const IAudioInsightsModule& AudioInsightsModule = IAudioInsightsModule::GetEditorChecked();
			const ::Audio::FDeviceId AudioDeviceId = AudioInsightsModule.GetDeviceId();

			const TObjectPtr<UAudioBus> AudioBus = Cast<UAudioBus>(InAssetData.GetAsset());

			TSharedPtr<FAudioBusDashboardEntry>& AudioBusDashboardEntry = AudioBusAssetEntries.Add_GetRef(MakeShared<FAudioBusDashboardEntry>());
			AudioBusDashboardEntry->Timestamp = FPlatformTime::Seconds() - GStartTime;
			AudioBusDashboardEntry->AudioBusId = AudioBus ? AudioBus->GetUniqueID() : INDEX_NONE; //GetTypeHash(InAssetData.GetObjectPathString());
			AudioBusDashboardEntry->Name = InAssetData.GetObjectPathString();
			AudioBusDashboardEntry->AudioMeterInfo->NumChannels = AudioBus->GetNumChannels();
			AudioBusDashboardEntry->AudioBusType = EAudioBusType::AssetBased;

			if (bInShouldNotify)
			{
				OnAudioBusAssetAdded.ExecuteIfBound(AudioBusDashboardEntry);
			}
		}
	}

	void FAudioBusAssetProvider::RemoveAudioBusAsset(const FAssetData& InAssetData)
	{
		const TSharedPtr<FAudioBusDashboardEntry>* FoundAudioBusDashboardEntry = AudioBusAssetEntries.FindByPredicate(
			[AssetName = InAssetData.GetObjectPathString()](const TSharedPtr<FAudioBusDashboardEntry>& InAudioBusDashboardEntry)
			{
				return InAudioBusDashboardEntry->Name == AssetName;
			});

		if (FoundAudioBusDashboardEntry)
		{
			const TSharedPtr<FAudioBusDashboardEntry> AudioBusDashboardEntry = *FoundAudioBusDashboardEntry;

			if (AudioBusDashboardEntry.IsValid())
			{
				const uint32 AudioBusId = AudioBusDashboardEntry->AudioBusId;

				AudioBusAssetEntries.Remove(AudioBusDashboardEntry);

				OnAudioBusAssetRemoved.ExecuteIfBound(AudioBusId);
			}
		}
	}

	void FAudioBusAssetProvider::UpdateAudioBusAssetNames()
	{
		// Get all UAudioBus assets
		TArray<FAssetData> AssetDataArray;

		FAssetRegistryModule& AssetRegistryModule = FModuleManager::LoadModuleChecked<FAssetRegistryModule>("AssetRegistry");
		AssetRegistryModule.Get().GetAssetsByClass(FTopLevelAssetPath(UAudioBus::StaticClass()), AssetDataArray);

		// Build AudioBusAssetEntries
		AudioBusAssetEntries.Reset();

		constexpr bool bShouldNotify = false;
		for (const FAssetData& AssetData : AssetDataArray)
		{
			AddAudioBusAsset(AssetData, bShouldNotify);
		}

		AudioBusAssetEntries.Sort([](const TSharedPtr<FAudioBusDashboardEntry>& A, const TSharedPtr<FAudioBusDashboardEntry>& B)
		{
			return A->GetDisplayName().CompareToCaseIgnored(B->GetDisplayName()) < 0;
		});

		OnAudioBusAssetListUpdated.ExecuteIfBound(AudioBusAssetEntries);
	}
} // namespace UE::Audio::Insights

#endif // WITH_EDITOR
