// Copyright Epic Games, Inc. All Rights Reserved.
#include "Providers/AudioEventLogTraceProvider.h"

#include "AudioInsightsTimingViewExtender.h"
#include "Trace/Analyzer.h"
#include "TraceServices/Model/AnalysisSession.h"
#include "TraceServices/ModuleService.h"

#if WITH_EDITOR
#include "AudioInsightsLog.h"
#else
#include "Common/PagedArray.h"
#include "Async/ParallelFor.h"
#endif // WITH_EDITOR

#define LOCTEXT_NAMESPACE "AudioInsights"

namespace UE::Audio::Insights
{
	UE::Trace::IAnalyzer* FAudioEventLogTraceProvider::ConstructAnalyzer(TraceServices::IAnalysisSession& InSession)
	{
		class FAudioEventLogTraceAnalyzer : public FTraceAnalyzerBase
		{
		public:
			FAudioEventLogTraceAnalyzer(TSharedRef<FAudioEventLogTraceProvider> InProvider, TraceServices::IAnalysisSession& InSession)
				: FTraceAnalyzerBase(InProvider)
				, Session(InSession)
			{
			}

			virtual void OnAnalysisBegin(const FOnAnalysisContext& Context) override
			{
				FTraceAnalyzerBase::OnAnalysisBegin(Context);

				UE::Trace::IAnalyzer::FInterfaceBuilder& Builder = Context.InterfaceBuilder;
				Builder.RouteEvent(RouteId_EventLog, "Audio", "EventLog");
				Builder.RouteEvent(RouteId_SoundStart, "Audio", "SoundStart");
				Builder.RouteEvent(RouteId_SoundStop, "Audio", "SoundStop");
			}

			virtual bool OnEvent(uint16 RouteId, EStyle Style, const FOnEventContext& Context) override
			{
				LLM_SCOPE_BYNAME(TEXT("Insights/FAudioEventLogTraceAnalyzer"));

#if WITH_EDITOR
				if (ShouldIgnoreNewEvents())
				{
					return true;
				}
#endif // WITH_EDITOR

				FAudioEventLogMessages& Messages = GetProvider<FAudioEventLogTraceProvider>().TraceMessages;
				switch (RouteId)
				{
					case RouteId_EventLog:
					case RouteId_SoundStart:
					case RouteId_SoundStop:
					{
#if WITH_EDITOR
						CacheMessage<FAudioEventLogMessage>(Context, Messages.AudioEventLogMessages);
#else
						Messages.AudioEventLogMessages.Enqueue(FAudioEventLogMessage(Context));
#endif // WITH_EDITOR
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
				RouteId_EventLog,
				RouteId_SoundStart,
				RouteId_SoundStop
			};

			TraceServices::IAnalysisSession& Session;
		};

		PlayOrderToActorInfoMap.Empty();

		return new FAudioEventLogTraceAnalyzer(AsShared(), InSession);
	}

	FName FAudioEventLogTraceProvider::GetName_Static()
	{
		return "AudioEventLogProvider";
	}

	bool FAudioEventLogTraceProvider::ProcessMessages()
	{
#if WITH_EDITOR
		if (GetTimeControlMethod() != ETimeControlMethod::LatestMessageTime)
		{
			return true;
		}
#endif // WITH_EDITOR

		auto AddEntryFunc = [this](const FAudioEventLogMessage& Msg)
		{
			TSharedPtr<FAudioEventLogDashboardEntry>* ToReturn = nullptr;
			UpdateDeviceEntry(Msg.DeviceId, Msg.MessageID, [&ToReturn, &Msg, this](TSharedPtr<FAudioEventLogDashboardEntry>& Entry)
			{
				if (!Entry.IsValid())
				{
					Entry = CreateNewEntry(Msg);
				}
				else
				{
#if WITH_EDITOR
					UE_LOG(LogAudioInsights, Warning, TEXT("Duplicate entry processed inside FAudioEventLogTraceProvider - each entry should be unique"));
#endif // WITH_EDITOR
					Entry->Timestamp = Msg.Timestamp;
				}

				ToReturn = &Entry;
			});

			return ToReturn;
		};

		ProcessMessageQueue<FAudioEventLogMessage>(TraceMessages.AudioEventLogMessages, AddEntryFunc,
		[](const FAudioEventLogMessage& Msg, TSharedPtr<FAudioEventLogDashboardEntry>* OutEntry)
		{
			// Do nothing - this provider does not clear or alter entries once they are in the log
		});

		return true;
	}

	TSharedPtr<FAudioEventLogDashboardEntry> FAudioEventLogTraceProvider::CreateNewEntry(const FAudioEventLogMessage& Msg)
	{
		TSharedPtr<FAudioEventLogDashboardEntry> Entry = MakeShared<FAudioEventLogDashboardEntry>();

		Entry->MessageID = Msg.MessageID;
		Entry->DeviceId = Msg.DeviceId;
		Entry->Timestamp = Msg.Timestamp;
		Entry->PlayOrder = Msg.PlayOrder;
		Entry->CategoryName = Msg.CategoryName;
		Entry->Category = Msg.CategoryType;
		Entry->EventName = Msg.EventName;
		Entry->Name = Msg.AssetPath;

		// If this message did not provide an actor label, the object may have been destroying when the message was sent
		// Try to locate the actor label using the play order ID
		if (Msg.ActorLabel.IsEmpty())
		{
			if (const FActorInformation* FoundActorInfo = PlayOrderToActorInfoMap.Find(Entry->PlayOrder))
			{
				Entry->ActorLabel = *FoundActorInfo->ActorLabel;
#if WITH_EDITOR
				Entry->ActorIconName = FoundActorInfo->ActorIconName;
#else
				Entry->ActorIconName = NAME_None;
#endif // WITH_EDITOR
			}
			else
			{
				Entry->ActorLabel = LOCTEXT("AudioEventLog_None", "None").ToString();
				Entry->ActorIconName = NAME_None;
			}
		}
		else
		{
			Entry->ActorLabel = Msg.ActorLabel;

#if WITH_EDITOR
			Entry->ActorIconName = FName(Msg.ActorIconName);
#else
			Entry->ActorIconName = NAME_None;
#endif // WITH_EDITOR
			
			// Cache the actor information associated with this PlayOrder ID so we can look it up later
			PlayOrderToActorInfoMap.Add(Entry->PlayOrder, FActorInformation{ Msg.ActorLabel, FName(Msg.ActorIconName) });
		}

		return Entry;
	}
} // namespace UE::Audio::Insights

#undef LOCTEXT_NAMESPACE