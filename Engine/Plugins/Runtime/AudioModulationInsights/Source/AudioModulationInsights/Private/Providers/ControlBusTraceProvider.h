// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "AudioInsightsTraceProviderBase.h"
#include "Messages/ControlBusTraceMessages.h"


namespace AudioModulationInsights
{
	class FControlBusTraceProvider
		: public UE::Audio::Insights::TDeviceDataMapTraceProvider<uint32, TSharedPtr<FControlBusDashboardEntry>>
		, public TSharedFromThis<FControlBusTraceProvider>
	{
	public:
		FControlBusTraceProvider()
			: UE::Audio::Insights::TDeviceDataMapTraceProvider<uint32, TSharedPtr<FControlBusDashboardEntry>>(GetName_Static())
		{

		}

		virtual ~FControlBusTraceProvider() = default;
		virtual UE::Trace::IAnalyzer* ConstructAnalyzer(TraceServices::IAnalysisSession& InSession) override;

		virtual bool ProcessMessages() override;
		static FName GetName_Static();

	private:
		// from UE::Audio::Insights::FTraceProviderBase via UE::Audio::Insights::TDeviceDataMapTraceProvider
		virtual void OnTimingViewTimeMarkerChanged(const double InTimeMarker) override;
		virtual void OnTimeControlMethodReset() override;

		TSharedPtr<FControlBusDashboardEntry>* GetEntry(const FControlBusMessageBase& InControlBusMessage);

		void ProcessActivateMessage(const FControlBusActivateMessage& InControlBusMessage, const TSharedPtr<FControlBusDashboardEntry>* const OutControlBusDashboardEntry);
		void ProcessUpdateMessage(const FControlBusUpdateMessage& InControlBusMessage, const TSharedPtr<FControlBusDashboardEntry>* const OutControlBusDashboardEntry);
		void ProcessDeactivateMessage(const FControlBusDeactivateMessage& InControlBusMessage, const TSharedPtr<FControlBusDashboardEntry>* const OutControlBusDashboardEntry);

		FControlBusMessages TraceMessages;
	};
} // namespace AudioModulationInsights
