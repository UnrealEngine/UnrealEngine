// Copyright Epic Games, Inc. All Rights Reserved.
#include "AudioModulationDestinationTraceProvider.h"

#include "AudioInsightsUtils.h"
#include "Cache/AudioInsightsCacheManager.h"
#include "IAudioInsightsModule.h"

namespace AudioModulationInsights
{
	const FAudioModulationDestinationDashboardEntry& FAudioModulationDestinationDashboardEntry::CastEntry(const UE::Audio::Insights::IDashboardDataViewEntry& InDataViewEntry)
	{
		return static_cast<const FAudioModulationDestinationDashboardEntry&>(InDataViewEntry);
	}

	FAudioModulationDestinationDashboardEntry& FAudioModulationDestinationDashboardEntry::CastEntryMutable(UE::Audio::Insights::IDashboardDataViewEntry& InDataViewEntry)
	{
		return static_cast<FAudioModulationDestinationDashboardEntry&>(InDataViewEntry);
	}

	UE::Trace::IAnalyzer* FAudioModulationDestinationTraceProvider::ConstructAnalyzer(TraceServices::IAnalysisSession& InSession)
	{
		class FAudioModulationDestinationTraceAnalyzer final : public UE::Audio::Insights::FTraceProviderBase::FTraceAnalyzerBase
		{
		public:
			FAudioModulationDestinationTraceAnalyzer(TSharedRef<FAudioModulationDestinationTraceProvider> InProvider, TraceServices::IAnalysisSession& InSession)
				: UE::Audio::Insights::FTraceProviderBase::FTraceAnalyzerBase(InProvider)
				, Session(InSession)
			{
			}

			virtual void OnAnalysisBegin(const UE::Trace::IAnalyzer::FOnAnalysisContext& Context) override
			{
				UE::Audio::Insights::FTraceProviderBase::FTraceAnalyzerBase::OnAnalysisBegin(Context);

				UE::Trace::IAnalyzer::FInterfaceBuilder& Builder = Context.InterfaceBuilder;
				Builder.RouteEvent(RouteId_ModulationDestinationIsAlivePing,	"Audio", "ModulationDestinationIsAlivePing");
				Builder.RouteEvent(RouteId_UpdateModulationDestination,			"Audio", "UpdateModulationDestination");
				Builder.RouteEvent(RouteId_DeactivateModulationDestination,		"Audio", "DeactivateModulationDestination");
			}

			virtual bool OnHandleEvent(uint16 RouteId, UE::Trace::IAnalyzer::EStyle Style, const UE::Trace::IAnalyzer::FOnEventContext& Context) override
			{
				LLM_SCOPE_BYNAME(TEXT("Insights/FAudioModulationDestinationTraceAnalyzer"));

				FAudioModulationDestinationTraceProvider& Provider = GetProvider<FAudioModulationDestinationTraceProvider>();
				switch (RouteId)
				{
					case RouteId_ModulationDestinationIsAlivePing:
					{
						CacheMessage<FModulationDestinationIsAlivePingMessage>(Context, Provider.ModulationDestinationIsAlivePingMessages);
						break;
					}

					case RouteId_UpdateModulationDestination:
					{
						CacheMessage<FUpdateModulationDestinationMessage>(Context, Provider.UpdateModulationDestinationMessages);
						break;
					}

					case RouteId_DeactivateModulationDestination:
					{
						CacheMessage<FDeactivateModulationDestinationMessage>(Context, Provider.DeactivateModulationDestinationMessages);
						break;
					}

					default:
					{
						return OnEventFailure(RouteId, Style, Context);
					}
				}

				{
					TraceServices::FAnalysisSessionEditScope SessionEditScope(Session);
					const double Timestamp = Context.EventTime.AsSeconds(Context.EventData.GetValue<uint64>("Timestamp"));
					Session.UpdateDurationSeconds(Timestamp);
				}

				return OnEventSuccess(RouteId, Style, Context);
			}

		private:
			enum : uint16
			{
				RouteId_ModulationDestinationIsAlivePing,
				RouteId_UpdateModulationDestination,
				RouteId_DeactivateModulationDestination
			};

			TraceServices::IAnalysisSession& Session;
		};

		return new FAudioModulationDestinationTraceAnalyzer(AsShared(), InSession);
	}

	TSharedPtr<FAudioModulationDestinationDashboardEntry>* FAudioModulationDestinationTraceProvider::FindOrAddEntry(const FModulationDestinationIsAlivePingMessage& InModulationDestinationIsAlivePingMessage)
	{
		TSharedPtr<FAudioModulationDestinationDashboardEntry>& FoundEntry = FindOrAddDeviceEntry(InModulationDestinationIsAlivePingMessage.DeviceId, InModulationDestinationIsAlivePingMessage.DestinationId);

		if (!FoundEntry.IsValid())
		{
			FoundEntry = MakeShared<FAudioModulationDestinationDashboardEntry>();
			FoundEntry->DeviceId = InModulationDestinationIsAlivePingMessage.DeviceId;
		}

		return &FoundEntry;
	}

	void FAudioModulationDestinationTraceProvider::ProcessActivateEntry(const FModulationDestinationIsAlivePingMessage& InModulationDestinationIsAlivePingMessage, const TSharedPtr<FAudioModulationDestinationDashboardEntry>* const OutDestinationDashboardEntry)
	{
		if (OutDestinationDashboardEntry == nullptr || !OutDestinationDashboardEntry->IsValid())
		{
			return;
		}

		FAudioModulationDestinationDashboardEntry& DestinationEntry = *OutDestinationDashboardEntry->Get();

		DestinationEntry.Timestamp = InModulationDestinationIsAlivePingMessage.Timestamp;
		DestinationEntry.DeviceId = InModulationDestinationIsAlivePingMessage.DeviceId;
		DestinationEntry.ModulationDestinationType = InModulationDestinationIsAlivePingMessage.DestinationType;

		ensure(!InModulationDestinationIsAlivePingMessage.OwnerName.IsEmpty());
		DestinationEntry.Name = InModulationDestinationIsAlivePingMessage.OwnerName;
		DestinationEntry.DisplayName = UE::Audio::Insights::AudioInsightsUtils::ResolveObjectDisplayName(DestinationEntry.Name);

		DestinationEntry.DestinationName = InModulationDestinationIsAlivePingMessage.DestinationName;
		DestinationEntry.Units = FText::FromString(InModulationDestinationIsAlivePingMessage.UnitDisplayName);
		DestinationEntry.bIsValueNormalized = InModulationDestinationIsAlivePingMessage.bIsValueNormalized;
	}

	void FAudioModulationDestinationTraceProvider::ProcessUpdateEntry(const FUpdateModulationDestinationMessage& InUpdateModulationDestinationMessage, const TSharedPtr<FAudioModulationDestinationDashboardEntry>* const OutDestinationDashboardEntry)
	{
		if (OutDestinationDashboardEntry == nullptr || !OutDestinationDashboardEntry->IsValid())
		{
			return;
		}

		FAudioModulationDestinationDashboardEntry& DestinationEntry = *OutDestinationDashboardEntry->Get();

		DestinationEntry.Timestamp = InUpdateModulationDestinationMessage.Timestamp;
		DestinationEntry.Value = InUpdateModulationDestinationMessage.Value;
		DestinationEntry.ModulatorIds = InUpdateModulationDestinationMessage.ModulatorIds;
	}

	void FAudioModulationDestinationTraceProvider::ProcessDeactivateEntry(const FDeactivateModulationDestinationMessage& InDeactivateModulationDestinationMessage, const TSharedPtr<FAudioModulationDestinationDashboardEntry>* const OutDestinationDashboardEntry)
	{
		if (OutDestinationDashboardEntry == nullptr || !OutDestinationDashboardEntry->IsValid())
		{
			return;
		}

		FAudioModulationDestinationDashboardEntry& DestinationEntry = *OutDestinationDashboardEntry->Get();

		if (DestinationEntry.Timestamp < InDeactivateModulationDestinationMessage.Timestamp)
		{
			RemoveDeviceEntry(InDeactivateModulationDestinationMessage.DeviceId, InDeactivateModulationDestinationMessage.DestinationId);
		}
	}

	bool FAudioModulationDestinationTraceProvider::ProcessMessages()
	{
		ProcessMessageQueue<FModulationDestinationIsAlivePingMessage>(ModulationDestinationIsAlivePingMessages,
			[this](const FModulationDestinationIsAlivePingMessage& InModulationDestinationIsAlivePingMessage)
			{
				return FindOrAddEntry(InModulationDestinationIsAlivePingMessage);
			},
			[this](const FModulationDestinationIsAlivePingMessage& InModulationDestinationIsAlivePingMessage, TSharedPtr<FAudioModulationDestinationDashboardEntry>* const OutDestinationDashboardEntry)
			{
				ProcessActivateEntry(InModulationDestinationIsAlivePingMessage, OutDestinationDashboardEntry);
			});

		ProcessMessageQueue<FUpdateModulationDestinationMessage>(UpdateModulationDestinationMessages,
			[this](const FUpdateModulationDestinationMessage& InUpdateModulationDestinationMessage)
			{
				return FindDeviceEntry(InUpdateModulationDestinationMessage.DeviceId, InUpdateModulationDestinationMessage.DestinationId);
			},
			[this](const FUpdateModulationDestinationMessage& InUpdateModulationDestinationMessage, TSharedPtr<FAudioModulationDestinationDashboardEntry>* const OutDestinationDashboardEntry)
			{
				ProcessUpdateEntry(InUpdateModulationDestinationMessage, OutDestinationDashboardEntry);
			});

		ProcessMessageQueue<FDeactivateModulationDestinationMessage>(DeactivateModulationDestinationMessages,
			[this](const FDeactivateModulationDestinationMessage& InDeactivateModulationDestinationMessage)
			{
				return FindDeviceEntry(InDeactivateModulationDestinationMessage.DeviceId, InDeactivateModulationDestinationMessage.DestinationId);
			},
			[this](const FDeactivateModulationDestinationMessage& InDeactivateModulationDestinationMessage, TSharedPtr<FAudioModulationDestinationDashboardEntry>* const OutDestinationDashboardEntry)
			{
				ProcessDeactivateEntry(InDeactivateModulationDestinationMessage, OutDestinationDashboardEntry);
			});

		return true;
	}

	void FAudioModulationDestinationTraceProvider::OnTimingViewTimeMarkerChanged(const double InTimeMarker)
	{
		// Note: Entries are updated in place rather than fully rebuilt so list selection is preserved while scrubbing
		// Is-alive ping messages are sent every second, but only while ProcessControl runs.
		// Virtual loop destinations process at the loop's throttled update interval (up to ~3 seconds at au.VirtualLoops.UpdateRate.Max), so the lookback window must exceed that to contain a ping for every destination alive at the marker.
		constexpr double MaxLookbackTimeSec = 4.0;
		const double RangeCheckStart = FMath::Max(InTimeMarker - MaxLookbackTimeSec, 0.0);

		TSet<uint32> AliveDestinationIds;

		const UE::Audio::Insights::FAudioInsightsCacheManager& AudioInsightsCacheManager = IAudioInsightsModule::GetChecked().GetCacheManager();

		AudioInsightsCacheManager.IterateOverRange<FModulationDestinationIsAlivePingMessage>(ModulationDestinationTraceMessageNames::ModulationDestinationIsAlivePing, RangeCheckStart, InTimeMarker, [this, &AliveDestinationIds](const FModulationDestinationIsAlivePingMessage& InModulationDestinationIsAlivePingMessage)
		{
			AliveDestinationIds.Add(InModulationDestinationIsAlivePingMessage.DestinationId);

			TSharedPtr<FAudioModulationDestinationDashboardEntry>* const DestinationDashboardEntry = FindOrAddEntry(InModulationDestinationIsAlivePingMessage);
			ProcessActivateEntry(InModulationDestinationIsAlivePingMessage, DestinationDashboardEntry);
		});

		AudioInsightsCacheManager.IterateOverRange<FDeactivateModulationDestinationMessage>(ModulationDestinationTraceMessageNames::DeactivateModulationDestination, RangeCheckStart, InTimeMarker, [this](const FDeactivateModulationDestinationMessage& InDeactivateModulationDestinationMessage)
		{
			TSharedPtr<FAudioModulationDestinationDashboardEntry>* const DestinationDashboardEntry = FindDeviceEntry(InDeactivateModulationDestinationMessage.DeviceId, InDeactivateModulationDestinationMessage.DestinationId);
			ProcessDeactivateEntry(InDeactivateModulationDestinationMessage, DestinationDashboardEntry);
		});

		// Remove any remaining entries which had no is-alive ping within the lookback window, since they are not alive at the marker
		for (auto DeviceDataIterator = DeviceDataMap.CreateIterator(); DeviceDataIterator; ++DeviceDataIterator)
		{
			for (auto EntryIterator = DeviceDataIterator.Value().CreateIterator(); EntryIterator; ++EntryIterator)
			{
				if (!AliveDestinationIds.Contains(EntryIterator.Key()))
				{
					EntryIterator.RemoveCurrent();
				}
			}

			if (DeviceDataIterator.Value().IsEmpty())
			{
				DeviceDataIterator.RemoveCurrent();
			}
		}

		// Apply the most recent update at or before the marker to each destination alive at the marker.
		// Updates are emitted at least as often as is-alive pings, so any alive destination has one within the lookback window.
		for (auto& [DeviceId, DeviceData] : DeviceDataMap)
		{
			for (auto& [DestinationId, DestinationDashboardEntry] : DeviceData)
			{
				const FUpdateModulationDestinationMessage* const ClosestUpdateMessage = AudioInsightsCacheManager.FindClosestMessage<FUpdateModulationDestinationMessage>(ModulationDestinationTraceMessageNames::UpdateModulationDestination, InTimeMarker, DestinationId, RangeCheckStart);
				if (ClosestUpdateMessage)
				{
					ProcessUpdateEntry(*ClosestUpdateMessage, &DestinationDashboardEntry);
				}
			}
		}

		// Call parent method to update LastMessageId
		FTraceProviderBase::OnTimingViewTimeMarkerChanged(InTimeMarker);
	}

	void FAudioModulationDestinationTraceProvider::OnTimeControlMethodReset()
	{
		Reset();
	}

} // namespace AudioModulationInsights
