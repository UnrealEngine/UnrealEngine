// Copyright Epic Games, Inc. All Rights Reserved.

#include "Providers/SubmixTraceProvider.h"

#include "AudioInsightsModule.h"
#include "Async/ParallelFor.h"
#include "Cache/AudioInsightsCacheManager.h"

#if WITH_EDITOR
#include "AudioDevice.h"
#include "AudioDeviceManager.h"
#else
#include "Common/PagedArray.h"
#endif // WITH_EDITOR

namespace UE::Audio::Insights
{
	namespace FSubmixTraceProviderPrivate
	{
#if !WITH_EDITOR
		template<typename T>
		const T* FindClosestMessageToTimestamp(const TraceServices::TPagedArray<T>& InCachedMessages, const double InTimeMarker, const uint32 InSubmixId)
		{
			const int32 ClosestMessageToTimeStampIndex = TraceServices::PagedArrayAlgo::BinarySearchClosestBy(InCachedMessages, InTimeMarker, [](const T& Msg) { return Msg.Timestamp; });

			// Iterate backwards from TimeMarker until we find the matching SubmixId
			for (auto It = InCachedMessages.GetIteratorFromItem(ClosestMessageToTimeStampIndex); It; --It)
			{
				if (It->SubmixId == InSubmixId)
				{
					return &(*It);
				}
			}

			return nullptr;
		}
#endif // !WITH_EDITOR
	}

	FSubmixTraceProvider::FSubmixTraceProvider()
		: TDeviceDataMapTraceProvider<uint32, TSharedPtr<FSubmixDashboardEntry>>(GetName_Static())
	{
#if WITH_EDITOR
		SubmixAssetProvider.OnAssetAdded.BindRaw(this, &FSubmixTraceProvider::HandleOnSubmixAssetAdded);
		SubmixAssetProvider.OnAssetRemoved.BindRaw(this, &FSubmixTraceProvider::HandleOnSubmixAssetRemoved);
		SubmixAssetProvider.OnAssetListUpdated.BindRaw(this, &FSubmixTraceProvider::HandleOnSubmixAssetListUpdated);
#endif // WITH_EDITOR
	}

	FSubmixTraceProvider::~FSubmixTraceProvider()
	{
#if WITH_EDITOR
		SubmixAssetProvider.OnAssetAdded.Unbind();
		SubmixAssetProvider.OnAssetRemoved.Unbind();
		SubmixAssetProvider.OnAssetListUpdated.Unbind();
#endif // WITH_EDITOR
	}
	
	FName FSubmixTraceProvider::GetName_Static()
	{
		static const FLazyName SubmixTraceProviderName = "SubmixProvider";
		return SubmixTraceProviderName;
	}

	UE::Trace::IAnalyzer* FSubmixTraceProvider::ConstructAnalyzer(TraceServices::IAnalysisSession& InSession)
	{
		class FSubmixTraceAnalyzer : public FTraceAnalyzerBase
		{
		public:
			FSubmixTraceAnalyzer(TSharedRef<FSubmixTraceProvider> InProvider, TraceServices::IAnalysisSession& InSession)
				: FTraceAnalyzerBase(InProvider)
				, Session(InSession)
			{
			}

			virtual void OnAnalysisBegin(const FOnAnalysisContext& Context) override
			{
				FTraceAnalyzerBase::OnAnalysisBegin(Context);

				UE::Trace::IAnalyzer::FInterfaceBuilder& Builder = Context.InterfaceBuilder;

				Builder.RouteEvent(RouteId_Loaded,         "Audio", "SubmixAlivePing");
				Builder.RouteEvent(RouteId_Loaded,         "Audio", "SubmixLoaded");
				Builder.RouteEvent(RouteId_HasActivity,    "Audio", "SubmixHasActivity");
				Builder.RouteEvent(RouteId_EnvelopeValues, "Audio", "SubmixEnvelopeValues");
				Builder.RouteEvent(RouteId_Unloaded,       "Audio", "SubmixUnloaded");
			}

			virtual bool OnEvent(uint16 RouteId, EStyle Style, const FOnEventContext& Context) override
			{
				LLM_SCOPE_BYNAME(TEXT("Insights/FSubmixTraceAnalyzer"));

#if WITH_EDITOR
				if (ShouldIgnoreNewEvents())
				{
					return true;
				}
#endif // WITH_EDITOR

				FSubmixMessages& Messages = GetProvider<FSubmixTraceProvider>().TraceMessages;

				switch (RouteId)
				{
					case RouteId_Loaded:
					{
#if WITH_EDITOR
						CacheMessage<FSubmixLoadedMessage>(Context, Messages.LoadedMessages);
#else
						Messages.LoadedMessages.Enqueue(FSubmixLoadedMessage{ Context });
#endif // WITH_EDITOR
						break;
					}

					case RouteId_HasActivity:
					{
#if WITH_EDITOR
						CacheMessage<FSubmixHasActivityMessage>(Context, Messages.HasActivityMessages);
#else
						Messages.HasActivityMessages.Enqueue(FSubmixHasActivityMessage{ Context });
#endif // WITH_EDITOR
						break;
					}

					case RouteId_EnvelopeValues:
					{
#if WITH_EDITOR
						CacheMessage<FSubmixEnvelopeValuesMessage>(Context, Messages.EnvelopeValuesMessages);
#else
						Messages.EnvelopeValuesMessages.Enqueue(FSubmixEnvelopeValuesMessage{ Context });
#endif // WITH_EDITOR
						break;
					}

					case RouteId_Unloaded:
					{
#if WITH_EDITOR
						CacheMessage<FSubmixUnloadedMessage>(Context, Messages.UnloadedMessages);
#else
						Messages.UnloadedMessages.Enqueue(FSubmixUnloadedMessage{ Context });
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
				RouteId_Loaded,
				RouteId_HasActivity,
				RouteId_EnvelopeValues,
				RouteId_Unloaded
			};

			TraceServices::IAnalysisSession& Session;
		};

		return new FSubmixTraceAnalyzer(AsShared(), InSession);
	}

	bool FSubmixTraceProvider::ProcessMessages()
	{
		if (GetTimeControlMethod() != ETimeControlMethod::LatestMessageTime)
		{
			return true;
		}

		// Helper lambdas
		auto CreateEntry = [this](const FSubmixMessageBase& Msg)
		{
			TSharedPtr<FSubmixDashboardEntry>* ToReturn = nullptr;
			
			UpdateDeviceEntry(Msg.DeviceId, Msg.SubmixId, [&ToReturn, &Msg](TSharedPtr<FSubmixDashboardEntry>& Entry)
			{
				if (!Entry.IsValid())
				{
					Entry = MakeShared<FSubmixDashboardEntry>();
					Entry->SubmixId = Msg.SubmixId;
				}

				Entry->Timestamp = Msg.Timestamp;

				ToReturn = &Entry;
			});

			return ToReturn;
		};

		auto GetEntry = [this](const FSubmixMessageBase& Msg)
		{
			return FindDeviceEntry(Msg.DeviceId, Msg.SubmixId);
		};

		// Process messages
		ProcessMessageQueue<FSubmixLoadedMessage>(TraceMessages.LoadedMessages, CreateEntry,
		[this](const FSubmixLoadedMessage& Msg, TSharedPtr<FSubmixDashboardEntry>* OutEntry)
		{
#if !WITH_EDITOR
			if (SessionCachedMessages.IsValid())
			{
				SessionCachedMessages->LoadedCachedMessages.EmplaceBack(Msg);
			}
#endif // !WITH_EDITOR

			if (OutEntry)
			{
				FSubmixDashboardEntry& EntryRef = *OutEntry->Get();
				EntryRef.Name = Msg.Name;
				EntryRef.AudioMeterInfo->NumChannels = Msg.NumChannels;
				EntryRef.bIsMainSubmix = Msg.bIsMainSubmix;
			}
		});

		ProcessMessageQueue<FSubmixHasActivityMessage>(TraceMessages.HasActivityMessages, GetEntry,
		[this](const FSubmixHasActivityMessage& Msg, TSharedPtr<FSubmixDashboardEntry>* OutEntry)
		{
#if !WITH_EDITOR
			if (SessionCachedMessages.IsValid())
			{
				SessionCachedMessages->HasActivityCachedMessages.EmplaceBack(Msg);
			}
#endif // !WITH_EDITOR

			if (OutEntry)
			{
				FSubmixDashboardEntry& EntryRef = *OutEntry->Get();
				EntryRef.bHasActivity = Msg.bHasActivity;
				EntryRef.Timestamp = Msg.Timestamp;
			}
		});

		ProcessMessageQueue<FSubmixEnvelopeValuesMessage>(TraceMessages.EnvelopeValuesMessages, GetEntry,
		[this](const FSubmixEnvelopeValuesMessage& Msg, TSharedPtr<FSubmixDashboardEntry>* OutEntry)
		{
#if !WITH_EDITOR
			if (SessionCachedMessages.IsValid())
			{
				SessionCachedMessages->EnvelopeValuesCachedMessages.EmplaceBack(Msg);
			}
#endif // !WITH_EDITOR
				
			if (OutEntry)
			{
				FSubmixDashboardEntry& EntryRef = *OutEntry->Get();

				EntryRef.AudioMeterInfo->EnvelopeValues = Msg.EnvelopeValues;
				EntryRef.Timestamp = Msg.Timestamp;
			}
		});

		ProcessMessageQueue<FSubmixUnloadedMessage>(TraceMessages.UnloadedMessages, GetEntry,
		[this](const FSubmixUnloadedMessage& Msg, TSharedPtr<FSubmixDashboardEntry>* OutEntry)
		{
#if !WITH_EDITOR
			if (SessionCachedMessages.IsValid())
			{
				SessionCachedMessages->UnloadedCachedMessages.EmplaceBack(Msg);
			}
#endif // !WITH_EDITOR

			if (OutEntry && (*OutEntry)->Timestamp < Msg.Timestamp)
			{
				RemoveDeviceEntry(Msg.DeviceId, Msg.SubmixId);
			}
		});

		return true;
	}

#if WITH_EDITOR
	void FSubmixTraceProvider::RequestEntriesUpdate()
	{
		SubmixAssetProvider.RequestEntriesUpdate();
	}

	void FSubmixTraceProvider::HandleOnSubmixAssetAdded(const TSharedPtr<FSubmixDashboardEntry>& InSubmixDashboardEntry)
	{
		if (const FAudioDeviceManager* DeviceManager = FAudioDeviceManager::Get())
		{
			const TArray<FAudioDevice*> AudioDevices = DeviceManager->GetAudioDevices();

			for (const FAudioDevice* AudioDevice : AudioDevices)
			{
				if (AudioDevice)
				{
					const TSharedPtr<FSubmixDashboardEntry>* FoundSubmixDashboardEntry = FindDeviceEntry(AudioDevice->DeviceID, InSubmixDashboardEntry->SubmixId);

					if (FoundSubmixDashboardEntry == nullptr)
					{
						UpdateDeviceEntry(AudioDevice->DeviceID, InSubmixDashboardEntry->SubmixId, [&InSubmixDashboardEntry](TSharedPtr<FSubmixDashboardEntry>& Entry)
						{
							if (!Entry.IsValid())
							{
								Entry = InSubmixDashboardEntry;
							}
						});
					}

					OnSubmixAssetAdded.ExecuteIfBound();
				}
			}
		}
	}

	void FSubmixTraceProvider::HandleOnSubmixAssetRemoved(const uint32 InSubmixId)
	{
		if (const FAudioDeviceManager* DeviceManager = FAudioDeviceManager::Get())
		{
			const TArray<FAudioDevice*> AudioDevices = DeviceManager->GetAudioDevices();

			for (const FAudioDevice* AudioDevice : AudioDevices)
			{
				if (AudioDevice)
				{
					RemoveDeviceEntry(AudioDevice->DeviceID, InSubmixId);

					OnSubmixAssetRemoved.ExecuteIfBound();
				}
			}
		}
	}

	void FSubmixTraceProvider::HandleOnSubmixAssetListUpdated(const TArray<TSharedPtr<FSubmixDashboardEntry>>& InSubmixAssetEntries)
	{
		const FAudioDeviceManager* DeviceManager = FAudioDeviceManager::Get();

		if (DeviceManager == nullptr)
		{
			return;
		}

		DeviceDataMap.Reset();

		for (const FAudioDevice* AudioDevice : DeviceManager->GetAudioDevices())
		{
			if (AudioDevice == nullptr)
			{
				continue;
			}

			for (const auto& SubmixDashboardEntry : InSubmixAssetEntries)
			{
				const TSharedPtr<FSubmixDashboardEntry>* FoundSubmixDashboardEntry = FindDeviceEntry(AudioDevice->DeviceID, SubmixDashboardEntry->SubmixId);

				if (FoundSubmixDashboardEntry == nullptr)
				{
					UpdateDeviceEntry(AudioDevice->DeviceID, SubmixDashboardEntry->SubmixId, [&SubmixDashboardEntry](TSharedPtr<FSubmixDashboardEntry>& Entry)
					{
						if (!Entry.IsValid())
						{
							Entry = SubmixDashboardEntry;
						}
					});
				}
			}
		}

		OnSubmixAssetListUpdated.ExecuteIfBound();
	}
#else
	void FSubmixTraceProvider::InitSessionCachedMessages(TraceServices::IAnalysisSession& InSession)
	{
		SessionCachedMessages = MakeUnique<FSubmixSessionCachedMessages>(InSession);
	}
#endif // WITH_EDITOR

	void FSubmixTraceProvider::OnTimingViewTimeMarkerChanged(double TimeMarker)
	{
		using namespace FSubmixTraceProviderPrivate;

#if !WITH_EDITOR
		if (!SessionCachedMessages.IsValid())
		{
			return;
		}
#endif // !WITH_EDITOR

		DeviceDataMap.Empty();

		// Collect all the submix loaded messages registered until this point in time 
		auto ProcessSubmixLoadedMessage = [this](const FSubmixLoadedMessage& Msg)
		{
			UpdateDeviceEntry(Msg.DeviceId, Msg.SubmixId, [&Msg](TSharedPtr<FSubmixDashboardEntry>& Entry)
			{
				if (!Entry.IsValid())
				{
					Entry = MakeShared<FSubmixDashboardEntry>();
					Entry->SubmixId = Msg.SubmixId;
				}

				Entry->Timestamp = Msg.Timestamp;

				Entry->Name = *Msg.Name;
				Entry->AudioMeterInfo->NumChannels = Msg.NumChannels;
				Entry->bIsMainSubmix = Msg.bIsMainSubmix;
			});

		};

#if WITH_EDITOR
		const FAudioInsightsCacheManager& CacheManager = FAudioInsightsModule::GetChecked().GetCacheManager();
		CacheManager.IterateTo<FSubmixLoadedMessage>(SubmixMessageNames::SubmixLoaded, TimeMarker, [&ProcessSubmixLoadedMessage](const FSubmixLoadedMessage& SubmixLoadedCachedMessage)
		{
			ProcessSubmixLoadedMessage(SubmixLoadedCachedMessage);
		});

#else
		for (const FSubmixLoadedMessage& SubmixLoadedCachedMessage : SessionCachedMessages->LoadedCachedMessages)
		{
			if (SubmixLoadedCachedMessage.Timestamp > TimeMarker)
			{
				break;
			}

			ProcessSubmixLoadedMessage(SubmixLoadedCachedMessage);
		}
#endif // WITH_EDITOR

		// Selectively remove loaded messages collected in the step above by knowing which submixes were unloaded.
		// With this we will know what are the available submixes at this point in time.
		auto ProcessSubmixUnloadedMessage = [this](const FSubmixUnloadedMessage& Msg)
		{
			auto* OutEntry = FindDeviceEntry(Msg.DeviceId, Msg.SubmixId);

			if (OutEntry && (*OutEntry)->Timestamp < Msg.Timestamp)
			{
				RemoveDeviceEntry(Msg.DeviceId, Msg.SubmixId);
			}
		};

#if WITH_EDITOR
		CacheManager.IterateTo<FSubmixUnloadedMessage>(SubmixMessageNames::SubmixUnloaded, TimeMarker, [&ProcessSubmixUnloadedMessage](const FSubmixUnloadedMessage& SubmixUnloadedCachedMessage)
		{
			ProcessSubmixUnloadedMessage(SubmixUnloadedCachedMessage);
		});
#else
		for (const FSubmixUnloadedMessage& SubmixUnloadedCachedMessage : SessionCachedMessages->UnloadedCachedMessages)
		{
			if (SubmixUnloadedCachedMessage.Timestamp > TimeMarker)
			{
				break;
			}

			ProcessSubmixUnloadedMessage(SubmixUnloadedCachedMessage);
		}
#endif // WITH_EDITOR

		const FDeviceData* DeviceData = FindFilteredDeviceData();
		if (DeviceData)
		{
			// Collect has activity messages from submixes (based on active submixes SubmixId)
			struct CachedEntryInfo
			{
				TOptional<FSubmixHasActivityMessage> HasActivityMessage;
				TOptional<FSubmixEnvelopeValuesMessage> EnvelopeValuesMessage;
			};

			TArray<uint32> SubmixIdArray;
			(*DeviceData).GenerateKeyArray(SubmixIdArray);

			TArray<CachedEntryInfo> CachedEntryInfos;
			CachedEntryInfos.SetNum(SubmixIdArray.Num());

			ParallelFor(SubmixIdArray.Num(),
#if WITH_EDITOR
			[&SubmixIdArray, &CachedEntryInfos, &CacheManager, TimeMarker, this](const int32 Index)
#else
			[&SubmixIdArray, &CachedEntryInfos, TimeMarker, this](const int32 Index)
#endif // WITH_EDITOR
			{
				const uint32 SubmixId = SubmixIdArray[Index];

				// HasActivity
#if WITH_EDITOR
				const FSubmixHasActivityMessage* FoundHasActivityCachedMessage = CacheManager.FindClosestMessage<FSubmixHasActivityMessage>(SubmixMessageNames::SubmixHasActivity, TimeMarker, SubmixId);
#else
				const FSubmixHasActivityMessage* FoundHasActivityCachedMessage = FindClosestMessageToTimestamp(SessionCachedMessages->HasActivityCachedMessages, TimeMarker, SubmixId);
#endif // WITH_EDITOR
				if (FoundHasActivityCachedMessage)
				{
					CachedEntryInfos[Index].HasActivityMessage = *FoundHasActivityCachedMessage;
				}

				// EnvelopeValues
#if WITH_EDITOR
				const FSubmixEnvelopeValuesMessage* FoundEnvelopeValuesCachedMessage = CacheManager.FindClosestMessage<FSubmixEnvelopeValuesMessage>(SubmixMessageNames::SubmixEnvelopeValues, TimeMarker, SubmixId);
#else
				const FSubmixEnvelopeValuesMessage* FoundEnvelopeValuesCachedMessage = FindClosestMessageToTimestamp(SessionCachedMessages->EnvelopeValuesCachedMessages, TimeMarker, SubmixId);
#endif // WITH_EDITOR
				if (FoundEnvelopeValuesCachedMessage)
				{
					CachedEntryInfos[Index].EnvelopeValuesMessage = *FoundEnvelopeValuesCachedMessage;
				}
			});

			// Update the device entries with the collected info
			for (const CachedEntryInfo& CachedEntryInfo : CachedEntryInfos)
			{
				if (CachedEntryInfo.HasActivityMessage.IsSet())
				{
					const FSubmixHasActivityMessage& HasActivityMessage = CachedEntryInfo.HasActivityMessage.GetValue();

					UpdateDeviceEntry(HasActivityMessage.DeviceId, HasActivityMessage.SubmixId, [&HasActivityMessage](TSharedPtr<FSubmixDashboardEntry>& Entry)
					{
						if (!Entry.IsValid())
						{
							Entry = MakeShared<FSubmixDashboardEntry>();
							Entry->SubmixId = HasActivityMessage.SubmixId;
						}

						Entry->Timestamp = HasActivityMessage.Timestamp;

						Entry->bHasActivity = HasActivityMessage.bHasActivity;
					});
				}
				if (CachedEntryInfo.EnvelopeValuesMessage.IsSet())
				{
					const FSubmixEnvelopeValuesMessage& EnvelopeValuesMessage = CachedEntryInfo.EnvelopeValuesMessage.GetValue();

					UpdateDeviceEntry(EnvelopeValuesMessage.DeviceId, EnvelopeValuesMessage.SubmixId, [&EnvelopeValuesMessage](TSharedPtr<FSubmixDashboardEntry>& Entry)
					{
						if (!Entry.IsValid())
						{
							Entry = MakeShared<FSubmixDashboardEntry>();
							Entry->SubmixId = EnvelopeValuesMessage.SubmixId;
						}

						Entry->Timestamp = EnvelopeValuesMessage.Timestamp;

						Entry->AudioMeterInfo->NumChannels = EnvelopeValuesMessage.EnvelopeValues.Num();
						for (const auto& EnvelopeValue : EnvelopeValuesMessage.EnvelopeValues)
						{
							Entry->AudioMeterInfo->EnvelopeValues.Emplace(EnvelopeValue);
						}
					});
				}
			}
		}

		// Call parent method to update LastMessageId
		FTraceProviderBase::OnTimingViewTimeMarkerChanged(TimeMarker);
	}

#if WITH_EDITOR
	void FSubmixTraceProvider::OnTimeControlMethodReset()
	{
		SubmixAssetProvider.RequestEntriesUpdate();
	}
#endif // WITH_EDITOR
} // namespace UE::Audio::Insights
