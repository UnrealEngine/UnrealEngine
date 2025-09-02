// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AudioInsightsTraceProviderBase.h"
#include "Messages/SubmixTraceMessages.h"
#include "UObject/NameTypes.h"

#if WITH_EDITOR
#include "Delegates/Delegate.h"
#include "Providers/SubmixAssetProvider.h"
#endif // WITH_EDITOR

namespace UE::Audio::Insights
{
	class FSubmixTraceProvider : public TDeviceDataMapTraceProvider<uint32, TSharedPtr<FSubmixDashboardEntry>>, public TSharedFromThis<FSubmixTraceProvider>
	{
	public:
		FSubmixTraceProvider();
		virtual ~FSubmixTraceProvider();

		static FName GetName_Static();
		
		virtual UE::Trace::IAnalyzer* ConstructAnalyzer(TraceServices::IAnalysisSession& InSession) override;

#if !WITH_EDITOR
		virtual void InitSessionCachedMessages(TraceServices::IAnalysisSession& InSession) override;
#else
		void RequestEntriesUpdate();

		DECLARE_DELEGATE(FOnSubmixAssetsUpdated);
		FOnSubmixAssetsUpdated OnSubmixAssetAdded;
		FOnSubmixAssetsUpdated OnSubmixAssetRemoved;
		FOnSubmixAssetsUpdated OnSubmixAssetListUpdated;
#endif // !WITH_EDITOR

	private:
		virtual bool ProcessMessages() override;

#if WITH_EDITOR
		virtual void OnTimeControlMethodReset() override;

		void HandleOnSubmixAssetAdded(const TSharedPtr<FSubmixDashboardEntry>& InSubmixDashboardEntry);
		void HandleOnSubmixAssetRemoved(const uint32 InSubmixId);
		void HandleOnSubmixAssetListUpdated(const TArray<TSharedPtr<FSubmixDashboardEntry>>& InSubmixAssetEntries);
#else
		TUniquePtr<FSubmixSessionCachedMessages> SessionCachedMessages;
#endif // WITH_EDITOR

		virtual void OnTimingViewTimeMarkerChanged(double TimeMarker) override;

		FSubmixMessages TraceMessages;

#if WITH_EDITOR
		FSubmixAssetProvider SubmixAssetProvider;
#endif // WITH_EDITOR

	};
} // namespace UE::Audio::Insights
