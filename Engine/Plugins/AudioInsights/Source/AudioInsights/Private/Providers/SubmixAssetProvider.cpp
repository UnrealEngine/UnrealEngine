// Copyright Epic Games, Inc. All Rights Reserved.

#include "Providers/SubmixAssetProvider.h"

#if WITH_EDITOR

#include "AssetRegistry/AssetData.h"
#include "AudioDeviceManager.h"
#include "AudioMixerDevice.h"
#include "IAudioInsightsModule.h"
#include "Messages/SubmixTraceMessages.h"

namespace UE::Audio::Insights
{
	uint32 FSubmixAssetProvider::GetAssetId(const TSharedPtr<FSubmixDashboardEntry>& InEntry) const
	{
		return InEntry->SubmixId;
	}

	void FSubmixAssetProvider::InitAssetEntry(TSharedPtr<FSubmixDashboardEntry>& InEntry, const FAssetData& InAssetData)
	{
		const IAudioInsightsModule& AudioInsightsModule = IAudioInsightsModule::GetEditorChecked();
		const ::Audio::FDeviceId AudioDeviceId = AudioInsightsModule.GetDeviceId();

		InEntry->Timestamp = FPlatformTime::Seconds() - GStartTime;
		InEntry->SubmixId = GetTypeHash(InAssetData.GetObjectPathString());
		InEntry->Name = InAssetData.GetObjectPathString();

		if (const FAudioDeviceManager* AudioDeviceManager = FAudioDeviceManager::Get())
		{
			if (const ::Audio::FMixerDevice* MixerDevice = static_cast<const ::Audio::FMixerDevice*>(AudioDeviceManager->GetAudioDeviceRaw(AudioDeviceId)))
			{
				InEntry->AudioMeterInfo->NumChannels = MixerDevice->GetNumDeviceChannels();
			}
		}
	}
} // namespace UE::Audio::Insights

#endif // WITH_EDITOR
