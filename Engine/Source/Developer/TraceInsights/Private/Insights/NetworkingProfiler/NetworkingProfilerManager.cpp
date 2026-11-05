// Copyright Epic Games, Inc. All Rights Reserved.

#include "NetworkingProfilerManager.h"

#include "Framework/Docking/WorkspaceItem.h"
#include "MessageLogModule.h"
#include "Misc/CString.h"
#include "Misc/FileHelper.h"
#include "Misc/Optional.h"
#include "Misc/Parse.h"
#include "Modules/ModuleManager.h"
#include "Widgets/Docking/SDockTab.h"

// TraceServices
#include "TraceServices/Model/NetProfiler.h"

// TraceInsights
#include "Insights/Common/InsightsMenuBuilder.h"
#include "Insights/InsightsManager.h"
#include "Insights/InsightsStyle.h"
#include "Insights/NetworkingProfiler/Widgets/SNetworkingProfilerWindow.h"

#define LOCTEXT_NAMESPACE "UE::Insights::NetworkingProfiler"

namespace UE::Insights::NetworkingProfiler
{

DEFINE_LOG_CATEGORY(LogNetworkingProfiler);

TSharedPtr<FNetworkingProfilerManager> FNetworkingProfilerManager::Instance = nullptr;

////////////////////////////////////////////////////////////////////////////////////////////////////

TSharedPtr<FNetworkingProfilerManager> FNetworkingProfilerManager::Get()
{
	return FNetworkingProfilerManager::Instance;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

TSharedPtr<FNetworkingProfilerManager> FNetworkingProfilerManager::CreateInstance()
{
	ensure(!FNetworkingProfilerManager::Instance.IsValid());
	if (FNetworkingProfilerManager::Instance.IsValid())
	{
		FNetworkingProfilerManager::Instance.Reset();
	}

	FNetworkingProfilerManager::Instance = MakeShared<FNetworkingProfilerManager>(FInsightsManager::Get()->GetCommandList());

	return FNetworkingProfilerManager::Instance;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FNetworkingProfilerManager::FNetworkingProfilerManager(TSharedRef<FUICommandList> InCommandList)
	: CommandList(InCommandList)
	, ActionManager(this)
	, MajorTabId(FInsightsManagerTabs::NetworkingProfilerTabId)
	, LogListingName("NetworkingInsights")
{
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FNetworkingProfilerManager::Initialize(IUnrealInsightsModule& InsightsModule)
{
	ensure(!bIsInitialized);
	if (bIsInitialized)
	{
		return;
	}
	bIsInitialized = true;

	UE_LOGF(LogNetworkingProfiler, Log, "Initialize");

	// Register tick functions.
	OnTick = FTickerDelegate::CreateSP(this, &FNetworkingProfilerManager::Tick);
	OnTickHandle = FTSTicker::GetCoreTicker().AddTicker(OnTick, 0.0f);

	FNetworkingProfilerCommands::Register();
	BindCommands();

	FInsightsManager::Get()->GetSessionChangedEvent().AddSP(this, &FNetworkingProfilerManager::OnSessionChanged);
	OnSessionChanged();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FNetworkingProfilerManager::Shutdown()
{
	if (!bIsInitialized)
	{
		return;
	}
	bIsInitialized = false;

	// If the MessageLog module was already unloaded as part of the global Shutdown process, do not load it again.
	if (FModuleManager::Get().IsModuleLoaded("MessageLog"))
	{
		FMessageLogModule& MessageLogModule = FModuleManager::LoadModuleChecked<FMessageLogModule>("MessageLog");
		if (MessageLogModule.IsRegisteredLogListing(GetLogListingName()))
		{
			MessageLogModule.UnregisterLogListing(GetLogListingName());
		}
	}

	FInsightsManager::Get()->GetSessionChangedEvent().RemoveAll(this);

	FNetworkingProfilerCommands::Unregister();

	// Unregister tick function.
	FTSTicker::RemoveTicker(OnTickHandle);

	FNetworkingProfilerManager::Instance.Reset();

	UE_LOGF(LogNetworkingProfiler, Log, "Shutdown");
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FNetworkingProfilerManager::~FNetworkingProfilerManager()
{
	ensure(!bIsInitialized);
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FNetworkingProfilerManager::BindCommands()
{
}

////////////////////////////////////////////////////////////////////////////////////////////////////

static TSharedPtr<SDockTab> NeverReuse(const FTabId&)
{
	return nullptr;
}

void FNetworkingProfilerManager::RegisterMajorTabs(IUnrealInsightsModule& InsightsModule)
{
	if (!bIsTabRegistered)
	{
		bIsTabRegistered = true;
		const FInsightsMajorTabConfig& Config = InsightsModule.FindMajorTabConfig(MajorTabId);
		if (Config.bIsAvailable)
		{
			// Register tab spawner for the Networking Insights.
			FTabSpawnerEntry& TabSpawnerEntry = FGlobalTabmanager::Get()->RegisterNomadTabSpawner(MajorTabId,
					FOnSpawnTab::CreateSP(this, &FNetworkingProfilerManager::SpawnTab),
					FCanSpawnTab::CreateSP(this, &FNetworkingProfilerManager::CanSpawnTab))
				.SetReuseTabMethod(FOnFindTabToReuse::CreateStatic(&NeverReuse))
				.SetDisplayName(Config.TabLabel.IsSet() ? Config.TabLabel.GetValue() : LOCTEXT("NetworkingProfilerTabTitle", "Networking Insights"))
				.SetTooltipText(Config.TabTooltip.IsSet() ? Config.TabTooltip.GetValue() : LOCTEXT("NetworkingProfilerTooltipText", "Open the Networking Insights tab."))
				.SetIcon(Config.TabIcon.IsSet() ? Config.TabIcon.GetValue() : FSlateIcon(FInsightsStyle::GetStyleSetName(), "Icons.NetworkingProfiler"));

			TSharedRef<FWorkspaceItem> Group = Config.WorkspaceGroup.IsValid() ? Config.WorkspaceGroup.ToSharedRef() : FInsightsManager::Get()->GetInsightsMenuBuilder()->GetInsightsToolsGroup();
			TabSpawnerEntry.SetGroup(Group);
		}
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FNetworkingProfilerManager::UnregisterMajorTabs()
{
	FGlobalTabmanager::Get()->UnregisterNomadTabSpawner(MajorTabId);
	bIsTabRegistered = false;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

bool FNetworkingProfilerManager::Exec(const TCHAR* Cmd, FOutputDevice& Ar)
{
	enum class EExportType : uint8
	{
		NetStats,
		NetStatsTree,
		NetWaste,
	};

	// Match the longer name first: "ExportNetStats" is a prefix of "ExportNetStatsTree".
	EExportType ExportType = EExportType::NetStats;
	const TCHAR* CommandName = nullptr;
	if (FParse::Command(&Cmd, TEXT("NetworkingInsights.ExportNetStatsTree")))
	{
		ExportType = EExportType::NetStatsTree;
		CommandName = TEXT("NetworkingInsights.ExportNetStatsTree");
	}
	else if (FParse::Command(&Cmd, TEXT("NetworkingInsights.ExportNetStats")))
	{
		ExportType = EExportType::NetStats;
		CommandName = TEXT("NetworkingInsights.ExportNetStats");
	}
	else if (FParse::Command(&Cmd, TEXT("NetworkingInsights.ExportNetWaste")))
	{
		ExportType = EExportType::NetWaste;
		CommandName = TEXT("NetworkingInsights.ExportNetWaste");
	}
	else
	{
		return false;
	}

	Ar.Logf(TEXT("%s %s"), CommandName, Cmd);

	const bool bUseEscape = true;
	FString Filename = FParse::Token(Cmd, bUseEscape);
	Filename.TrimQuotesInline();
	if (Filename.IsEmpty())
	{
		Ar.Logf(ELogVerbosity::Error, TEXT("%s: missing output filename."), CommandName);
		return true;
	}

	TOptional<uint32> TargetGameInstanceId;

	// Which connection modes to include. Default: outgoing only.
	bool bExportOutgoing = true;
	bool bExportIncoming = false;

	while (Cmd && Cmd[0] != TEXT('\0'))
	{
		FString Token;
		if (!FParse::Token(Cmd, Token, bUseEscape))
		{
			break;
		}

		static constexpr TCHAR GameInstanceToken[] = TEXT("-gameInstance=");
		static constexpr TCHAR ModeToken[] = TEXT("-mode=");

		if (Token.StartsWith(GameInstanceToken))
		{
			Token.RightChopInline(UE_ARRAY_COUNT(GameInstanceToken) - 1);
			Token.TrimQuotesInline();
			TargetGameInstanceId = static_cast<uint32>(FCString::Atoi(*Token));
		}
		else if (Token.StartsWith(ModeToken))
		{
			// Default: -mode=outgoing. Accepts outgoing|incoming|both.
			Token.RightChopInline(UE_ARRAY_COUNT(ModeToken) - 1);
			Token.TrimQuotesInline();
			if (Token.Equals(TEXT("outgoing"), ESearchCase::IgnoreCase))
			{
				bExportOutgoing = true;
				bExportIncoming = false;
			}
			else if (Token.Equals(TEXT("incoming"), ESearchCase::IgnoreCase))
			{
				bExportOutgoing = false;
				bExportIncoming = true;
			}
			else if (Token.Equals(TEXT("both"), ESearchCase::IgnoreCase))
			{
				bExportOutgoing = true;
				bExportIncoming = true;
			}
			else
			{
				Ar.Logf(ELogVerbosity::Warning, TEXT("Unsupported mode value: %s (expected outgoing|incoming|both)"), *Token);
			}
		}
		else
		{
			Ar.Logf(ELogVerbosity::Warning, TEXT("Unknown Cmd Param: %s"), *Token);
		}
	}

	if (ExportType == EExportType::NetWaste && bExportIncoming)
	{
		Ar.Logf(ELogVerbosity::Warning, TEXT("%s: network waste is only recorded for outgoing packets; exporting outgoing only."), CommandName);
		bExportOutgoing = true;
		bExportIncoming = false;
	}

	TSharedPtr<const TraceServices::IAnalysisSession> Session = FInsightsManager::Get()->GetSession();
	if (!Session.IsValid())
	{
		Ar.Logf(ELogVerbosity::Error, TEXT("%s: no analysis session."), CommandName);
		return true;
	}

	FString Output;
	int32 RowCount = 0;

	{
		TraceServices::FAnalysisSessionReadScope SessionReadScope(*Session.Get());

		const TraceServices::INetProfilerProvider* NetProfilerProvider = TraceServices::ReadNetProfilerProvider(*Session.Get());
		if (!NetProfilerProvider || NetProfilerProvider->GetNetTraceVersion() == 0)
		{
			Ar.Logf(ELogVerbosity::Error, TEXT("%s: trace has no network data."), CommandName);
			return true;
		}

		TArray<TraceServices::FNetProfilerGameInstance> GameInstances;
		NetProfilerProvider->ReadGameInstances([&GameInstances](const TraceServices::FNetProfilerGameInstance& GameInstance)
		{
			GameInstances.Add(GameInstance);
		});

		auto FormatGameInstanceIds = [&GameInstances]()
		{
			FString GameInstanceIds;
			for (const TraceServices::FNetProfilerGameInstance& GameInstance : GameInstances)
			{
				if (!GameInstanceIds.IsEmpty())
				{
					GameInstanceIds += TEXT(", ");
				}
				GameInstanceIds += FString::Printf(TEXT("%u%s"), GameInstance.GameInstanceId, GameInstance.bIsServer ? TEXT(" (server)") : TEXT(""));
			}
			return GameInstanceIds.IsEmpty() ? FString(TEXT("none")) : GameInstanceIds;
		};

		// Without -gameInstance, use the first server game instance, or the only game instance of a trace that has no server.
		// A recording replay driver also reports itself as a server, so a choice between several server instances is logged as a warning.
		const bool bUseDefaultGameInstance = !TargetGameInstanceId.IsSet();
		const TraceServices::FNetProfilerGameInstance* TargetGameInstance = nullptr;
		int32 ServerGameInstanceCount = 0;
		if (bUseDefaultGameInstance)
		{
			for (const TraceServices::FNetProfilerGameInstance& GameInstance : GameInstances)
			{
				if (GameInstance.bIsServer)
				{
					if (ServerGameInstanceCount == 0)
					{
						TargetGameInstance = &GameInstance;
					}
					++ServerGameInstanceCount;
				}
			}

			if (ServerGameInstanceCount == 0 && GameInstances.Num() == 1)
			{
				TargetGameInstance = &GameInstances[0];
			}
		}
		else
		{
			TargetGameInstance = GameInstances.FindByPredicate([&TargetGameInstanceId](const TraceServices::FNetProfilerGameInstance& GameInstance)
			{
				return GameInstance.GameInstanceId == TargetGameInstanceId.GetValue();
			});
		}

		if (!TargetGameInstance)
		{
			const FString FailureReason = TargetGameInstanceId.IsSet()
				? FString::Printf(TEXT("game instance %u not found"), TargetGameInstanceId.GetValue())
				: FString::Printf(TEXT("no server game instance among %d game instances; pass -gameInstance=<id>"), GameInstances.Num());
			Ar.Logf(ELogVerbosity::Error, TEXT("%s: %s. Available game instance ids: [%s]."), CommandName, *FailureReason, *FormatGameInstanceIds());
			return true;
		}

		if (bUseDefaultGameInstance)
		{
			const TCHAR* TargetGameInstanceName = TargetGameInstance->InstanceName ? TargetGameInstance->InstanceName : TEXT("unnamed");
			if (ServerGameInstanceCount > 1)
			{
				Ar.Logf(ELogVerbosity::Warning, TEXT("%s: using game instance %u (%s), the first of %d server game instances; pass -gameInstance=<id> to choose another. Available game instance ids: [%s]."),
					CommandName, TargetGameInstance->GameInstanceId, TargetGameInstanceName, ServerGameInstanceCount, *FormatGameInstanceIds());
			}
			else
			{
				Ar.Logf(TEXT("%s: using game instance %u (%s)."), CommandName, TargetGameInstance->GameInstanceId, TargetGameInstanceName);
			}
		}

		const uint32 TargetGameInstanceIndex = TargetGameInstance->GameInstanceIndex;

		// Collect the connections for this game instance.
		TArray<uint32> ConnectionIndices;
		NetProfilerProvider->ReadConnections(TargetGameInstanceIndex, [&ConnectionIndices](const TraceServices::FNetProfilerConnection& Connection)
		{
			ConnectionIndices.Add(Connection.ConnectionIndex);
		});

		TArray<TraceServices::ENetProfilerConnectionMode, TInlineAllocator<2>> Modes;
		if (bExportOutgoing)
		{
			Modes.Add(TraceServices::ENetProfilerConnectionMode::Outgoing);
		}
		if (bExportIncoming)
		{
			Modes.Add(TraceServices::ENetProfilerConnectionMode::Incoming);
		}

		// Count connections that sent/received data.
		uint32 ConnectionCount = 0;
		for (uint32 ConnectionIndex : ConnectionIndices)
		{
			for (TraceServices::ENetProfilerConnectionMode Mode : Modes)
			{
				if (NetProfilerProvider->GetPacketCount(ConnectionIndex, Mode) > 0)
				{
					++ConnectionCount;
					break;
				}
			}
		}

		// Resolves a name index to a CSV-safe string: embedded quotes are doubled, the caller adds the surrounding quotes.
		auto GetName = [NetProfilerProvider](uint32 NameIndex) -> FString
		{
			FString Name;
			NetProfilerProvider->ReadName(NameIndex, [&Name](const TraceServices::FNetProfilerName& InName)
			{
				Name = InName.Name;
			});
			return Name.Replace(TEXT("\""), TEXT("\"\""));
		};

		// Resolves an event type index to its name string (shared by the stats export variants).
		auto GetEventName = [NetProfilerProvider, &GetName](uint32 EventTypeIndex) -> FString
		{
			FString EventName;
			NetProfilerProvider->ReadEventType(EventTypeIndex, [&EventName, &GetName](const TraceServices::FNetProfilerEventType& EventType)
			{
				EventName = GetName(EventType.NameIndex);
			});
			return EventName;
		};

		if (ExportType == EExportType::NetWaste)
		{
			// Per-type poll and write counts over the whole trace, and how many of them found nothing to send.
			// Type stats belong to the game instance, so they are not summed per connection.
			TArray<TraceServices::FNetProfilerAggregatedTypeStats> SortedTypeStats;
			TUniquePtr<TraceServices::ITable<TraceServices::FNetProfilerAggregatedTypeStats>> AggregationTable(NetProfilerProvider->CreateGameInstanceTypeStatsAggregation(TargetGameInstanceIndex));
			if (AggregationTable.IsValid())
			{
				TUniquePtr<TraceServices::ITableReader<TraceServices::FNetProfilerAggregatedTypeStats>> TableReader(AggregationTable->CreateReader());
				for (; TableReader->IsValid(); TableReader->NextRow())
				{
					SortedTypeStats.Add(*TableReader->GetCurrentRow());
				}
			}

			SortedTypeStats.Sort([](const TraceServices::FNetProfilerAggregatedTypeStats& A, const TraceServices::FNetProfilerAggregatedTypeStats& B)
			{
				return A.WriteWasteBits != B.WriteWasteBits ? A.WriteWasteBits > B.WriteWasteBits : A.PollWasteCount > B.PollWasteCount;
			});

			Output = TEXT("Name,PollCount,PollWasteCount,WriteCount,WriteWasteCount,WriteBits,WriteWasteBits,ConnectionCount\n");
			for (const TraceServices::FNetProfilerAggregatedTypeStats& Stats : SortedTypeStats)
			{
				Output += FString::Printf(TEXT("\"%s\",%llu,%llu,%llu,%llu,%llu,%llu,%u\n"),
					*GetName(Stats.TypeNameIndex), Stats.PollCount, Stats.PollWasteCount, Stats.WriteCount, Stats.WriteWasteCount,
					Stats.WriteBits, Stats.WriteWasteBits, ConnectionCount);
			}
			RowCount = SortedTypeStats.Num();
		}
		else if (ExportType == EExportType::NetStatsTree)
		{
			// Rebuild the call-path tree from packet content events, which arrive in DFS pre-order with a
			// nesting Level. Nodes are keyed by (ParentId, EventTypeIndex) so identical paths aggregate.
			struct FTreeNode
			{
				int32 ParentId;
				uint32 EventTypeIndex;
				uint16 Level;
				uint64 Inclusive = 0;
				uint64 ChildInclusive = 0;
				uint64 Count = 0;
			};
			TArray<FTreeNode> Nodes;
			TMap<TPair<int32, uint32>, int32> NodeMap;
			TArray<int32> NodeStack;

			for (uint32 ConnectionIndex : ConnectionIndices)
			{
				for (TraceServices::ENetProfilerConnectionMode Mode : Modes)
				{
					const uint32 PacketCount = NetProfilerProvider->GetPacketCount(ConnectionIndex, Mode);
					if (PacketCount == 0)
					{
						continue;
					}

					// Content events are indexed per connection; find the end of the range from the packets.
					uint32 MaxEventIndexEnd = 0;
					NetProfilerProvider->EnumeratePackets(ConnectionIndex, Mode, 0, PacketCount - 1, [&MaxEventIndexEnd](const TraceServices::FNetProfilerPacket& Packet)
					{
						MaxEventIndexEnd = FMath::Max(MaxEventIndexEnd, Packet.StartEventIndex + Packet.EventCount);
					});
					if (MaxEventIndexEnd == 0)
					{
						continue;
					}

					NodeStack.Reset();
					NetProfilerProvider->EnumeratePacketContentEventsByIndex(ConnectionIndex, Mode, 0, MaxEventIndexEnd - 1, [&Nodes, &NodeMap, &NodeStack](const TraceServices::FNetProfilerContentEvent& Event)
					{
						// Commit summaries share event type with the injected body root and would double-count it
						if (Event.bIsCommitSummary)
						{
							return;
						}

						const uint16 Level = static_cast<uint16>(Event.Level);

						// DFS order guarantees the parent at Level-1 was pushed before this event.
						const int32 ParentId = (Level == 0 || Level > NodeStack.Num()) ? INDEX_NONE : NodeStack[Level - 1];

						const TPair<int32, uint32> Key(ParentId, Event.EventTypeIndex);
						int32 NodeId;
						if (const int32* Found = NodeMap.Find(Key))
						{
							NodeId = *Found;
						}
						else
						{
							NodeId = Nodes.Num();
							Nodes.Add(FTreeNode{ ParentId, Event.EventTypeIndex, Level });
							NodeMap.Add(Key, NodeId);
						}

						const uint64 Inclusive = static_cast<uint64>(Event.EndPos - Event.StartPos);
						Nodes[NodeId].Inclusive += Inclusive;
						++Nodes[NodeId].Count;
						if (ParentId != INDEX_NONE)
						{
							Nodes[ParentId].ChildInclusive += Inclusive;
						}

						if (NodeStack.Num() < Level + 1)
						{
							NodeStack.SetNum(Level + 1);
						}
						NodeStack[Level] = NodeId;
					});
				}
			}

			Output = TEXT("NodeId,ParentId,Name,Level,TotalInclusiveBits,TotalExclusiveBits,InstanceCount,ConnectionCount\n");
			for (int32 NodeId = 0; NodeId < Nodes.Num(); ++NodeId)
			{
				const FTreeNode& Node = Nodes[NodeId];
				// Exclusive bits = a node's own bits minus those attributed to its children.
				const uint64 Exclusive = Node.Inclusive >= Node.ChildInclusive ? Node.Inclusive - Node.ChildInclusive : 0;
				Output += FString::Printf(TEXT("%d,%d,\"%s\",%u,%llu,%llu,%llu,%u\n"),
					NodeId, Node.ParentId, *GetEventName(Node.EventTypeIndex), static_cast<uint32>(Node.Level),
					Node.Inclusive, Exclusive, Node.Count, ConnectionCount);
			}
			RowCount = Nodes.Num();
		}
		else
		{
			// Flat per-event-type totals, summed across all connections.
			struct FEventTypeAccumulator
			{
				uint64 TotalInclusiveBits = 0;
				uint64 TotalExclusiveBits = 0;
				uint64 InstanceCount = 0;
			};
			TMap<uint32, FEventTypeAccumulator> AccumulatedStats;

			for (uint32 ConnectionIndex : ConnectionIndices)
			{
				for (TraceServices::ENetProfilerConnectionMode Mode : Modes)
				{
					const uint32 PacketCount = NetProfilerProvider->GetPacketCount(ConnectionIndex, Mode);
					if (PacketCount == 0)
					{
						continue;
					}

					// Aggregate every packet for this connection.
					TUniquePtr<TraceServices::ITable<TraceServices::FNetProfilerAggregatedStats>> AggregationTable(
						NetProfilerProvider->CreateAggregation(ConnectionIndex, Mode, 0, PacketCount - 1, 0, TNumericLimits<uint32>::Max()));
					if (!AggregationTable.IsValid())
					{
						continue;
					}

					TUniquePtr<TraceServices::ITableReader<TraceServices::FNetProfilerAggregatedStats>> TableReader(AggregationTable->CreateReader());
					for (; TableReader->IsValid(); TableReader->NextRow())
					{
						const TraceServices::FNetProfilerAggregatedStats* Row = TableReader->GetCurrentRow();
						FEventTypeAccumulator& Accum = AccumulatedStats.FindOrAdd(Row->EventTypeIndex);
						Accum.TotalInclusiveBits += Row->TotalInclusive;
						// Note: We clamp to inclusive here because the provider can underflow on TotalExclusive with HugeObjectState
						Accum.TotalExclusiveBits += FMath::Min(Row->TotalExclusive, Row->TotalInclusive);
						Accum.InstanceCount += Row->InstanceCount;
					}
				}
			}

			Output = TEXT("EventTypeIndex,Name,Level,TotalInclusiveBits,TotalExclusiveBits,InstanceCount,ConnectionCount\n");
			for (const TPair<uint32, FEventTypeAccumulator>& Pair : AccumulatedStats)
			{
				uint16 Level = 0;
				NetProfilerProvider->ReadEventType(Pair.Key, [&Level](const TraceServices::FNetProfilerEventType& EventType)
				{
					Level = EventType.Level;
				});

				Output += FString::Printf(TEXT("%u,\"%s\",%u,%llu,%llu,%llu,%u\n"),
					Pair.Key, *GetEventName(Pair.Key), static_cast<uint32>(Level),
					Pair.Value.TotalInclusiveBits, Pair.Value.TotalExclusiveBits, Pair.Value.InstanceCount, ConnectionCount);
			}
			RowCount = AccumulatedStats.Num();
		}
	}

	if (!FFileHelper::SaveStringToFile(Output, *Filename, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		Ar.Logf(ELogVerbosity::Error, TEXT("%s: failed to write file \"%s\"."), CommandName, *Filename);
		return true;
	}

	Ar.Logf(TEXT("%s: wrote %d rows to \"%s\"."), CommandName, RowCount, *Filename);
	return true;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

TSharedRef<SDockTab> FNetworkingProfilerManager::SpawnTab(const FSpawnTabArgs& Args)
{
	const TSharedRef<SDockTab> DockTab = SNew(SDockTab)
		.TabRole(ETabRole::NomadTab);

	// Register OnTabClosed to handle Networking profiler manager shutdown.
	DockTab->SetOnTabClosed(SDockTab::FOnTabClosedCallback::CreateSP(this, &FNetworkingProfilerManager::OnTabClosed));

	// Create the SNetworkingProfilerWindow widget.
	TSharedRef<SNetworkingProfilerWindow> Window = SNew(SNetworkingProfilerWindow, DockTab, Args.GetOwnerWindow());
	DockTab->SetContent(Window);

	AddProfilerWindow(Window);

	return DockTab;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

bool FNetworkingProfilerManager::CanSpawnTab(const FSpawnTabArgs& Args) const
{
	return bIsAvailable;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FNetworkingProfilerManager::OnTabClosed(TSharedRef<SDockTab> TabBeingClosed)
{
	TSharedRef<SNetworkingProfilerWindow> Window = StaticCastSharedRef<SNetworkingProfilerWindow>(TabBeingClosed->GetContent());

	RemoveProfilerWindow(Window);

	// Disable TabClosed delegate.
	TabBeingClosed->SetOnTabClosed(SDockTab::FOnTabClosedCallback());
}

////////////////////////////////////////////////////////////////////////////////////////////////////

const TSharedRef<FUICommandList> FNetworkingProfilerManager::GetCommandList() const
{
	return CommandList;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

const FNetworkingProfilerCommands& FNetworkingProfilerManager::GetCommands()
{
	return FNetworkingProfilerCommands::Get();
}

////////////////////////////////////////////////////////////////////////////////////////////////////

FNetworkingProfilerActionManager& FNetworkingProfilerManager::GetActionManager()
{
	return FNetworkingProfilerManager::Instance->ActionManager;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

bool FNetworkingProfilerManager::Tick(float DeltaTime)
{
	// Check if session has Networking events (to spawn the tab), but not too often.
	if (!bIsAvailable && AvailabilityCheck.Tick())
	{
		uint32 NetTraceVersion = 0;

		TSharedPtr<FInsightsManager> InsightsManager = FInsightsManager::Get();
		check(InsightsManager.IsValid());

		TSharedPtr<const TraceServices::IAnalysisSession> Session = InsightsManager->GetSession();
		if (Session.IsValid())
		{
			TraceServices::FAnalysisSessionReadScope SessionReadScope(*Session.Get());

			if (Session->IsAnalysisComplete())
			{
				// Never check again during this session.
				AvailabilityCheck.Disable();
			}

			const TraceServices::INetProfilerProvider* NetProfilerProvider = TraceServices::ReadNetProfilerProvider(*Session.Get());
			if (NetProfilerProvider)
			{
				NetTraceVersion = NetProfilerProvider->GetNetTraceVersion();
			}
		}
		else
		{
			// Do not check again until the next session changed event (see OnSessionChanged).
			AvailabilityCheck.Disable();
		}

		if (NetTraceVersion > 0)
		{
			bIsAvailable = true;

			FMessageLogModule& MessageLogModule = FModuleManager::LoadModuleChecked<FMessageLogModule>("MessageLog");
			MessageLogModule.RegisterLogListing(GetLogListingName(), LOCTEXT("NetworkingInsights", "Networking Insights"));
#if !WITH_EDITOR
			MessageLogModule.EnableMessageLogDisplay(true);
#endif

			if (FGlobalTabmanager::Get()->HasTabSpawner(MajorTabId))
			{
				// Spawn 2 tabs.
				UE_LOGF(LogNetworkingProfiler, Log, "Opening the \"Networking Insights\" tabs...");
				FGlobalTabmanager::Get()->TryInvokeTab(MajorTabId);
				FGlobalTabmanager::Get()->TryInvokeTab(MajorTabId);
			}
		}
	}

	return true;
}

////////////////////////////////////////////////////////////////////////////////////////////////////

void FNetworkingProfilerManager::OnSessionChanged()
{
	UE_LOGF(LogNetworkingProfiler, Log, "OnSessionChanged");

	bIsAvailable = false;
	if (FInsightsManager::Get()->GetSession().IsValid())
	{
		AvailabilityCheck.Enable(1.0);
	}
	else
	{
		AvailabilityCheck.Disable();
	}

	for (TWeakPtr<SNetworkingProfilerWindow> WndWeakPtr : ProfilerWindows)
	{
		TSharedPtr<SNetworkingProfilerWindow> Wnd = WndWeakPtr.Pin();
		if (Wnd)
		{
			Wnd->Reset();
		}
	}
}

////////////////////////////////////////////////////////////////////////////////////////////////////

} // namespace UE::Insights::NetworkingProfiler

#undef LOCTEXT_NAMESPACE
