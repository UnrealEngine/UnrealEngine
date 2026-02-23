// Copyright Epic Games, Inc. All Rights Reserved.
#include "Providers/OutputMeterTraceProvider.h"

#include "Async/ParallelFor.h"
#include "AudioInsightsModule.h"
#include "Cache/AudioInsightsCacheManager.h"
#include "Trace/Analyzer.h"
#include "TraceServices/Model/AnalysisSession.h"

namespace UE::Audio::Insights
{
	FName FOutputMeterTraceProvider::GetName_Static()
	{
		return "OutputMeterProvider";
	}

	UE::Trace::IAnalyzer* FOutputMeterTraceProvider::ConstructAnalyzer(TraceServices::IAnalysisSession& InSession)
	{
		class FOutputMeterTraceAnalyzer : public FTraceAnalyzerBase
		{
		public:
			FOutputMeterTraceAnalyzer(TSharedRef<FOutputMeterTraceProvider> InProvider, TraceServices::IAnalysisSession& InSession)
				: FTraceAnalyzerBase(InProvider)
				, Session(InSession)
			{
			}

			virtual void OnAnalysisBegin(const FOnAnalysisContext& Context) override
			{
				FTraceAnalyzerBase::OnAnalysisBegin(Context);

				UE::Trace::IAnalyzer::FInterfaceBuilder& Builder = Context.InterfaceBuilder;
				
				Builder.RouteEvent(RouteId_MainSubmixLoaded, "Audio", "MainSubmixLoaded");
				Builder.RouteEvent(RouteId_TruePeakMaxValue, "Audio", "MainSubmixTruePeakMaxValue");
				Builder.RouteEvent(RouteId_LKFSValues,       "Audio", "MainSubmixLKFSValues");
			}

			virtual bool OnHandleEvent(uint16 RouteId, EStyle Style, const FOnEventContext& Context) override
			{
				LLM_SCOPE_BYNAME(TEXT("Insights/FOutputMeterTraceAnalyzer"));

				FOutputMeterMessages& Messages = GetProvider<FOutputMeterTraceProvider>().TraceMessages;
				
				switch (RouteId)
				{
					case RouteId_MainSubmixLoaded:
					{
						CacheMessage<FOutputMeterMainSubmixLoadedMessage>(Context, Messages.MainSubmixLoadedMessages);
						break;
					}

					case RouteId_TruePeakMaxValue:
					{
						CacheMessage<FOutputMeterTruePeakMessage>(Context, Messages.TruePeakMessages);
						break;
					}

					case RouteId_LKFSValues:
					{
						CacheMessage<FOutputMeterLKFSValuesMessage>(Context, Messages.LKFSValuesMessages);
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
				RouteId_MainSubmixLoaded,
				RouteId_TruePeakMaxValue,
				RouteId_LKFSValues
			};

			TraceServices::IAnalysisSession& Session;
		};

		return new FOutputMeterTraceAnalyzer(AsShared(), InSession);
	}

	bool FOutputMeterTraceProvider::ProcessMessages()
	{
		auto CreateEntryFunc = [this](const FOutputMeterMessageBase& Msg)
		{
			TSharedPtr<FOutputMeterDashboardEntry>* ToReturn = nullptr;
			UpdateDeviceEntry(Msg.DeviceId, Msg.SubmixId, [&ToReturn, &Msg](TSharedPtr<FOutputMeterDashboardEntry>& Entry)
			{
				if (!Entry.IsValid())
				{
					Entry = MakeShared<FOutputMeterDashboardEntry>();
					Entry->DeviceId  = Msg.DeviceId;
					Entry->SubmixId = Msg.SubmixId;
				}
				Entry->Timestamp = Msg.Timestamp;

				ToReturn = &Entry;
			});

			return ToReturn;
		};

		auto GetEntryFunc = [this](const FOutputMeterMessageBase& Msg)
		{
			return FindDeviceEntry(Msg.DeviceId, Msg.SubmixId);
		};

		ProcessMessageQueue<FOutputMeterMainSubmixLoadedMessage>(TraceMessages.MainSubmixLoadedMessages, CreateEntryFunc,
		[this](const FOutputMeterMainSubmixLoadedMessage& Msg, TSharedPtr<FOutputMeterDashboardEntry>* OutEntry)
		{
		});

		ProcessMessageQueue<FOutputMeterTruePeakMessage>(TraceMessages.TruePeakMessages, GetEntryFunc,
		[this](const FOutputMeterTruePeakMessage& Msg, TSharedPtr<FOutputMeterDashboardEntry>* OutEntry)
		{
			if (OutEntry)
			{
				FOutputMeterDashboardEntry& EntryRef = *OutEntry->Get();
				EntryRef.TruePeakMaxValueDb = Msg.TruePeakMaxValueDb;
			}
		});

		ProcessMessageQueue<FOutputMeterLKFSValuesMessage>(TraceMessages.LKFSValuesMessages, GetEntryFunc,
		[this](const FOutputMeterLKFSValuesMessage& Msg, TSharedPtr<FOutputMeterDashboardEntry>* OutEntry)
		{
			if (OutEntry)
			{
				FOutputMeterDashboardEntry& EntryRef = *OutEntry->Get();
				EntryRef.LongTermLoudness  = Msg.LongTermLoudness;
				EntryRef.ShortTermLoudness = Msg.ShortTermLoudness;
				EntryRef.MomentaryLoudness = Msg.MomentaryLoudness;
				EntryRef.LoudnessRangeLowerBound = Msg.LoudnessRangeLowerBound;
				EntryRef.LoudnessRangeUpperBound = Msg.LoudnessRangeUpperBound;
			}
		});

		return true;
	}

	void FOutputMeterTraceProvider::OnTimingViewTimeMarkerChanged(double TimeMarker)
	{
		// Helper lambdas
		auto ProcessOutputMeterMessage = [this](const FOutputMeterMainSubmixLoadedMessage& OutputMeterCachedMessage)
		{
			UpdateDeviceEntry(OutputMeterCachedMessage.DeviceId, OutputMeterCachedMessage.SubmixId, [&OutputMeterCachedMessage](TSharedPtr<FOutputMeterDashboardEntry>& Entry)
			{
				if (!Entry.IsValid())
				{
					Entry = MakeShared<FOutputMeterDashboardEntry>();
					Entry->DeviceId  = OutputMeterCachedMessage.DeviceId;
					Entry->SubmixId = OutputMeterCachedMessage.SubmixId;
				}
				
				Entry->Timestamp = OutputMeterCachedMessage.Timestamp;
			});
		};

		// Process cached messages
		DeviceDataMap.Empty();

		const FAudioInsightsCacheManager& CacheManager = FAudioInsightsModule::GetChecked().GetCacheManager();

		// Main submix loaded cached messages
		CacheManager.IterateTo<FOutputMeterMainSubmixLoadedMessage>(OutputMeterMessageNames::MainSubmixLoaded, TimeMarker, [&ProcessOutputMeterMessage](const FOutputMeterMainSubmixLoadedMessage& OutputMeterMainSubmixLoadedMessage)
		{
			ProcessOutputMeterMessage(OutputMeterMainSubmixLoadedMessage);
		});

		CollectParamsForTimestamp(TimeMarker);

		// Call parent method to update LastMessageId
		FTraceProviderBase::OnTimingViewTimeMarkerChanged(TimeMarker);
	}

	void FOutputMeterTraceProvider::CollectParamsForTimestamp(const double InTimeMarker)
	{
		const FDeviceData* DeviceData = FindFilteredDeviceData();
		if (DeviceData == nullptr)
		{
			return;
		}

		// Collect update messages from output meter (based on submix id)
		struct CachedEntryInfo
		{
			TOptional<FOutputMeterTruePeakMessage> TruePeakMessage;
			TOptional<FOutputMeterLKFSValuesMessage> LKFSValuesMessage;
		};

		TArray<uint32> MainSubmixIdArray;
		DeviceData->GenerateKeyArray(MainSubmixIdArray);

		TArray<CachedEntryInfo> CachedEntryInfos;
		CachedEntryInfos.SetNum(MainSubmixIdArray.Num());

		const FAudioInsightsCacheManager& CacheManager = FAudioInsightsModule::GetChecked().GetCacheManager();

		ParallelFor(MainSubmixIdArray.Num(), [&MainSubmixIdArray, &CachedEntryInfos, &CacheManager, InTimeMarker, this](const int32 Index)
		{
			const uint32 MainSubmixId = MainSubmixIdArray[Index];

			// TruePeak
			const FOutputMeterTruePeakMessage* FoundTruePeakCachedMessage = CacheManager.FindClosestMessage<FOutputMeterTruePeakMessage>(OutputMeterMessageNames::TruePeak, InTimeMarker, MainSubmixId);
			if (FoundTruePeakCachedMessage)
			{
				CachedEntryInfos[Index].TruePeakMessage = *FoundTruePeakCachedMessage;
			}

			// LKFSValues
			const FOutputMeterLKFSValuesMessage* FoundLKFSValuesCachedMessage = CacheManager.FindClosestMessage<FOutputMeterLKFSValuesMessage>(OutputMeterMessageNames::LKFSValues, InTimeMarker, MainSubmixId);
			if (FoundLKFSValuesCachedMessage)
			{
				CachedEntryInfos[Index].LKFSValuesMessage = *FoundLKFSValuesCachedMessage;
			}
		});

		// Update the device entries with the collected info
		for (const CachedEntryInfo& CachedEntryInfo : CachedEntryInfos)
		{
			// TruePeak
			if (CachedEntryInfo.TruePeakMessage.IsSet())
			{
				const FOutputMeterTruePeakMessage& OutputMeterTruePeakMessage = CachedEntryInfo.TruePeakMessage.GetValue();

				UpdateDeviceEntry(OutputMeterTruePeakMessage.DeviceId, OutputMeterTruePeakMessage.SubmixId, [&OutputMeterTruePeakMessage](TSharedPtr<FOutputMeterDashboardEntry>& Entry)
				{
					if (ensure(Entry.IsValid()))
					{
						Entry->Timestamp = OutputMeterTruePeakMessage.Timestamp;
						Entry->TruePeakMaxValueDb = OutputMeterTruePeakMessage.TruePeakMaxValueDb;
					}
				});
			}

			// LKFSValues
			if (CachedEntryInfo.LKFSValuesMessage.IsSet())
			{
				const FOutputMeterLKFSValuesMessage& OutputMeterLKFSValuesMessage = CachedEntryInfo.LKFSValuesMessage.GetValue();

				UpdateDeviceEntry(OutputMeterLKFSValuesMessage.DeviceId, OutputMeterLKFSValuesMessage.SubmixId, [&OutputMeterLKFSValuesMessage](TSharedPtr<FOutputMeterDashboardEntry>& Entry)
				{
					if (ensure(Entry.IsValid()))
					{
						Entry->Timestamp = OutputMeterLKFSValuesMessage.Timestamp;
						Entry->LongTermLoudness  = OutputMeterLKFSValuesMessage.LongTermLoudness;
						Entry->ShortTermLoudness = OutputMeterLKFSValuesMessage.ShortTermLoudness;
						Entry->MomentaryLoudness = OutputMeterLKFSValuesMessage.MomentaryLoudness;
						Entry->LoudnessRangeLowerBound = OutputMeterLKFSValuesMessage.LoudnessRangeLowerBound;
						Entry->LoudnessRangeUpperBound = OutputMeterLKFSValuesMessage.LoudnessRangeUpperBound;
					}
				});
			}
		}
	}
} // namespace UE::Audio::Insights
