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
		FAudioEventLogTraceProvider()
			: TDeviceDataMapTraceProvider<uint32, TSharedPtr<FAudioEventLogDashboardEntry>>(GetName_Static())
		{
		}

		virtual ~FAudioEventLogTraceProvider() = default;
		virtual UE::Trace::IAnalyzer* ConstructAnalyzer(TraceServices::IAnalysisSession& InSession) override;

		static FName GetName_Static();

	private:
		virtual bool ProcessMessages() override;

		TSharedPtr<FAudioEventLogDashboardEntry> CreateNewEntry(const FAudioEventLogMessage& Msg);

		FAudioEventLogMessages TraceMessages;

		struct FActorInformation
		{
			const FString ActorLabel;
			const FName ActorIconName;
		};

		TMap<uint32, FActorInformation> PlayOrderToActorInfoMap;
	};
} // namespace UE::Audio::Insights
