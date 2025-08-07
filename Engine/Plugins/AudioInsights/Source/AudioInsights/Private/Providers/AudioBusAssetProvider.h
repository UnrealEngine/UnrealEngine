// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#if WITH_EDITOR
#include "Delegates/Delegate.h"
#include "Messages/AudioBusTraceMessages.h"
#include "ProfilingDebugging/TraceAuxiliary.h"

struct FAssetData;

namespace UE::Audio::Insights
{
	class FAudioBusAssetProvider : public TSharedFromThis<FAudioBusAssetProvider>
	{
	public:
		FAudioBusAssetProvider();
		virtual ~FAudioBusAssetProvider();

		void RequestEntriesUpdate();

		DECLARE_DELEGATE_OneParam(FOnAudioBusAssetAdded, const TSharedPtr<FAudioBusDashboardEntry>& /*AudioBusDashboardEntry*/);
		FOnAudioBusAssetAdded OnAudioBusAssetAdded;

		DECLARE_DELEGATE_OneParam(FOnAudioBusAssetRemoved, const uint32 /*AudioBusId*/);
		FOnAudioBusAssetRemoved OnAudioBusAssetRemoved;

		DECLARE_DELEGATE_OneParam(FOnAudioBusAssetListUpdated, const TArray<TSharedPtr<FAudioBusDashboardEntry>>& /*AudioBusDashboardEntries*/);
		FOnAudioBusAssetListUpdated OnAudioBusAssetListUpdated;

	private:
		void OnAssetAdded(const FAssetData& InAssetData);
		void OnAssetRemoved(const FAssetData& InAssetData);
		void OnFilesLoaded();

		void OnActiveAudioDeviceChanged(::Audio::FDeviceId InDeviceId);
		void OnTraceStarted(FTraceAuxiliary::EConnectionType TraceType, const FString& TraceDestination);

		void AddAudioBusAsset(const FAssetData& InAssetData, const bool bInShouldNotify);
		void RemoveAudioBusAsset(const FAssetData& InAssetData);

		void UpdateAudioBusAssetNames();

		bool bAreFilesLoaded = false;
		bool bAssetEntriesNeedRefreshing = false;

		TArray<TSharedPtr<FAudioBusDashboardEntry>> AudioBusAssetEntries;
	};
} // namespace UE::Audio::Insights

#endif // WITH_EDITOR
