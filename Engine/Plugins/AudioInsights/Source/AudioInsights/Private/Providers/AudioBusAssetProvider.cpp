// Copyright Epic Games, Inc. All Rights Reserved.

#include "Providers/AudioBusAssetProvider.h"

#if WITH_EDITOR

#include "AssetRegistry/AssetData.h"
#include "Messages/AudioBusTraceMessages.h"
#include "Sound/AudioBus.h"

namespace UE::Audio::Insights
{
	uint32 FAudioBusAssetProvider::GetAssetId(const TSharedPtr<FAudioBusDashboardEntry>& InEntry) const
	{
		return InEntry->AudioBusId;
	}

	void FAudioBusAssetProvider::InitAssetEntry(TSharedPtr<FAudioBusDashboardEntry>& InEntry, const FAssetData& InAssetData)
	{
		const TObjectPtr<UAudioBus> AudioBus = Cast<UAudioBus>(InAssetData.GetAsset());
		
		InEntry->Timestamp = FPlatformTime::Seconds() - GStartTime;
		InEntry->AudioBusId = AudioBus ? AudioBus->GetUniqueID() : INDEX_NONE;
		InEntry->Name = InAssetData.GetObjectPathString();
		InEntry->AudioMeterInfo->NumChannels = AudioBus ? AudioBus->GetNumChannels() : 0;
		InEntry->AudioBusType = EAudioBusType::AssetBased;
	}
} // namespace UE::Audio::Insights

#endif // WITH_EDITOR
