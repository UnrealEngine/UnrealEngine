// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
#include "AudioModulationDestinationTraceProvider.h"

#include "AudioInsightsUtils.h"
#include "AudioModulationInsightsQueryUtils.h"
#include "Cache/AudioInsightsCacheManager.h"
#include "IAudioInsightsModule.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Queries/AudioInsightsMixQueryUtils.h"
#include "Queries/AudioInsightsQueryUtils.h"

namespace AudioModulationInsights
{
	namespace FAudioModulationDestinationTraceProviderPrivate
	{
		EAudioModulationInsightsDestinationType ToDestinationType(const EModulationDestinationTraceType InDestinationType)
		{
			switch (InDestinationType)
			{
				case EModulationDestinationTraceType::MixerSource:
					return EAudioModulationInsightsDestinationType::MixerSource;
				case EModulationDestinationTraceType::Submix:
					return EAudioModulationInsightsDestinationType::Submix;
				case EModulationDestinationTraceType::VirtualLoop:
					return EAudioModulationInsightsDestinationType::VirtualLoop;
				case EModulationDestinationTraceType::SourceEffect:
					return EAudioModulationInsightsDestinationType::SourceEffect;
				case EModulationDestinationTraceType::MetaSoundNode:
					return EAudioModulationInsightsDestinationType::MetaSoundNode;
				case EModulationDestinationTraceType::BlueprintDestination:
				default:
					return EAudioModulationInsightsDestinationType::BlueprintDestination;
			}
		}

		FAudioModulationInsightsDestination MakeDestination(const FAudioModulationDestinationDashboardEntry& InEntry, const uint32 InDestinationId)
		{
			return FAudioModulationInsightsDestination{
				.DestinationId      = InDestinationId,
				.DeviceId           = InEntry.DeviceId,
				.DestinationType    = ToDestinationType(InEntry.ModulationDestinationType),
				.OwnerPath          = InEntry.Name,
				.OwnerDisplayName   = InEntry.DisplayName,
				.DestinationName    = InEntry.DestinationName,
				.Value              = InEntry.Value,
				.bIsValueNormalized = InEntry.bIsValueNormalized,
				.Unit               = InEntry.Units.ToString(),
				.ModulatorIds       = TArray<int64>(InEntry.ModulatorIds) };
		}
	} // namespace FAudioModulationDestinationTraceProviderPrivate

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

	TArray<FAudioModulationInsightsDestination> FAudioModulationDestinationTraceProvider::Find(const FAudioModulationInsightsDestinationFilter& InFilter) const
	{
		using namespace FAudioModulationDestinationTraceProviderPrivate;
		using namespace Queries;
		using namespace UE::Audio::Insights::Queries;

		TRACE_CPUPROFILER_EVENT_SCOPE(FAudioModulationDestinationTraceProvider::Find);

		TArray<FAudioModulationInsightsDestination> Destinations;

		const FDeviceData* const DeviceData = FindDeviceData(*this, InFilter.DeviceId);
		if (DeviceData == nullptr)
		{
			return Destinations;
		}

		for (const auto& [DestinationId, DestinationEntry] : *DeviceData)
		{
			if (!DestinationEntry.IsValid())
			{
				continue;
			}

			if (MatchesDestinationFilter(InFilter, DestinationEntry->Name, DestinationEntry->DisplayName, DestinationEntry->DestinationName, static_cast<int64>(DestinationId)))
			{
				Destinations.Add(MakeDestination(*DestinationEntry, DestinationId));
			}
		}

		return Destinations;
	}

	TArray<FAudioInsightsHistorySeries> FAudioModulationDestinationTraceProvider::GetHistory(const FAudioModulationInsightsDestinationFilter& InFilter, TConstArrayView<EAudioModulationInsightsDestinationParameter> InParameters, const double InStartTime, const double InEndTime) const
	{
		using namespace Queries;
		using namespace UE::Audio::Insights::Queries;

		TRACE_CPUPROFILER_EVENT_SCOPE(FAudioModulationDestinationTraceProvider::GetHistory);

		const UE::Audio::Insights::FAudioInsightsCacheManager& CacheManager = IAudioInsightsModule::GetChecked().GetCacheManager();

		FMixHistoryBuilder Builder(IsHistoryTruncated(CacheManager, InStartTime));

		// Same lookback as OnTimingViewTimeMarkerChanged: virtual loop destinations ping at the loop's throttled update interval, up to about 3 seconds
		constexpr double AlivePingLookbackSeconds = 4.0;
		const double ResolveStartTime = InStartTime - AlivePingLookbackSeconds;
		const ::Audio::FDeviceId DeviceId = ResolveDeviceId(*this, InFilter.DeviceId);

		CacheManager.IterateOverRange<FModulationDestinationIsAlivePingMessage>(ModulationDestinationTraceMessageNames::ModulationDestinationIsAlivePing, ResolveStartTime, InEndTime, [DeviceId, &InFilter, &Builder](const FModulationDestinationIsAlivePingMessage& InMessage)
		{
			if (InMessage.DeviceId != DeviceId || !Builder.MarkSeen(InMessage.DestinationId))
			{
				return;
			}

			const FString OwnerDisplayName = UE::Audio::Insights::AudioInsightsUtils::ResolveObjectDisplayName(InMessage.OwnerName);

			if (MatchesDestinationFilter(InFilter, InMessage.OwnerName, OwnerDisplayName, InMessage.DestinationName, static_cast<int64>(InMessage.DestinationId)))
			{
				Builder.AddEntry(InMessage.DestinationId, InMessage.OwnerName, MakeDestinationSeriesDisplayName(OwnerDisplayName, InMessage.DestinationName));
			}
		});

		for (const EAudioModulationInsightsDestinationParameter Parameter : GetUniqueParameters(InParameters))
		{
			const FName ParameterName = GetParameterName(Parameter);

			switch (Parameter)
			{
				case EAudioModulationInsightsDestinationParameter::Value:
					AddDeviceHistoryValues<FUpdateModulationDestinationMessage>(CacheManager, ModulationDestinationTraceMessageNames::UpdateModulationDestination, DeviceId, ParameterName, InStartTime, InEndTime, [](const FUpdateModulationDestinationMessage& InMessage) { return InMessage.Value; }, Builder);
					break;
			}
		}

		return Builder.Build();
	}

} // namespace AudioModulationInsights
