// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#pragma once

#include "AudioInsightsTraceProviderBase.h"
#include "AudioModulationDataTypes.h"
#include "AudioModulationInsightsQueryTypes.h"
#include "Containers/ArrayView.h"
#include "Messages/AnalyzerMessageQueue.h"
#include "Messages/AudioModulationDestinationTraceMessages.h"
#include "Queries/AudioInsightsQueryTypes.h"
#include "Views/TableDashboardViewFactory.h"

namespace AudioModulationInsights
{
	class FAudioModulationDestinationDashboardEntry final : public UE::Audio::Insights::FSoundAssetDashboardEntry
	{
	public:
		FAudioModulationDestinationDashboardEntry() = default;
		~FAudioModulationDestinationDashboardEntry() = default;

		static const FAudioModulationDestinationDashboardEntry& CastEntry(const UE::Audio::Insights::IDashboardDataViewEntry& InDataViewEntry);
		static FAudioModulationDestinationDashboardEntry& CastEntryMutable(UE::Audio::Insights::IDashboardDataViewEntry& InDataViewEntry);

		FText GetDisplayNameAsFText() const { return FText::FromString(DisplayName); }

		EModulationDestinationTraceType ModulationDestinationType{ EModulationDestinationTraceType::COUNT };

		TArray<FModulatorId> ModulatorIds;

		FString DisplayName;
		FString DestinationName;
		FText Units;

		float Value{ 0.0f };
		bool bIsValueNormalized{ false };
	};

	class FAudioModulationDestinationTraceProvider final
		: public UE::Audio::Insights::TDeviceDataMapTraceProvider<uint32, TSharedPtr<FAudioModulationDestinationDashboardEntry>>
		, public TSharedFromThis<FAudioModulationDestinationTraceProvider>
	{
	public:
		FAudioModulationDestinationTraceProvider()
			: UE::Audio::Insights::TDeviceDataMapTraceProvider<uint32, TSharedPtr<FAudioModulationDestinationDashboardEntry>>(GetName_Static())
		{}

		static FName GetName_Static() { return "AudioModulationDestinationTraceProvider"; };

		// Latest values of the active destinations InFilter matches on the device it selects.
		TArray<FAudioModulationInsightsDestination> Find(const FAudioModulationInsightsDestinationFilter& InFilter) const;

		// One series per matched destination and requested parameter, read from the cache. Destinations are matched from the is-alive pings
		// around the window, so destinations deactivated within it are covered.
		TArray<FAudioInsightsHistorySeries> GetHistory(const FAudioModulationInsightsDestinationFilter& InFilter, TConstArrayView<EAudioModulationInsightsDestinationParameter> InParameters, const double InStartTime, const double InEndTime) const;

	private:
		// from UE::Audio::Insights::FTraceProviderBase via UE::Audio::Insights::TDeviceDataMapTraceProvider
		virtual UE::Trace::IAnalyzer* ConstructAnalyzer(TraceServices::IAnalysisSession& InSession) override;
		virtual bool ProcessMessages() override;
		virtual void OnTimingViewTimeMarkerChanged(const double InTimeMarker) override;
		virtual void OnTimeControlMethodReset() override;

		TSharedPtr<FAudioModulationDestinationDashboardEntry>* FindOrAddEntry(const FModulationDestinationIsAlivePingMessage& InModulationDestinationIsAlivePingMessage);

		void ProcessActivateEntry(const FModulationDestinationIsAlivePingMessage& InModulationDestinationIsAlivePingMessage, const TSharedPtr<FAudioModulationDestinationDashboardEntry>* const OutDestinationDashboardEntry);
		void ProcessUpdateEntry(const FUpdateModulationDestinationMessage& InUpdateModulationDestinationMessage, const TSharedPtr<FAudioModulationDestinationDashboardEntry>* const OutDestinationDashboardEntry);
		void ProcessDeactivateEntry(const FDeactivateModulationDestinationMessage& InDeactivateModulationDestinationMessage, const TSharedPtr<FAudioModulationDestinationDashboardEntry>* const OutDestinationDashboardEntry);

		UE::Audio::Insights::TAnalyzerMessageQueue<FModulationDestinationIsAlivePingMessage> ModulationDestinationIsAlivePingMessages;
		UE::Audio::Insights::TAnalyzerMessageQueue<FUpdateModulationDestinationMessage> UpdateModulationDestinationMessages;
		UE::Audio::Insights::TAnalyzerMessageQueue<FDeactivateModulationDestinationMessage> DeactivateModulationDestinationMessages;
	};

} // namespace AudioModulationInsights
