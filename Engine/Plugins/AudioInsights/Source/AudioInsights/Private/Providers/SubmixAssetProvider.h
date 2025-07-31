// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#if WITH_EDITOR
#include "Delegates/Delegate.h"
#include "Messages/SubmixTraceMessages.h"
#include "ProfilingDebugging/TraceAuxiliary.h"

struct FAssetData;

namespace UE::Audio::Insights
{
	class FSubmixAssetProvider : public TSharedFromThis<FSubmixAssetProvider>
	{
	public:
		FSubmixAssetProvider();
		virtual ~FSubmixAssetProvider();

		void RequestEntriesUpdate();

		DECLARE_DELEGATE_OneParam(FOnSubmixAssetAdded, const TSharedPtr<FSubmixDashboardEntry>& /*SubmixDashboardEntry*/);
		FOnSubmixAssetAdded OnSubmixAssetAdded;

		DECLARE_DELEGATE_OneParam(FOnSubmixAssetRemoved, const uint32 /*SubmixId*/);
		FOnSubmixAssetRemoved OnSubmixAssetRemoved;

		DECLARE_DELEGATE_OneParam(FOnSubmixAssetListUpdated, const TArray<TSharedPtr<FSubmixDashboardEntry>>& /*SubmixDashboardEntries*/);
		FOnSubmixAssetListUpdated OnSubmixAssetListUpdated;

	private:
		void OnAssetAdded(const FAssetData& InAssetData);
		void OnAssetRemoved(const FAssetData& InAssetData);
		void OnFilesLoaded();

		void OnActiveAudioDeviceChanged(::Audio::FDeviceId InDeviceId);
		void OnTraceStarted(FTraceAuxiliary::EConnectionType TraceType, const FString& TraceDestination);

		void AddSubmixAsset(const FAssetData& InAssetData, const bool bInShouldNotify);
		void RemoveSubmixAsset(const FAssetData& InAssetData);

		void UpdateSubmixAssetNames();

		bool bAreFilesLoaded = false;
		bool bAssetEntriesNeedRefreshing = false;

		TArray<TSharedPtr<FSubmixDashboardEntry>> SubmixAssetEntries;
	};
} // namespace UE::Audio::Insights

#endif // WITH_EDITOR
