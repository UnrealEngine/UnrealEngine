// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AudioInsightsTraceProviderBase.h"
#include "Messages/AudioBusTraceMessages.h"
#include "UObject/NameTypes.h"

#if WITH_EDITOR
#include "Delegates/Delegate.h"
#include "Providers/AudioBusAssetProvider.h"
#endif // WITH_EDITOR

namespace UE::Audio::Insights
{
	class FAudioBusTraceProvider : public TDeviceDataMapTraceProvider<uint32, TSharedPtr<FAudioBusDashboardEntry>>, public TSharedFromThis<FAudioBusTraceProvider>
	{
	public:
		FAudioBusTraceProvider();
		virtual ~FAudioBusTraceProvider();

		static FName GetName_Static();
		
		virtual UE::Trace::IAnalyzer* ConstructAnalyzer(TraceServices::IAnalysisSession& InSession) override;

#if !WITH_EDITOR
		virtual void InitSessionCachedMessages(TraceServices::IAnalysisSession& InSession) override;
#endif // !WITH_EDITOR
		void RequestEntriesUpdate();

		DECLARE_DELEGATE_OneParam(FOnAudioBusChanged, const uint32 /*AudioBusId*/);
		FOnAudioBusChanged OnAudioBusAdded;
		FOnAudioBusChanged OnAudioBusRemoved;

		DECLARE_DELEGATE(FOnAudioBusListUpdated);
		FOnAudioBusListUpdated OnAudioBusListUpdated;

	private:
		virtual bool ProcessMessages() override;

		virtual void OnTimingViewTimeMarkerChanged(double TimeMarker) override;

#if WITH_EDITOR
		virtual void OnTimeControlMethodReset() override;

		void HandleOnAudioBusAssetAdded(const TSharedPtr<FAudioBusDashboardEntry>& InAudioBusDashboardEntry);
		void HandleOnAudioBusAssetRemoved(const uint32 InAudioBusId);
		void HandleOnAudioBusAssetListUpdated(const TArray<TSharedPtr<FAudioBusDashboardEntry>>& InAudioBusAssetEntries);
#else
		TUniquePtr<FAudioBusSessionCachedMessages> SessionCachedMessages;
#endif // WITH_EDITOR

		FAudioBusMessages TraceMessages;

#if WITH_EDITOR
		FAudioBusAssetProvider AudioBusAssetProvider;
#endif // WITH_EDITOR
	};
} // namespace UE::Audio::Insights
