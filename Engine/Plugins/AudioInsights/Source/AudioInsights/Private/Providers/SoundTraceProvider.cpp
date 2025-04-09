// Copyright Epic Games, Inc. All Rights Reserved.
#include "Providers/SoundTraceProvider.h"

#include "AudioInsightsModule.h"
#include "Messages/MixerSourceTraceMessages.h"
#include "Trace/Analyzer.h"
#include "TraceServices/Model/AnalysisSession.h"

#if !WITH_EDITOR
#include "Common/PagedArray.h"
#include "Async/ParallelFor.h"
#endif // !WITH_EDITOR

#define LOCTEXT_NAMESPACE "AudioInsights"

namespace UE::Audio::Insights
{
	namespace FSoundTraceProviderPrivate
	{
		const FString MetaSoundDisplayName			{ LOCTEXT("AudioDashboard_Sounds_EntryType_MetaSound", "MetaSounds").ToString() };
		const FString SoundCueDisplayName			{ LOCTEXT("AudioDashboard_Sounds_EntryType_SoundCues", "Sound Cues").ToString() };
		const FString SoundWaveDisplayName			{ LOCTEXT("AudioDashboard_Sounds_EntryType_SoundWaves", "Sound Waves").ToString() };
		const FString ProceduralSourceDisplayName	{ LOCTEXT("AudioDashboard_Sounds_EntryType_ProceduralSources", "Procedural Sources").ToString() };
		const FString SoundCueTemplateName			{ LOCTEXT("AudioDashboard_Sounds_EntryType_SoundCueTemplate", "Sound Cue Templates").ToString() };
		const FString UncategorizedSoundName		{ LOCTEXT("AudioDashboard_Sounds_EntryType_SoundCueTemplate", "Others").ToString() };

		FSoundDashboardEntry& CastEntry(IDashboardDataTreeViewEntry& InData)
		{
			return static_cast<FSoundDashboardEntry&>(InData);
		};

		FString GetEntryTypeDisplayName(const ESoundDashboardEntryType EntryType)
		{
			switch (EntryType)
			{
				case ESoundDashboardEntryType::MetaSound:
					return MetaSoundDisplayName;
				case ESoundDashboardEntryType::SoundCue:
					return SoundCueDisplayName;
				case ESoundDashboardEntryType::SoundWave:
					return SoundWaveDisplayName;
				case ESoundDashboardEntryType::ProceduralSource:
					return ProceduralSourceDisplayName;
				case ESoundDashboardEntryType::SoundCueTemplate:
					return SoundCueTemplateName;
			}

			return UncategorizedSoundName;
		}

		bool EntryTypeHasSoundWaveEntries(const ESoundDashboardEntryType EntryType)
		{
			switch (EntryType)
			{
				case ESoundDashboardEntryType::SoundCue:
				case ESoundDashboardEntryType::SoundCueTemplate:
					return true;

				case ESoundDashboardEntryType::MetaSound:
				case ESoundDashboardEntryType::ProceduralSource:
				case ESoundDashboardEntryType::SoundWave:
					return false;
				}

			return true;
		}

		void UpdateParameterEntry(const FMixerSourceParameterMessage& Msg, const float DataPoint, ::Audio::TCircularAudioBuffer<FDataPoint>& OutDataPoints, TArray<int32, TInlineAllocator<64>>& OutEntriesWithPoppedDataPoints)
		{
			if (!OutEntriesWithPoppedDataPoints.Contains(Msg.PlayOrder))
			{
				OutDataPoints.Pop(OutDataPoints.Num());
				OutEntriesWithPoppedDataPoints.Add(Msg.PlayOrder);
			}

			OutDataPoints.Push({ Msg.Timestamp, DataPoint });
		}

		//////////////////////////////////////////////////////////////////////////////////////////////////////////////
		// Finds an Asset entry inside a Category entry, which will hold a collection of Active Sound instances that are all the same Asset
		void GetAssetEntry(const TSharedPtr<FSoundDashboardEntry>* CategoryEntry, const FString& AssetName, TSharedPtr<FSoundDashboardEntry>& OutAssetEntry)
		{
			OutAssetEntry = nullptr;
			if (CategoryEntry == nullptr || !CategoryEntry->IsValid())
			{
				return;
			}

			TSharedPtr<IDashboardDataTreeViewEntry>* AssetEntry = CategoryEntry->Get()->Children.FindByPredicate([&AssetName](TSharedPtr<IDashboardDataTreeViewEntry> ChildEntry)
			{
				FSoundDashboardEntry& NewEntry = CastEntry(*ChildEntry.Get());
				return NewEntry.Name == AssetName;
			});

			if (AssetEntry == nullptr || !AssetEntry->IsValid())
			{
				return;
			}

			OutAssetEntry = StaticCastSharedPtr<FSoundDashboardEntry>(*AssetEntry);
		}

		//////////////////////////////////////////////////////////////////////////////////////////////////////////////
		// Finds an Active Sound entry inside a Category entry
		void FindActiveSoundEntryInCategory(const TSharedPtr<FSoundDashboardEntry>* CategoryEntry, const FString& AssetName, const uint32 ActiveSoundPlayOrder, TSharedPtr<FSoundDashboardEntry>& OutActiveSoundEntry)
		{
			OutActiveSoundEntry = nullptr;
			if (CategoryEntry == nullptr || !CategoryEntry->IsValid())
			{
				return;
			}

			TSharedPtr<IDashboardDataTreeViewEntry>* AssetEntry = CategoryEntry->Get()->Children.FindByPredicate([&AssetName](TSharedPtr<IDashboardDataTreeViewEntry> ChildEntry)
			{
				FSoundDashboardEntry& NewEntry = CastEntry(*ChildEntry.Get());
				return NewEntry.Name == AssetName;
			});

			if (AssetEntry == nullptr || !AssetEntry->IsValid())
			{
				return;
			}

			TSharedPtr<IDashboardDataTreeViewEntry>* ActiveSoundEntry = AssetEntry->Get()->Children.FindByPredicate([ActiveSoundPlayOrder](TSharedPtr<IDashboardDataTreeViewEntry> ChildEntry)
			{
				FSoundDashboardEntry& NewEntry = CastEntry(*ChildEntry.Get());
				return NewEntry.PlayOrder == ActiveSoundPlayOrder;
			});

			if (ActiveSoundEntry == nullptr || !ActiveSoundEntry->IsValid())
			{
				return;
			}

			OutActiveSoundEntry = StaticCastSharedPtr<FSoundDashboardEntry>(*ActiveSoundEntry);
		}

		//////////////////////////////////////////////////////////////////////////////////////////////////////////////
		// Will return either the Active Sound entry or the child SoundWave entry depending on the sound's EntryType
		FSoundDashboardEntry* FindSoundEntryForActiveSound(const uint32 SoundWavePlayOrder, const TSharedPtr<FSoundDashboardEntry>* ActiveSoundEntry)
		{
			if (ActiveSoundEntry == nullptr || !ActiveSoundEntry->IsValid())
			{
				return nullptr;
			}

			if (!EntryTypeHasSoundWaveEntries((*ActiveSoundEntry)->EntryType))
			{
				return ActiveSoundEntry->Get();
			}

			for (TSharedPtr<IDashboardDataTreeViewEntry> SoundWaveEntry : (*ActiveSoundEntry)->Children)
			{
				if (SoundWaveEntry == nullptr || !SoundWaveEntry.IsValid())
				{
					continue;
				}

				FSoundDashboardEntry* SoundWaveEntryCast = static_cast<FSoundDashboardEntry*>(SoundWaveEntry.Get());
				if (SoundWaveEntryCast->PlayOrder == SoundWavePlayOrder)
				{
					return SoundWaveEntryCast;
				}
			}

			return nullptr;
		}

#if !WITH_EDITOR
		template<typename T>
		const T* FindClosestMessageToTimestamp(const TraceServices::TPagedArray<T>& InCachedMessages, const double InTimeMarker, const uint32 InPlayOrder)
		{
			const int32 ClosestMessageToTimeStampIndex = TraceServices::PagedArrayAlgo::BinarySearchClosestBy(InCachedMessages, InTimeMarker, [](const T& Msg) { return Msg.Timestamp; });

			// Iterate backwards from TimeMarker until we find the matching PlayOrder
			for (auto It = InCachedMessages.GetIteratorFromItem(ClosestMessageToTimeStampIndex); It; --It)
			{
				if (It->ActiveSoundPlayOrder == InPlayOrder)
				{
					return &(*It);
				}
			}

			return nullptr;
		}
#endif // !WITH_EDITOR
	}

	FSoundTraceProvider::FSoundTraceProvider()
		: TDeviceDataMapTraceProvider<ESoundDashboardEntryType, TSharedPtr<FSoundDashboardEntry>>(GetName_Static())
	{
		InitLambdas();
	}

	FName FSoundTraceProvider::GetName_Static()
	{
		static const FLazyName SoundTraceProviderName = "SoundProvider";
		return SoundTraceProviderName;
	}

	UE::Trace::IAnalyzer* FSoundTraceProvider::ConstructAnalyzer(TraceServices::IAnalysisSession& InSession)
	{
		class FSoundTraceAnalyzer : public FTraceAnalyzerBase
		{
		public:
			FSoundTraceAnalyzer(TSharedRef<FSoundTraceProvider> InProvider, TraceServices::IAnalysisSession& InSession)
				: FTraceAnalyzerBase(InProvider)
				, Session(InSession)
			{
			}

			virtual void OnAnalysisBegin(const FOnAnalysisContext& Context) override
			{
				FTraceAnalyzerBase::OnAnalysisBegin(Context);

				UE::Trace::IAnalyzer::FInterfaceBuilder& Builder = Context.InterfaceBuilder;

				Builder.RouteEvent(RouteId_ActiveSoundStart,	"Audio", "SoundStart");
				Builder.RouteEvent(RouteId_SoundWaveStart,		"Audio", "SoundWaveStart");
				Builder.RouteEvent(RouteId_Stop,				"Audio", "SoundStop");
				Builder.RouteEvent(RouteId_Priority,			"Audio", "SoundPriority");
				Builder.RouteEvent(RouteId_Distance,			"Audio", "SoundDistance");
				Builder.RouteEvent(RouteId_Amplitude,			"Audio", "MixerSourceEnvelope");
				Builder.RouteEvent(RouteId_Volume,				"Audio", "MixerSourceVolume");
				Builder.RouteEvent(RouteId_Pitch,				"Audio", "MixerSourcePitch");
			}

			virtual bool OnEvent(uint16 RouteId, EStyle Style, const FOnEventContext& Context) override
			{
				LLM_SCOPE_BYNAME(TEXT("Insights/FSoundTraceAnalyzer"));

				FSoundMessages& Messages = GetProvider<FSoundTraceProvider>().TraceMessages;

				switch (RouteId)
				{
					case RouteId_ActiveSoundStart:
					{
						Messages.ActiveSoundStartMessages.Enqueue(FSoundStartMessage{ Context });
						break;
					}

					case RouteId_SoundWaveStart:
					{
						Messages.SoundWaveStartMessages.Enqueue(FSoundWaveStartMessage(Context));
						break;
					}

					case RouteId_Stop:
					{
						Messages.StopMessages.Enqueue(FSoundStopMessage{ Context });
						break;
					}

					case RouteId_Priority:
					{
						Messages.PriorityMessages.Enqueue(FSoundPriorityMessage{ Context });
						break;
					}

					case RouteId_Distance:
					{
						Messages.DistanceMessages.Enqueue(FSoundDistanceMessage{ Context });
						break;
					}

					case RouteId_Amplitude:
					{
						Messages.AmplitudeMessages.Enqueue(FMixerSourceEnvelopeMessage{ Context });
						break;
					}

					case RouteId_Volume:
					{
						Messages.VolumeMessages.Enqueue(FMixerSourceVolumeMessage{ Context });
						break;
					}

					case RouteId_Pitch:
					{
						Messages.PitchMessages.Enqueue(FMixerSourcePitchMessage{ Context });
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
				RouteId_ActiveSoundStart,
				RouteId_SoundWaveStart,
				RouteId_Stop,
				RouteId_Priority,
				RouteId_Distance,
				RouteId_Amplitude,
				RouteId_Volume,
				RouteId_Pitch
			};

			TraceServices::IAnalysisSession& Session;
		};

		ActiveSoundToEntryKeysMap.Empty();
		EntriesTimingOut.Empty();

		return new FSoundTraceAnalyzer(AsShared(), InSession);
	}

#if !WITH_EDITOR
	void FSoundTraceProvider::InitSessionCachedMessages(TraceServices::IAnalysisSession& InSession)
	{
		SessionCachedMessages = MakeUnique<FSoundSessionCachedMessages>(InSession);
	}
#endif // !WITH_EDITOR

	bool FSoundTraceProvider::ProcessMessages()
	{
		// Helper lambdas
		TSharedPtr<FSoundDashboardEntry> ActiveSoundEntryReturn = nullptr;
		auto GetActiveSoundEntryFromStartMessage = [this, &ActiveSoundEntryReturn](const FSoundWaveStartMessage& Msg) -> TSharedPtr<FSoundDashboardEntry>*
		{
			GetActiveSoundEntryFromIDs(Msg.ActiveSoundPlayOrder, Msg.DeviceId, ActiveSoundEntryReturn);
			return &ActiveSoundEntryReturn;
		};

		TSharedPtr<FSoundDashboardEntry> ParamReturn = nullptr;
		auto GetActiveSoundEntryFromParameterMessage = [this, &ParamReturn](const FMixerSourceParameterMessage& Msg) -> TSharedPtr<FSoundDashboardEntry>*
		{
			GetActiveSoundEntryFromIDs(Msg.ActiveSoundPlayOrder, Msg.DeviceId, ParamReturn);
			return &ParamReturn;
		};

		TSharedPtr<FSoundDashboardEntry> SoundEntryReturn = nullptr;
		auto GetSoundEntryFromStopMessage = [this, &SoundEntryReturn](const FSoundStopMessage& Msg) -> TSharedPtr<FSoundDashboardEntry>*
		{
			GetActiveSoundEntryFromIDs(Msg.PlayOrder, Msg.DeviceId, SoundEntryReturn);
			return &SoundEntryReturn;
		};

		// Process messages
		ProcessMessageQueue<FSoundStartMessage>(TraceMessages.ActiveSoundStartMessages, GetOrCreateActiveSoundEntry,
		[this](const FSoundStartMessage& Msg, const TSharedPtr<FSoundDashboardEntry>* OutActiveSoundEntry)
		{
			if (OutActiveSoundEntry == nullptr || !OutActiveSoundEntry->IsValid())
			{
				return;
			}

#if !WITH_EDITOR
			if (SessionCachedMessages.IsValid())
			{
				SessionCachedMessages->StartCachedMessages.EmplaceBack(Msg);
			}
#endif // !WITH_EDITOR

			FSoundDashboardEntry& ActiveSoundEntryRef = *OutActiveSoundEntry->Get();
			ActiveSoundEntryRef.Name = *Msg.Name;
			ActiveSoundEntryRef.EntryType = Msg.EntryType;
		});

		ProcessMessageQueue<FSoundWaveStartMessage>(TraceMessages.SoundWaveStartMessages, GetActiveSoundEntryFromStartMessage,
		[this](const FSoundWaveStartMessage& Msg, const TSharedPtr<FSoundDashboardEntry>* OutActiveSoundEntry)
		{
			if (OutActiveSoundEntry == nullptr || !OutActiveSoundEntry->IsValid())
			{
				return;
			}

			if (!FSoundTraceProviderPrivate::EntryTypeHasSoundWaveEntries((*OutActiveSoundEntry)->EntryType))
			{
				return;
			}

#if !WITH_EDITOR
			if (SessionCachedMessages.IsValid())
			{
				SessionCachedMessages->SoundWaveStartCachedMessages.EmplaceBack(Msg);
			}
#endif // !WITH_EDITOR
			
			TSharedPtr<FSoundDashboardEntry> SoundWaveEntry = MakeShared<FSoundDashboardEntry>();
			SoundWaveEntry->DeviceId = Msg.DeviceId;
			SoundWaveEntry->PlayOrder = Msg.PlayOrder;
			SoundWaveEntry->Timestamp = Msg.Timestamp;
			SoundWaveEntry->Name = *Msg.Name;
			SoundWaveEntry->EntryType = Msg.EntryType;
			
			(*OutActiveSoundEntry)->Children.Add(SoundWaveEntry);
		});

		TArray<int32, TInlineAllocator<64>> EntriesWithPoppedDataPoints;

		ProcessMessageQueue<FSoundPriorityMessage>(TraceMessages.PriorityMessages, GetActiveSoundEntryFromParameterMessage,
		[this, &EntriesWithPoppedDataPoints](const FSoundPriorityMessage& Msg, const TSharedPtr<FSoundDashboardEntry>* OutActiveSoundEntry)
		{
			FSoundDashboardEntry* SoundEntry = FSoundTraceProviderPrivate::FindSoundEntryForActiveSound(Msg.PlayOrder, OutActiveSoundEntry);
			if (SoundEntry == nullptr)
			{
				return;
			}

#if !WITH_EDITOR
			if (SessionCachedMessages.IsValid())
			{
				SessionCachedMessages->PriorityCachedMessages.EmplaceBack(Msg);
			}
#endif // !WITH_EDITOR

			FSoundTraceProviderPrivate::UpdateParameterEntry(Msg, Msg.Priority, SoundEntry->PriorityDataPoints, EntriesWithPoppedDataPoints);
		});
		EntriesWithPoppedDataPoints.Reset();

		ProcessMessageQueue<FSoundDistanceMessage>(TraceMessages.DistanceMessages, GetActiveSoundEntryFromParameterMessage,
		[this, &EntriesWithPoppedDataPoints](const FSoundDistanceMessage& Msg, const TSharedPtr<FSoundDashboardEntry>* OutActiveSoundEntry)
		{
			FSoundDashboardEntry* SoundEntry = FSoundTraceProviderPrivate::FindSoundEntryForActiveSound(Msg.PlayOrder, OutActiveSoundEntry);
			if (SoundEntry == nullptr)
			{
				return;
			}

#if !WITH_EDITOR
			if (SessionCachedMessages.IsValid())
			{
				SessionCachedMessages->DistanceCachedMessages.EmplaceBack(Msg);
			}
#endif // !WITH_EDITOR

			FSoundTraceProviderPrivate::UpdateParameterEntry(Msg, Msg.Distance, SoundEntry->DistanceDataPoints, EntriesWithPoppedDataPoints);
		});
		EntriesWithPoppedDataPoints.Reset();

		ProcessMessageQueue<FMixerSourceEnvelopeMessage>(TraceMessages.AmplitudeMessages, GetActiveSoundEntryFromParameterMessage,
		[this, &EntriesWithPoppedDataPoints](const FMixerSourceEnvelopeMessage& Msg, const TSharedPtr<FSoundDashboardEntry>* OutActiveSoundEntry)
		{
			FSoundDashboardEntry* SoundEntry = FSoundTraceProviderPrivate::FindSoundEntryForActiveSound(Msg.PlayOrder, OutActiveSoundEntry);
			if (SoundEntry == nullptr)
			{
				return;
			}

#if !WITH_EDITOR
			if (SessionCachedMessages.IsValid())
			{
				SessionCachedMessages->AmplitudeCachedMessages.EmplaceBack(Msg);
			}
#endif // !WITH_EDITOR

			FSoundTraceProviderPrivate::UpdateParameterEntry(Msg, Msg.Envelope, SoundEntry->AmplitudeDataPoints, EntriesWithPoppedDataPoints);
		});
		EntriesWithPoppedDataPoints.Reset();

		ProcessMessageQueue<FMixerSourceVolumeMessage>(TraceMessages.VolumeMessages, GetActiveSoundEntryFromParameterMessage,
		[this, &EntriesWithPoppedDataPoints](const FMixerSourceVolumeMessage& Msg, const TSharedPtr<FSoundDashboardEntry>* OutActiveSoundEntry)
		{
			FSoundDashboardEntry* SoundEntry = FSoundTraceProviderPrivate::FindSoundEntryForActiveSound(Msg.PlayOrder, OutActiveSoundEntry);
			if (SoundEntry == nullptr)
			{
				return;
			}

#if !WITH_EDITOR
			if (SessionCachedMessages.IsValid())
			{
				SessionCachedMessages->VolumeCachedMessages.EmplaceBack(Msg);
			}
#endif // !WITH_EDITOR

			FSoundTraceProviderPrivate::UpdateParameterEntry(Msg, Msg.Volume, SoundEntry->VolumeDataPoints, EntriesWithPoppedDataPoints);
		});
		EntriesWithPoppedDataPoints.Reset();

		ProcessMessageQueue<FMixerSourcePitchMessage>(TraceMessages.PitchMessages, GetActiveSoundEntryFromParameterMessage,
		[this, &EntriesWithPoppedDataPoints](const FMixerSourcePitchMessage& Msg, const TSharedPtr<FSoundDashboardEntry>* OutActiveSoundEntry)
		{
			FSoundDashboardEntry* SoundEntry = FSoundTraceProviderPrivate::FindSoundEntryForActiveSound(Msg.PlayOrder, OutActiveSoundEntry);
			if (SoundEntry == nullptr)
			{
				return;
			}

#if !WITH_EDITOR
			if (SessionCachedMessages.IsValid())
			{
				SessionCachedMessages->PitchCachedMessages.EmplaceBack(Msg);
			}
#endif // !WITH_EDITOR

			FSoundTraceProviderPrivate::UpdateParameterEntry(Msg, Msg.Pitch, SoundEntry->PitchDataPoints, EntriesWithPoppedDataPoints);
		});

		ProcessMessageQueue<FSoundStopMessage>(TraceMessages.StopMessages, GetSoundEntryFromStopMessage,
		[this](const FSoundStopMessage& Msg, const TSharedPtr<FSoundDashboardEntry>* OutActiveSoundEntry)
		{
#if !WITH_EDITOR
			if (SessionCachedMessages.IsValid())
			{
				SessionCachedMessages->StopCachedMessages.EmplaceBack(Msg);
			}
#endif // !WITH_EDITOR

			if (OutActiveSoundEntry && OutActiveSoundEntry->IsValid() && (*OutActiveSoundEntry)->Timestamp < Msg.Timestamp)
			{
				static constexpr double DashboardTimeoutTime = 3.0;
				(*OutActiveSoundEntry)->TimeoutTimestamp = FPlatformTime::Seconds() + DashboardTimeoutTime;
				EntriesTimingOut.Push(SoundMessageIDs{ Msg.DeviceId, Msg.PlayOrder });
			}
		});

		return true;
	}

	bool FSoundTraceProvider::ProcessManuallyUpdatedEntries()
	{
		// Timeout old dashboard entries
		const double CurrentTimeStamp = FPlatformTime::Seconds();

		int32 NumToTrim = 0;
		for (const SoundMessageIDs SoundMessageIDs : EntriesTimingOut)
		{
			TSharedPtr<FSoundDashboardEntry> ActiveSoundEntry = nullptr;
			GetActiveSoundEntryFromIDs(SoundMessageIDs.PlayOrder, SoundMessageIDs.DeviceId, ActiveSoundEntry);

			if (!ActiveSoundEntry.IsValid())
			{
				NumToTrim++;
				continue;
			}

			if (ActiveSoundEntry->TimeoutTimestamp <= CurrentTimeStamp)
			{
				RemoveActiveSoundEntry(SoundMessageIDs.DeviceId, ActiveSoundEntry);
				NumToTrim++;
			}
			else
			{
				break;
			}
		}

		if (NumToTrim >= 0)
		{
			EntriesTimingOut.RemoveAt(0, NumToTrim, EAllowShrinking::No);
			return true;
		}

		return false;
	}

	void FSoundTraceProvider::InitLambdas()
	{
		GetOrCreateActiveSoundEntry = [this](const FSoundStartMessage& Msg)
		{
			TSharedPtr<FSoundDashboardEntry>* ReturnedSoundEntry = nullptr;

			UpdateDeviceEntry(Msg.DeviceId, Msg.EntryType, [this, &ReturnedSoundEntry, &Msg](TSharedPtr<FSoundDashboardEntry>& CategoryEntry)
			{
				if (!CategoryEntry.IsValid())
				{
					CategoryEntry = MakeShared<FSoundDashboardEntry>();
					CategoryEntry->DeviceId = Msg.DeviceId;
					CategoryEntry->EntryType = Msg.EntryType;
					CategoryEntry->Name = FSoundTraceProviderPrivate::GetEntryTypeDisplayName(Msg.EntryType);
				}

				TSharedPtr<IDashboardDataTreeViewEntry>* AssetEntry = CategoryEntry->Children.FindByPredicate([&Msg](TSharedPtr<IDashboardDataTreeViewEntry> ChildEntry)
				{
					FSoundDashboardEntry& NewEntry = FSoundTraceProviderPrivate::CastEntry(*ChildEntry.Get());
					return NewEntry.Name == Msg.Name;
				});

				TSharedPtr<FSoundDashboardEntry> NewAssetEntry = nullptr;
				if (AssetEntry == nullptr || !AssetEntry->IsValid())
				{
					NewAssetEntry = MakeShared<FSoundDashboardEntry>();
					NewAssetEntry->DeviceId = Msg.DeviceId;
					NewAssetEntry->EntryType = Msg.EntryType;
					NewAssetEntry->Name = Msg.Name;

					CategoryEntry->Children.Add(NewAssetEntry);
				}
				else
				{
					NewAssetEntry = StaticCastSharedPtr<FSoundDashboardEntry>(*AssetEntry);
				}

				TSharedPtr<IDashboardDataTreeViewEntry>* SoundEntry = NewAssetEntry->Children.FindByPredicate([&Msg](TSharedPtr<IDashboardDataTreeViewEntry> ChildEntry)
				{
					FSoundDashboardEntry& NewEntry = FSoundTraceProviderPrivate::CastEntry(*ChildEntry.Get());
					return NewEntry.PlayOrder == Msg.PlayOrder;
				});

				if (SoundEntry == nullptr || !SoundEntry->IsValid())
				{
					TSharedPtr<FSoundDashboardEntry> NewEntry = MakeShared<FSoundDashboardEntry>();
					NewEntry->DeviceId = Msg.DeviceId;
					NewEntry->PlayOrder = Msg.PlayOrder;

					NewAssetEntry->Children.Add(NewEntry);

					ActiveSoundToEntryKeysMap.Add(Msg.PlayOrder, SoundEntryKeys{ Msg.EntryType, Msg.Name });

					ReturnedSoundEntry = &NewEntry;
				}
				else
				{
					TSharedPtr<FSoundDashboardEntry> NewEntry = StaticCastSharedPtr<FSoundDashboardEntry>(*SoundEntry);
					if (NewEntry->TimeoutTimestamp != INVALID_TIMEOUT)
					{
						NewEntry->TimeoutTimestamp = INVALID_TIMEOUT;

						EntriesTimingOut.RemoveAll([&Msg](const SoundMessageIDs& SoundMessageIDs)
						{
							return Msg.DeviceId == SoundMessageIDs.DeviceId && Msg.PlayOrder == SoundMessageIDs.PlayOrder;
						});
					}
					ReturnedSoundEntry = &NewEntry;
				}

				if (ReturnedSoundEntry == nullptr)
				{
					return;
				}

				(*ReturnedSoundEntry)->Timestamp = Msg.Timestamp;
			});

			return ReturnedSoundEntry;
		};
	}

	void FSoundTraceProvider::GetActiveSoundEntryFromIDs(const uint32 ActiveSoundPlayOrder, const ::Audio::FDeviceId DeviceId, TSharedPtr<FSoundDashboardEntry>& OutActiveSoundEntry)
	{
		const SoundEntryKeys* SoundEntryKeys = ActiveSoundToEntryKeysMap.Find(ActiveSoundPlayOrder);
		if (SoundEntryKeys == nullptr)
		{
			return;
		}

		TSharedPtr<FSoundDashboardEntry>* CategoryEntry = FindDeviceEntry(DeviceId, SoundEntryKeys->EntryType);

		FSoundTraceProviderPrivate::FindActiveSoundEntryInCategory(CategoryEntry, SoundEntryKeys->AssetName, ActiveSoundPlayOrder, OutActiveSoundEntry);
	}

	void FSoundTraceProvider::RemoveActiveSoundEntry(const ::Audio::FDeviceId DeviceId, TSharedPtr<FSoundDashboardEntry> OutActiveSoundEntry)
	{
		if (!OutActiveSoundEntry.IsValid())
		{
			return;
		}

		const uint32 ActiveSoundPlayOrder = OutActiveSoundEntry->PlayOrder;
		const SoundEntryKeys* SoundEntryKeys = ActiveSoundToEntryKeysMap.Find(ActiveSoundPlayOrder);

		if (SoundEntryKeys == nullptr)
		{
			return;
		}

		TSharedPtr<FSoundDashboardEntry>* CategoryEntry = FindDeviceEntry(DeviceId, SoundEntryKeys->EntryType);

		// First remove the entry from the asset name
		TSharedPtr<FSoundDashboardEntry> AssetEntry = nullptr;
		FSoundTraceProviderPrivate::GetAssetEntry(CategoryEntry, SoundEntryKeys->AssetName, AssetEntry);
		if (AssetEntry == nullptr || !AssetEntry.IsValid())
		{
			return;
		}

		AssetEntry->Children.Remove(OutActiveSoundEntry);

		if (AssetEntry->Children.Num() == 0)
		{
			(*CategoryEntry)->Children.Remove(AssetEntry);

			if ((*CategoryEntry)->Children.Num() == 0)
			{
				RemoveDeviceEntry(DeviceId, OutActiveSoundEntry->EntryType);
			}
		}

		ActiveSoundToEntryKeysMap.Remove(ActiveSoundPlayOrder);
	}

#if !WITH_EDITOR
	void FSoundTraceProvider::OnTimingViewTimeMarkerChanged(double TimeMarker)
	{
		using namespace FSoundTraceProviderPrivate;

		if (!SessionCachedMessages.IsValid())
		{
			return;
		}

		DeviceDataMap.Empty();

		TSharedPtr<FSoundDashboardEntry> SoundEntryReturn = nullptr;
		auto GetActiveSoundEntryFromStopMessage = [this, &SoundEntryReturn](const FSoundStopMessage& Msg) -> TSharedPtr<FSoundDashboardEntry>*
		{
			GetActiveSoundEntryFromIDs(Msg.PlayOrder, Msg.DeviceId, SoundEntryReturn);
			return &SoundEntryReturn;
		};

		TSharedPtr<FSoundDashboardEntry> ParamReturn = nullptr;
		auto GetActiveSoundEntryFromParameterMessage = [this, &ParamReturn](const FMixerSourceParameterMessage& Msg) -> TSharedPtr<FSoundDashboardEntry>*
		{
			GetActiveSoundEntryFromIDs(Msg.ActiveSoundPlayOrder, Msg.DeviceId, ParamReturn);
			return &ParamReturn;
		};

		// Collect all the start messages registered until this point in time 
		TSharedPtr<FSoundDashboardEntry>* ReturnedSoundEntry = nullptr;
		for (const FSoundStartMessage& StartCachedMessage : SessionCachedMessages->StartCachedMessages)
		{
			if (StartCachedMessage.Timestamp > TimeMarker)
			{
				break;
			}

			TSharedPtr<FSoundDashboardEntry>* ActiveSoundEntry = GetOrCreateActiveSoundEntry(StartCachedMessage);
			if (ActiveSoundEntry == nullptr || !ActiveSoundEntry->IsValid())
			{
				continue;
			}

			FSoundDashboardEntry& EntryRef = *ActiveSoundEntry->Get();
			EntryRef.Name = *StartCachedMessage.Name;
			EntryRef.EntryType = StartCachedMessage.EntryType;
		}

		////////////////////////////////////////
		// Add all soundwave start messages registered until this point in time 
		TSharedPtr<FSoundDashboardEntry> ParentSoundEntryReturn = nullptr;
		for (const FSoundWaveStartMessage& SoundWaveStartCachedMessage : SessionCachedMessages->SoundWaveStartCachedMessages)
		{
			if (SoundWaveStartCachedMessage.Timestamp > TimeMarker)
			{
				break;
			}

			if (!FSoundTraceProviderPrivate::EntryTypeHasSoundWaveEntries(SoundWaveStartCachedMessage.EntryType))
			{
				return;
			}

			GetActiveSoundEntryFromIDs(SoundWaveStartCachedMessage.ActiveSoundPlayOrder, SoundWaveStartCachedMessage.DeviceId, ParentSoundEntryReturn);

			if (!ParentSoundEntryReturn->IsValid())
			{
				return;
			}

			TSharedPtr<FSoundDashboardEntry> ChildEntry = MakeShared<FSoundDashboardEntry>();
			ChildEntry->DeviceId = SoundWaveStartCachedMessage.DeviceId;
			ChildEntry->PlayOrder = SoundWaveStartCachedMessage.PlayOrder;
			ChildEntry->Timestamp = SoundWaveStartCachedMessage.Timestamp;
			ChildEntry->Name = *SoundWaveStartCachedMessage.Name;
			ChildEntry->EntryType = SoundWaveStartCachedMessage.EntryType;

			ParentSoundEntryReturn->Children.Add(ChildEntry);
		}

		// Selectively remove start messages collected in the step above by knowing which sounds were stopped.
		// With this we will know what are the active sounds at this point in time.
		for (const FSoundStopMessage& StopCachedMessage : SessionCachedMessages->StopCachedMessages)
		{
			if (StopCachedMessage.Timestamp > TimeMarker)
			{
				break;
			}

			TSharedPtr<FSoundDashboardEntry>* ActiveSoundEntry = GetActiveSoundEntryFromStopMessage(StopCachedMessage);

			if (ActiveSoundEntry && ActiveSoundEntry->IsValid() && (*ActiveSoundEntry)->Timestamp < StopCachedMessage.Timestamp)
			{
				RemoveActiveSoundEntry(StopCachedMessage.DeviceId, *ActiveSoundEntry);
			}
		}
		
		// For now we only retrieve information from AudioDeviceId 1 (main device in standalone games)
		const FDeviceData* DeviceData = DeviceDataMap.Find(1);
		if (DeviceData)
		{
			// Collect messages (volume, pitch, etc.) from active sounds (based on active sounds's PlayOrder)
			struct CachedEntryInfo
			{
				FSoundPriorityMessage PriorityMessage;
				FSoundDistanceMessage DistanceMessage;
				FMixerSourceEnvelopeMessage AmplitudeMessage;
				FMixerSourceVolumeMessage VolumeMessage;
				FMixerSourcePitchMessage PitchMessage;
			};

			TArray<uint32> PlayOrderArray;
			ActiveSoundToEntryKeysMap.GetKeys(PlayOrderArray);

			TArray<CachedEntryInfo> CachedEntryInfos;
			CachedEntryInfos.SetNumUninitialized(PlayOrderArray.Num());

			// Using ParallelFor to speed-up the cached messages retrieval, using a traditional for loop is unacceptably slower, specially in large traces.
			ParallelFor(PlayOrderArray.Num(), 
			[&PlayOrderArray, &CachedEntryInfos, TimeMarker, this](const int32 Index)
			{
				const uint32 PlayOrder = PlayOrderArray[Index];

				// Priority
				const FSoundPriorityMessage* FoundPriorityCachedMessage = FindClosestMessageToTimestamp(SessionCachedMessages->PriorityCachedMessages, TimeMarker, PlayOrder);
				if (FoundPriorityCachedMessage)
				{
					CachedEntryInfos[Index].PriorityMessage = *FoundPriorityCachedMessage;
				}

				// Distance
				const FSoundDistanceMessage* FoundDistanceCachedMessage = FindClosestMessageToTimestamp(SessionCachedMessages->DistanceCachedMessages, TimeMarker, PlayOrder);
				if (FoundDistanceCachedMessage)
				{
					CachedEntryInfos[Index].DistanceMessage = *FoundDistanceCachedMessage;
				}

				// Amplitude
				const FMixerSourceEnvelopeMessage* FoundAmplitudeCachedMessage = FindClosestMessageToTimestamp(SessionCachedMessages->AmplitudeCachedMessages, TimeMarker, PlayOrder);
				if (FoundAmplitudeCachedMessage)
				{
					CachedEntryInfos[Index].AmplitudeMessage = *FoundAmplitudeCachedMessage;
				}

				// Volume
				const FMixerSourceVolumeMessage* FoundVolumeCachedMessage = FindClosestMessageToTimestamp(SessionCachedMessages->VolumeCachedMessages, TimeMarker, PlayOrder);
				if (FoundVolumeCachedMessage)
				{
					CachedEntryInfos[Index].VolumeMessage = *FoundVolumeCachedMessage;
				}

				// Pitch
				const FMixerSourcePitchMessage* FoundPitchCachedMessage = FindClosestMessageToTimestamp(SessionCachedMessages->PitchCachedMessages, TimeMarker, PlayOrder);
				if (FoundPitchCachedMessage)
				{
					CachedEntryInfos[Index].PitchMessage = *FoundPitchCachedMessage;
				}
			});

			// Update the device entries with the collected info
			for (const CachedEntryInfo& CachedEntryInfo : CachedEntryInfos)
			{
				TSharedPtr<FSoundDashboardEntry>* ActiveSoundEntry = GetActiveSoundEntryFromParameterMessage(CachedEntryInfo.PriorityMessage);
				
				if (ActiveSoundEntry == nullptr || !ActiveSoundEntry->IsValid())
				{
					continue;
				}

				FSoundDashboardEntry* SoundEntry = FSoundTraceProviderPrivate::FindSoundEntryForActiveSound(CachedEntryInfo.PriorityMessage.PlayOrder, ActiveSoundEntry);
				if (SoundEntry == nullptr)
				{
					continue;
				}

				SoundEntry->PriorityDataPoints.Push({ CachedEntryInfo.PriorityMessage.Timestamp, CachedEntryInfo.PriorityMessage.Priority });
				SoundEntry->DistanceDataPoints.Push({ CachedEntryInfo.DistanceMessage.Timestamp, CachedEntryInfo.DistanceMessage.Distance });
				SoundEntry->AmplitudeDataPoints.Push({ CachedEntryInfo.AmplitudeMessage.Timestamp, CachedEntryInfo.AmplitudeMessage.Envelope });
				SoundEntry->VolumeDataPoints.Push({ CachedEntryInfo.VolumeMessage.Timestamp, CachedEntryInfo.VolumeMessage.Volume });
				SoundEntry->PitchDataPoints.Push({ CachedEntryInfo.PitchMessage.Timestamp, CachedEntryInfo.PitchMessage.Pitch });

				SoundEntry->Timestamp = CachedEntryInfo.PriorityMessage.Timestamp;
			}
		}

		// Call parent method to update LastMessageId
		FTraceProviderBase::OnTimingViewTimeMarkerChanged(TimeMarker);
	}
#endif // !WITH_EDITOR

} // namespace UE::Audio::Insights
#undef LOCTEXT_NAMESPACE