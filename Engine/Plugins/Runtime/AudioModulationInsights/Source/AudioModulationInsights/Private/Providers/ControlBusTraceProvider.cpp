// Copyright Epic Games, Inc. All Rights Reserved.
#include "ControlBusTraceProvider.h"

#include "AudioInsightsUtils.h"
#include "Cache/AudioInsightsCacheManager.h"
#include "IAudioInsightsModule.h"
#include "Trace/Analyzer.h"
#include "TraceServices/Model/AnalysisSession.h"

namespace AudioModulationInsights
{
	FName FControlBusTraceProvider::GetName_Static()
	{
		return "ControlBusProvider";
	}

	TSharedPtr<FControlBusDashboardEntry>* FControlBusTraceProvider::GetEntry(const FControlBusMessageBase& InControlBusMessage)
	{
		TSharedPtr<FControlBusDashboardEntry>& FoundEntry = FindOrAddDeviceEntry(InControlBusMessage.DeviceId, InControlBusMessage.ControlBusId);

		if (!FoundEntry.IsValid())
		{
			FoundEntry = MakeShared<FControlBusDashboardEntry>();
			FoundEntry->DeviceId = InControlBusMessage.DeviceId;
			FoundEntry->ControlBusId = InControlBusMessage.ControlBusId;
		}

		return &FoundEntry;
	}

	void FControlBusTraceProvider::ProcessActivateMessage(const FControlBusActivateMessage& InControlBusMessage, const TSharedPtr<FControlBusDashboardEntry>* const OutControlBusDashboardEntry)
	{
		if (!OutControlBusDashboardEntry || !OutControlBusDashboardEntry->IsValid())
		{
			return;
		}

		FControlBusDashboardEntry& ControlBusEntry = *OutControlBusDashboardEntry->Get();

		ControlBusEntry.Timestamp = InControlBusMessage.Timestamp;
		ControlBusEntry.DeviceId = InControlBusMessage.DeviceId;
		ControlBusEntry.ControlBusId = InControlBusMessage.ControlBusId;

		ensure((!InControlBusMessage.BusName.IsEmpty()));
		ensure((!InControlBusMessage.ParamName.IsEmpty()));

		ControlBusEntry.Name = InControlBusMessage.BusName;
		ControlBusEntry.DisplayName = UE::Audio::Insights::AudioInsightsUtils::ResolveObjectDisplayName(ControlBusEntry.Name);
		ControlBusEntry.ParamName = InControlBusMessage.ParamName;
	}

	void FControlBusTraceProvider::ProcessUpdateMessage(const FControlBusUpdateMessage& InControlBusMessage, const TSharedPtr<FControlBusDashboardEntry>* const OutControlBusDashboardEntry)
	{
		if (!OutControlBusDashboardEntry || !OutControlBusDashboardEntry->IsValid())
		{
			return;
		}

		// DeviceId and ControlBusId has already been set by ProcessActivateMessage, so we only need to update the timestamp and value here
		FControlBusDashboardEntry& ControlBusEntry = *OutControlBusDashboardEntry->Get();
		ControlBusEntry.Timestamp = InControlBusMessage.Timestamp;
		ControlBusEntry.Value = InControlBusMessage.Value;
	}

	void FControlBusTraceProvider::ProcessDeactivateMessage(const FControlBusDeactivateMessage& InControlBusMessage, const TSharedPtr<FControlBusDashboardEntry>* const OutControlBusDashboardEntry)
	{
		if (!OutControlBusDashboardEntry || !OutControlBusDashboardEntry->IsValid())
		{
			return;
		}
	
		if (OutControlBusDashboardEntry->Get()->Timestamp < InControlBusMessage.Timestamp)
		{
			RemoveDeviceEntry(InControlBusMessage.DeviceId, InControlBusMessage.ControlBusId);
		}
	}

	bool FControlBusTraceProvider::ProcessMessages()
	{
		ProcessMessageQueue<FControlBusActivateMessage>(TraceMessages.ActivateMessages,
			[this](const FControlBusMessageBase& Msg) 
			{ 
				return GetEntry(Msg);
			},
			[this](const FControlBusActivateMessage& Msg, TSharedPtr<FControlBusDashboardEntry>* const OutEntry)
			{
				ProcessActivateMessage(Msg, OutEntry);
			});

		ProcessMessageQueue<FControlBusDeactivateMessage>(TraceMessages.DeactivateMessages, 
			[this](const FControlBusMessageBase& Msg)
			{
				return FindDeviceEntry(Msg.DeviceId, Msg.ControlBusId);
			},
			[this](const FControlBusDeactivateMessage& Msg, TSharedPtr<FControlBusDashboardEntry>* OutEntry)
			{
				ProcessDeactivateMessage(Msg, OutEntry);
			});

		ProcessMessageQueue<FControlBusUpdateMessage>(TraceMessages.UpdateMessages,
			[this](const FControlBusMessageBase& Msg)
			{
				return FindDeviceEntry(Msg.DeviceId, Msg.ControlBusId);
			},
			[this](const FControlBusUpdateMessage& Msg, TSharedPtr<FControlBusDashboardEntry>* const OutEntry)
			{
				ProcessUpdateMessage(Msg, OutEntry);
			});

		return true;
	}

	UE::Trace::IAnalyzer* FControlBusTraceProvider::ConstructAnalyzer(TraceServices::IAnalysisSession& InSession)
	{
		class FControlBusTraceAnalyzer : public UE::Audio::Insights::FTraceProviderBase::FTraceAnalyzerBase
		{
		public:
			FControlBusTraceAnalyzer(TSharedRef<FControlBusTraceProvider> InProvider, TraceServices::IAnalysisSession& InSession)
				: UE::Audio::Insights::FTraceProviderBase::FTraceAnalyzerBase(InProvider)
				, Session(InSession)
			{
			}

			virtual void OnAnalysisBegin(const UE::Trace::IAnalyzer::FOnAnalysisContext& Context) override
			{
				UE::Audio::Insights::FTraceProviderBase::FTraceAnalyzerBase::OnAnalysisBegin(Context);

				UE::Trace::IAnalyzer::FInterfaceBuilder& Builder = Context.InterfaceBuilder;
				Builder.RouteEvent(RouteId_Activate, "Audio", "ControlBusActivate");
				Builder.RouteEvent(RouteId_ActivePing, "Audio", "ControlBusActivePing");
				Builder.RouteEvent(RouteId_Deactivate, "Audio", "ControlBusDeactivate");
				Builder.RouteEvent(RouteId_Update, "Audio", "ControlBusUpdate");
			}

			virtual bool OnHandleEvent(uint16 RouteId, UE::Trace::IAnalyzer::EStyle Style, const UE::Trace::IAnalyzer::FOnEventContext& Context) override
			{
				LLM_SCOPE_BYNAME(TEXT("Insights/FControlBusTraceAnalyzer"));

				FControlBusMessages& Messages = GetProvider<FControlBusTraceProvider>().TraceMessages;
				switch (RouteId)
				{
					case RouteId_Activate:
					case RouteId_ActivePing:
					{
						CacheMessage<FControlBusActivateMessage>(Context, Messages.ActivateMessages);
						break;
					}

					case RouteId_Deactivate:
					{
						CacheMessage<FControlBusDeactivateMessage>(Context, Messages.DeactivateMessages);
						break;
					}

					case RouteId_Update:
					{
						CacheMessage<FControlBusUpdateMessage>(Context, Messages.UpdateMessages);
						break;
					}

					default:
					{
						return OnEventFailure(RouteId, Style, Context);
					}
				}

				const double Timestamp = Context.EventTime.AsSeconds(Context.EventData.GetValue<uint64>("Timestamp"));

				{
					TraceServices::FAnalysisSessionEditScope SessionEditScope(Session);
					Session.UpdateDurationSeconds(Timestamp);
				}

				return OnEventSuccess(RouteId, Style, Context);
			}

		private:
			enum : uint16
			{
				RouteId_Activate,
				RouteId_ActivePing,
				RouteId_Deactivate,
				RouteId_Update
			};

			TraceServices::IAnalysisSession& Session;
		};

		return new FControlBusTraceAnalyzer(AsShared(), InSession);
	}

	void FControlBusTraceProvider::OnTimingViewTimeMarkerChanged(const double InTimeMarker)
	{
		DeviceDataMap.Empty();

		const UE::Audio::Insights::FAudioInsightsCacheManager& AudioInsightsCacheManager = IAudioInsightsModule::GetChecked().GetCacheManager();

		AudioInsightsCacheManager.IterateTo<FControlBusActivateMessage>(ControlBusMessageNames::Activate, InTimeMarker, [this](const FControlBusActivateMessage& InControlBusMessage)
		{
			TSharedPtr<FControlBusDashboardEntry>* const ControlBusDashboardEntry = GetEntry(InControlBusMessage);
			ProcessActivateMessage(InControlBusMessage, ControlBusDashboardEntry);
		});

		AudioInsightsCacheManager.IterateTo<FControlBusDeactivateMessage>(ControlBusMessageNames::Deactivate, InTimeMarker, [this, InTimeMarker](const FControlBusDeactivateMessage& InControlBusMessage)
		{
			TSharedPtr<FControlBusDashboardEntry>* const ControlBusDashboardEntry = FindDeviceEntry(InControlBusMessage.DeviceId, InControlBusMessage.ControlBusId);
			ProcessDeactivateMessage(InControlBusMessage, ControlBusDashboardEntry);
		});

		const FDeviceData* const DeviceData = FindFilteredDeviceData();
		if (DeviceData)
		{
			for (auto& DeviceEntry : *DeviceData)
			{
				// Find the update message associated with this control bus
				const FControlBusUpdateMessage* const ControlBusUpdateMessage = AudioInsightsCacheManager.FindClosestMessage<FControlBusUpdateMessage>(ControlBusMessageNames::Update, InTimeMarker, DeviceEntry.Key);
				if (ControlBusUpdateMessage)
				{
					ProcessUpdateMessage(*ControlBusUpdateMessage, &DeviceEntry.Value);
				}
			}
		}

		// Call parent method to update LastMessageId
		FTraceProviderBase::OnTimingViewTimeMarkerChanged(InTimeMarker);
	}

	void FControlBusTraceProvider::OnTimeControlMethodReset()
	{
		// When leaving the cache here, we intentionally clear entries, to avoid deactivated runtime control buses staying in the dashboard
		// Since control buses update regularly, any active runtime control buses will be added back in within ProcessMessages()
		Reset();
	}

} // namespace AudioModulationInsights
