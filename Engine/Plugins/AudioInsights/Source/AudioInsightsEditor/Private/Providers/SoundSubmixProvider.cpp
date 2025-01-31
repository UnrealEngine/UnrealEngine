// Copyright Epic Games, Inc. All Rights Reserved.

#include "Providers/SoundSubmixProvider.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AudioInsightsEditorDashboardFactory.h"
#include "AudioInsightsEditorModule.h"
#include "Sound/SoundSubmix.h"

namespace UE::Audio::Insights
{
	FSoundSubmixProvider::FSoundSubmixProvider()
		: TDeviceDataMapTraceProvider<uint32, TSharedPtr<FSoundSubmixAssetDashboardEntry>>(GetName_Static())
	{
	}

	FName FSoundSubmixProvider::GetName_Static()
	{
		return "SubmixesProvider";
	}

	bool FSoundSubmixProvider::ProcessMessages()
	{
		// Helper lambdas
		auto BumpEntryFunc = [this](const FSoundSubmixMessageBase& Msg)
		{
			TSharedPtr<FSoundSubmixAssetDashboardEntry>* ToReturn = nullptr;

			UpdateDeviceEntry(Msg.DeviceId, Msg.SubmixId, [&ToReturn, &Msg](TSharedPtr<FSoundSubmixAssetDashboardEntry>& Entry)
			{
				if (!Entry.IsValid())
				{
					Entry = MakeShared<FSoundSubmixAssetDashboardEntry>();
					Entry->DeviceId = Msg.DeviceId;
					Entry->SubmixId = Msg.SubmixId;
				}

				Entry->Timestamp = Msg.Timestamp;

				*ToReturn = Entry;
			});

			return ToReturn;
		};

		auto GetEntry = [this](const FSoundSubmixMessageBase& Msg)
		{
			return FindDeviceEntry(Msg.DeviceId, Msg.SubmixId);
		};


		// Process messages
		ProcessMessageQueue<FSoundSubmixActivateMessage>(TraceMessages.ActivateMessages, BumpEntryFunc,
		[](const FSoundSubmixActivateMessage& Msg, TSharedPtr<FSoundSubmixAssetDashboardEntry>* OutEntry)
		{
			FSoundSubmixAssetDashboardEntry& EntryRef = *OutEntry->Get();
			EntryRef.Name = *Msg.Name;
		});

		ProcessMessageQueue<FSoundSubmixDeactivateMessage>(TraceMessages.DeactivateMessages, GetEntry,
		[this](const FSoundSubmixDeactivateMessage& Msg, TSharedPtr<FSoundSubmixAssetDashboardEntry>* OutEntry)
		{
			if (OutEntry && (*OutEntry)->Timestamp < Msg.Timestamp)
			{
				FSoundSubmixAssetDashboardEntry& EntryRef = *OutEntry->Get();

				OnSubmixDeactivated.Broadcast(EntryRef.GetObject());

				RemoveDeviceEntry(Msg.DeviceId, Msg.SubmixId);
			}
		});

		ProcessMessageQueue<FSoundSubmixHasActivityMessage>(TraceMessages.HasActivityMessages, GetEntry,
		[](const FSoundSubmixHasActivityMessage& Msg, TSharedPtr<FSoundSubmixAssetDashboardEntry>* OutEntry)
		{
			if (OutEntry)
			{
				FSoundSubmixAssetDashboardEntry& EntryRef = *OutEntry->Get();
				EntryRef.bHasActivity = Msg.bHasActivity;
				EntryRef.Timestamp = Msg.Timestamp;
			}
		});

		return true;
	}

	UE::Trace::IAnalyzer* FSoundSubmixProvider::ConstructAnalyzer(TraceServices::IAnalysisSession& InSession)
	{
		class FSoundSubmixTraceAnalyzer : public FTraceAnalyzerBase
		{
		public:
			FSoundSubmixTraceAnalyzer(TSharedRef<FSoundSubmixProvider> InProvider, TraceServices::IAnalysisSession& InSession)
				: FTraceAnalyzerBase(InProvider)
				, Session(InSession)
			{
			}

			virtual void OnAnalysisBegin(const FOnAnalysisContext& Context) override
			{
				FTraceAnalyzerBase::OnAnalysisBegin(Context);

				UE::Trace::IAnalyzer::FInterfaceBuilder& Builder = Context.InterfaceBuilder;

				Builder.RouteEvent(RouteId_Activate,    "Audio", "SoundSubmixActivate");
				Builder.RouteEvent(RouteId_Deactivate,  "Audio", "SoundSubmixDeactivate");
				Builder.RouteEvent(RouteId_HasActivity, "Audio", "SoundSubmixHasActivity");
			}

			virtual bool OnEvent(uint16 RouteId, EStyle Style, const FOnEventContext& Context) override
			{
				LLM_SCOPE_BYNAME(TEXT("Insights/FSoundSubmixTraceAnalyzer"));

				FSoundSubmixMessages& Messages = GetProvider<FSoundSubmixProvider>().TraceMessages;

				switch (RouteId)
				{
					case RouteId_Activate:
					{
						Messages.ActivateMessages.Enqueue(FSoundSubmixActivateMessage { Context });
						break;
					}

					case RouteId_Deactivate:
					{
						Messages.DeactivateMessages.Enqueue(FSoundSubmixDeactivateMessage{ Context });
						break;
					}

					case RouteId_HasActivity:
					{
						Messages.HasActivityMessages.Enqueue(FSoundSubmixHasActivityMessage{ Context });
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
				RouteId_Deactivate,
				RouteId_HasActivity
			};

			TraceServices::IAnalysisSession& Session;
		};

		return new FSoundSubmixTraceAnalyzer(AsShared(), InSession);
	}
} // namespace UE::Audio::Insights
