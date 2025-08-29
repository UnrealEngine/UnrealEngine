// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "AudioInsightsTraceProviderBase.h"
#include "Messages/AudioEventLogTraceMessages.h"

namespace UE::Audio::Insights
{
	class FAudioEventLogTraceProvider
		: public TDeviceDataMapTraceProvider<uint32, TSharedPtr<FAudioEventLogDashboardEntry>>
		, public TSharedFromThis<FAudioEventLogTraceProvider>
	{
	public:
		FAudioEventLogTraceProvider();
		virtual ~FAudioEventLogTraceProvider();

		virtual UE::Trace::IAnalyzer* ConstructAnalyzer(TraceServices::IAnalysisSession& InSession) override;

		static FName GetName_Static();

	private:
		virtual bool ProcessMessages() override;
		virtual bool ProcessManuallyUpdatedEntries() override;

		TSharedPtr<FAudioEventLogDashboardEntry> CreateNewEntry(const FAudioEventLogMessage& Msg);

#if WITH_EDITOR
		void OnCacheChunkOverwritten(const double NewCacheStartTimestamp);
		void GetCacheStatusTimestampThresholds(double& OutNearingStartOfCacheTimestamp, double& OutAboutToBeDeletedTimestamp);
#endif // WITH_EDITOR

		FAudioEventLogMessages TraceMessages;

		struct FActorInformation
		{
			const FString ActorLabel;
			const FName ActorIconName;
		};

		TMap<uint32, FActorInformation> PlayOrderToActorInfoMap;

		double CacheStartTimestamp = 0.0;
		bool bCacheChunksUpdated = false;
	};
} // namespace UE::Audio::Insights
