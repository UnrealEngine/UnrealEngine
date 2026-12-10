// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NetworkingProfilerManager.h"

#include "Containers/ArrayView.h"
#include "Containers/Map.h"
#include "Containers/StringConv.h"
#include "Containers/StringView.h"
#include "Framework/Docking/WorkspaceItem.h"
#include "HAL/FileManager.h"
#include "MessageLogModule.h"
#include "Misc/CString.h"
#include "Misc/EnumClassFlags.h"
#include "Misc/FileHelper.h"
#include "Misc/Optional.h"
#include "Misc/Parse.h"
#include "Modules/ModuleManager.h"
#include "Templates/Function.h"
#include "Templates/UniquePtr.h"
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

namespace NetworkingExport
{

enum class EExportType : uint8
{
	None = 0,
	NetStats,
	NetStatsTree,
	NetWaste,
	Packets,
	PacketContent,
};

enum class EExportOptions : uint8
{
	None = 0,
	Connection = 1 << 0,
	PacketFilters = 1 << 1,
	Sequence = 1 << 2,
};
ENUM_CLASS_FLAGS(EExportOptions);

struct FExportCommand
{
	const TCHAR* Name;
	EExportType Type;
	EExportOptions SupportedOptions;
};

static const FExportCommand ExportCommands[] =
{
	{ TEXT("NetworkingInsights.ExportNetStatsTree"), EExportType::NetStatsTree, EExportOptions::Connection },
	{ TEXT("NetworkingInsights.ExportNetStats"), EExportType::NetStats, EExportOptions::Connection },
	{ TEXT("NetworkingInsights.ExportNetWaste"), EExportType::NetWaste, EExportOptions::None },
	{ TEXT("NetworkingInsights.ExportPackets"), EExportType::Packets, EExportOptions::Connection | EExportOptions::PacketFilters | EExportOptions::Sequence },
	{ TEXT("NetworkingInsights.ExportPacketContent"), EExportType::PacketContent, EExportOptions::Connection | EExportOptions::Sequence },
};

struct FExportArguments
{
	FString Filename;
	TOptional<uint32> GameInstanceId;
	TOptional<uint32> GameInstanceIndex;
	TOptional<uint32> ConnectionId;
	TOptional<uint32> ConnectionIndex;
	TOptional<uint32> Sequence;
	TOptional<uint64> NetId;
	uint32 MinSizeBits = 0;
	bool bDroppedOnly = false;
	bool bExportOutgoing = true;
	bool bExportIncoming = false;
};

struct FExportContext
{
	const TraceServices::INetProfilerProvider& Provider;
	const FExportCommand& Command;
	const FExportArguments& Arguments;
	FOutputDevice& Ar;
	uint32 GameInstanceIndex = 0;
	TArray<TraceServices::FNetProfilerConnection> Connections;
	TArray<TraceServices::ENetProfilerConnectionMode, TInlineAllocator<2>> Modes;
};

static bool ParseUnsignedValue(const FString& Value, uint64 MaxValue, uint64& OutValue)
{
	if (Value.IsEmpty())
	{
		return false;
	}
	uint64 Result = 0;
	for (const TCHAR Char : Value)
	{
		if (Char < TEXT('0') || Char > TEXT('9'))
		{
			return false;
		}
		const uint64 Digit = static_cast<uint64>(Char - TEXT('0'));
		if (Result > (MaxValue - Digit) / 10)
		{
			return false;
		}
		Result = Result * 10 + Digit;
	}
	OutValue = Result;
	return true;
}

static bool ParseExportArguments(const FExportCommand& Command, const TCHAR* Cmd, FOutputDevice& Ar, FExportArguments& OutArguments)
{
	const bool bUseEscape = true;
	OutArguments.Filename = FParse::Token(Cmd, bUseEscape);
	OutArguments.Filename.TrimQuotesInline();
	// A leading option means the filename was left out; using the option as the filename would also skip the option.
	if (OutArguments.Filename.IsEmpty() || OutArguments.Filename.StartsWith(TEXT("-")))
	{
		Ar.Logf(ELogVerbosity::Error, TEXT("%s: missing output filename."), Command.Name);
		return false;
	}

	while (Cmd && Cmd[0] != TEXT('\0'))
	{
		FString Token;
		if (!FParse::Token(Cmd, Token, bUseEscape))
		{
			break;
		}

		FString Value;
		auto MatchValueToken = [&Token, &Value](const TCHAR* Prefix) -> bool
		{
			if (!Token.StartsWith(Prefix))
			{
				return false;
			}
			Value = Token.RightChop(FCString::Strlen(Prefix));
			Value.TrimQuotesInline();
			return true;
		};

		auto IsOptionSupported = [&Command, &Ar, &Token](EExportOptions Option) -> bool
		{
			if (EnumHasAnyFlags(Command.SupportedOptions, Option))
			{
				return true;
			}
			Ar.Logf(ELogVerbosity::Warning, TEXT("%s: %s is not supported by this command and is ignored."), Command.Name, *Token);
			return false;
		};

		auto ParseNumber = [&Command, &Ar, &Token, &Value](uint64 MaxValue, uint64& OutNumber) -> bool
		{
			if (ParseUnsignedValue(Value, MaxValue, OutNumber))
			{
				return true;
			}
			Ar.Logf(ELogVerbosity::Error, TEXT("%s: invalid value in %s (expected an unsigned integer no greater than %llu)."), Command.Name, *Token, MaxValue);
			return false;
		};

		uint64 Number = 0;
		if (MatchValueToken(TEXT("-gameInstance=")))
		{
			if (!ParseNumber(MAX_uint32, Number))
			{
				return false;
			}
			OutArguments.GameInstanceId = static_cast<uint32>(Number);
		}
		else if (MatchValueToken(TEXT("-gameInstanceIndex=")))
		{
			// Game instance ids can be reused; the index is unique.
			if (!ParseNumber(MAX_uint32, Number))
			{
				return false;
			}
			OutArguments.GameInstanceIndex = static_cast<uint32>(Number);
		}
		else if (MatchValueToken(TEXT("-mode=")))
		{
			// Default: -mode=outgoing. Accepts outgoing|incoming|both.
			if (Value.Equals(TEXT("outgoing"), ESearchCase::IgnoreCase))
			{
				OutArguments.bExportOutgoing = true;
				OutArguments.bExportIncoming = false;
			}
			else if (Value.Equals(TEXT("incoming"), ESearchCase::IgnoreCase))
			{
				OutArguments.bExportOutgoing = false;
				OutArguments.bExportIncoming = true;
			}
			else if (Value.Equals(TEXT("both"), ESearchCase::IgnoreCase))
			{
				OutArguments.bExportOutgoing = true;
				OutArguments.bExportIncoming = true;
			}
			else
			{
				Ar.Logf(ELogVerbosity::Warning, TEXT("Unsupported mode value: %s (expected outgoing|incoming|both)"), *Value);
			}
		}
		else if (MatchValueToken(TEXT("-connection=")))
		{
			if (IsOptionSupported(EExportOptions::Connection))
			{
				if (!ParseNumber(MAX_uint32, Number))
				{
					return false;
				}
				OutArguments.ConnectionId = static_cast<uint32>(Number);
			}
		}
		else if (MatchValueToken(TEXT("-connectionIndex=")))
		{
			// Connection ids can be reused; the index is unique.
			if (IsOptionSupported(EExportOptions::Connection))
			{
				if (!ParseNumber(MAX_uint32, Number))
				{
					return false;
				}
				OutArguments.ConnectionIndex = static_cast<uint32>(Number);
			}
		}
		else if (MatchValueToken(TEXT("-sequence=")))
		{
			if (IsOptionSupported(EExportOptions::Sequence))
			{
				if (!ParseNumber(MAX_uint32, Number))
				{
					return false;
				}
				OutArguments.Sequence = static_cast<uint32>(Number);
			}
		}
		else if (MatchValueToken(TEXT("-minSizeBits=")))
		{
			if (IsOptionSupported(EExportOptions::PacketFilters))
			{
				if (!ParseNumber(MAX_uint32, Number))
				{
					return false;
				}
				OutArguments.MinSizeBits = static_cast<uint32>(Number);
			}
		}
		else if (MatchValueToken(TEXT("-netId=")))
		{
			if (IsOptionSupported(EExportOptions::PacketFilters))
			{
				if (!ParseNumber(MAX_uint64, Number))
				{
					return false;
				}
				OutArguments.NetId = Number;
			}
		}
		else if (Token.Equals(TEXT("-droppedOnly"), ESearchCase::IgnoreCase))
		{
			if (IsOptionSupported(EExportOptions::PacketFilters))
			{
				OutArguments.bDroppedOnly = true;
			}
		}
		else
		{
			Ar.Logf(ELogVerbosity::Warning, TEXT("Unknown Cmd Param: %s"), *Token);
		}
	}

	return true;
}

// The caller adds the surrounding quotes.
static FString EscapeCsvText(const TCHAR* Text)
{
	return Text ? FString(Text).Replace(TEXT("\""), TEXT("\"\"")) : FString();
}

static FString GetCsvName(const TraceServices::INetProfilerProvider& Provider, uint32 NameIndex)
{
	FString Name;
	Provider.ReadName(NameIndex, [&Name](const TraceServices::FNetProfilerName& InName)
	{
		Name = EscapeCsvText(InName.Name);
	});
	return Name;
}

static FString GetCsvEventName(const TraceServices::INetProfilerProvider& Provider, uint32 EventTypeIndex)
{
	FString EventName;
	Provider.ReadEventType(EventTypeIndex, [&Provider, &EventName](const TraceServices::FNetProfilerEventType& EventType)
	{
		EventName = GetCsvName(Provider, EventType.NameIndex);
	});
	return EventName;
}

static const TCHAR* GetModeName(TraceServices::ENetProfilerConnectionMode Mode)
{
	return Mode == TraceServices::ENetProfilerConnectionMode::Incoming ? TEXT("incoming") : TEXT("outgoing");
}

static const TCHAR* GetDeliveryStatusName(TraceServices::ENetProfilerDeliveryStatus DeliveryStatus)
{
	switch (DeliveryStatus)
	{
	case TraceServices::ENetProfilerDeliveryStatus::Delivered:
		return TEXT("Delivered");
	case TraceServices::ENetProfilerDeliveryStatus::Dropped:
		return TEXT("Dropped");
	case TraceServices::ENetProfilerDeliveryStatus::Unknown:
	default:
		return TEXT("Unknown");
	}
}

static FString FormatGameInstanceIds(TConstArrayView<const TraceServices::FNetProfilerGameInstance*> GameInstances)
{
	FString GameInstanceIds;
	for (const TraceServices::FNetProfilerGameInstance* GameInstance : GameInstances)
	{
		if (!GameInstanceIds.IsEmpty())
		{
			GameInstanceIds += TEXT(", ");
		}
		const FString LifeTimeEnd = FMath::IsFinite(GameInstance->LifeTime.End) ? FString::Printf(TEXT("%.3f"), GameInstance->LifeTime.End) : FString(TEXT("end"));
		GameInstanceIds += FString::Printf(TEXT("%u (index %u, %.3f s to %s%s)"), GameInstance->GameInstanceId, GameInstance->GameInstanceIndex,
			GameInstance->LifeTime.Begin, *LifeTimeEnd, GameInstance->bIsServer ? TEXT(", server") : TEXT(""));
	}
	return GameInstanceIds.IsEmpty() ? FString(TEXT("none")) : GameInstanceIds;
}

static FString FormatConnectionIds(TConstArrayView<const TraceServices::FNetProfilerConnection*> Connections)
{
	FString ConnectionIds;
	for (const TraceServices::FNetProfilerConnection* Connection : Connections)
	{
		if (!ConnectionIds.IsEmpty())
		{
			ConnectionIds += TEXT(", ");
		}
		ConnectionIds += FString::Printf(TEXT("%u (%s, index %u)"), static_cast<uint32>(Connection->ConnectionId), Connection->Name ? Connection->Name : TEXT("unnamed"), static_cast<uint32>(Connection->ConnectionIndex));
	}
	return ConnectionIds.IsEmpty() ? FString(TEXT("none")) : ConnectionIds;
}

static const TraceServices::FNetProfilerGameInstance* ResolveGameInstance(const TraceServices::INetProfilerProvider& Provider, const FExportArguments& Arguments, const TCHAR* CommandName, FOutputDevice& Ar, TArray<TraceServices::FNetProfilerGameInstance>& OutGameInstances)
{
	Provider.ReadGameInstances([&OutGameInstances](const TraceServices::FNetProfilerGameInstance& GameInstance)
	{
		OutGameInstances.Add(GameInstance);
	});

	TArray<const TraceServices::FNetProfilerGameInstance*> AllGameInstances;
	for (const TraceServices::FNetProfilerGameInstance& GameInstance : OutGameInstances)
	{
		AllGameInstances.Add(&GameInstance);
	}

	// Without -gameInstance or -gameInstanceIndex, use the first server game instance, or the only game instance of a trace that has no server.
	// A recording replay driver also reports itself as a server, so a choice between several server instances is logged as a warning.
	const TOptional<uint32>& GameInstanceId = Arguments.GameInstanceId;
	const TOptional<uint32>& GameInstanceIndex = Arguments.GameInstanceIndex;
	const bool bUseDefaultGameInstance = !GameInstanceId.IsSet() && !GameInstanceIndex.IsSet();
	const TraceServices::FNetProfilerGameInstance* TargetGameInstance = nullptr;
	int32 ServerGameInstanceCount = 0;
	if (bUseDefaultGameInstance)
	{
		for (const TraceServices::FNetProfilerGameInstance& GameInstance : OutGameInstances)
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

		if (ServerGameInstanceCount == 0 && OutGameInstances.Num() == 1)
		{
			TargetGameInstance = &OutGameInstances[0];
		}

		if (!TargetGameInstance)
		{
			Ar.Logf(ELogVerbosity::Error, TEXT("%s: no server game instance among %d game instances; pass -gameInstance=<id> or -gameInstanceIndex=<index>. Available game instances: [%s]."),
				CommandName, OutGameInstances.Num(), *FormatGameInstanceIds(AllGameInstances));
			return nullptr;
		}
	}
	else
	{
		TArray<const TraceServices::FNetProfilerGameInstance*> MatchingGameInstances;
		for (const TraceServices::FNetProfilerGameInstance& GameInstance : OutGameInstances)
		{
			if ((!GameInstanceId.IsSet() || GameInstance.GameInstanceId == GameInstanceId.GetValue())
				&& (!GameInstanceIndex.IsSet() || GameInstance.GameInstanceIndex == GameInstanceIndex.GetValue()))
			{
				MatchingGameInstances.Add(&GameInstance);
			}
		}

		TArray<FString> Filters;
		if (GameInstanceId.IsSet())
		{
			Filters.Add(FString::Printf(TEXT("-gameInstance=%u"), GameInstanceId.GetValue()));
		}
		if (GameInstanceIndex.IsSet())
		{
			Filters.Add(FString::Printf(TEXT("-gameInstanceIndex=%u"), GameInstanceIndex.GetValue()));
		}

		if (MatchingGameInstances.IsEmpty())
		{
			Ar.Logf(ELogVerbosity::Error, TEXT("%s: no game instance matches %s. Available game instances: [%s]."),
				CommandName, *FString::Join(Filters, TEXT(" ")), *FormatGameInstanceIds(AllGameInstances));
			return nullptr;
		}

		// A game instance id is reused when a later game instance starts after an earlier one with that id ended.
		if (MatchingGameInstances.Num() > 1)
		{
			Ar.Logf(ELogVerbosity::Error, TEXT("%s: %s matches %d game instances; pass -gameInstanceIndex=<index>. Matching game instances: [%s]."),
				CommandName, *FString::Join(Filters, TEXT(" ")), MatchingGameInstances.Num(), *FormatGameInstanceIds(MatchingGameInstances));
			return nullptr;
		}

		TargetGameInstance = MatchingGameInstances[0];
	}

	if (bUseDefaultGameInstance)
	{
		const TCHAR* TargetGameInstanceName = TargetGameInstance->InstanceName ? TargetGameInstance->InstanceName : TEXT("unnamed");
		if (ServerGameInstanceCount > 1)
		{
			Ar.Logf(ELogVerbosity::Warning, TEXT("%s: using game instance %u (index %u, %s), the first of %d server game instances; pass -gameInstanceIndex=<index> to choose another. Available game instances: [%s]."),
				CommandName, TargetGameInstance->GameInstanceId, TargetGameInstance->GameInstanceIndex, TargetGameInstanceName, ServerGameInstanceCount, *FormatGameInstanceIds(AllGameInstances));
		}
		else
		{
			Ar.Logf(TEXT("%s: using game instance %u (index %u, %s)."), CommandName, TargetGameInstance->GameInstanceId, TargetGameInstance->GameInstanceIndex, TargetGameInstanceName);
		}
	}

	return TargetGameInstance;
}

static bool CollectConnections(FExportContext& Context)
{
	TArray<TraceServices::FNetProfilerConnection> AllConnections;
	Context.Provider.ReadConnections(Context.GameInstanceIndex, [&AllConnections](const TraceServices::FNetProfilerConnection& Connection)
	{
		AllConnections.Add(Connection);
	});

	const TOptional<uint32>& ConnectionId = Context.Arguments.ConnectionId;
	const TOptional<uint32>& ConnectionIndex = Context.Arguments.ConnectionIndex;
	if (!ConnectionId.IsSet() && !ConnectionIndex.IsSet())
	{
		Context.Connections = MoveTemp(AllConnections);
		return true;
	}

	for (const TraceServices::FNetProfilerConnection& Connection : AllConnections)
	{
		if ((!ConnectionId.IsSet() || Connection.ConnectionId == ConnectionId.GetValue())
			&& (!ConnectionIndex.IsSet() || Connection.ConnectionIndex == ConnectionIndex.GetValue()))
		{
			Context.Connections.Add(Connection);
		}
	}

	if (Context.Connections.IsEmpty())
	{
		TArray<const TraceServices::FNetProfilerConnection*> ConnectionPtrs;
		for (const TraceServices::FNetProfilerConnection& Connection : AllConnections)
		{
			ConnectionPtrs.Add(&Connection);
		}
		TArray<FString> Filters;
		if (ConnectionId.IsSet())
		{
			Filters.Add(FString::Printf(TEXT("-connection=%u"), ConnectionId.GetValue()));
		}
		if (ConnectionIndex.IsSet())
		{
			Filters.Add(FString::Printf(TEXT("-connectionIndex=%u"), ConnectionIndex.GetValue()));
		}
		Context.Ar.Logf(ELogVerbosity::Error, TEXT("%s: no connection matches %s. Available connection ids: [%s]."), Context.Command.Name,
			*FString::Join(Filters, TEXT(" ")), *FormatConnectionIds(ConnectionPtrs));
		return false;
	}

	return true;
}

static uint32 CountConnectionsWithPackets(const FExportContext& Context)
{
	uint32 ConnectionCount = 0;
	for (const TraceServices::FNetProfilerConnection& Connection : Context.Connections)
	{
		for (TraceServices::ENetProfilerConnectionMode Mode : Context.Modes)
		{
			if (Context.Provider.GetPacketCount(Connection.ConnectionIndex, Mode) > 0)
			{
				++ConnectionCount;
				break;
			}
		}
	}
	return ConnectionCount;
}

static void EnumeratePacketContentEvents(const TraceServices::INetProfilerProvider& Provider, uint32 ConnectionIndex, TraceServices::ENetProfilerConnectionMode Mode, const TraceServices::FNetProfilerPacket& Packet, TFunctionRef<void(const TraceServices::FNetProfilerContentEvent&)> Callback)
{
	if (Packet.EventCount > 0)
	{
		Provider.EnumeratePacketContentEventsByIndex(ConnectionIndex, Mode, Packet.StartEventIndex, Packet.StartEventIndex + Packet.EventCount - 1, Callback);
	}
}

static int32 ExportNetWaste(const FExportContext& Context, FString& OutCsv)
{
	const uint32 ConnectionCount = CountConnectionsWithPackets(Context);

	// Per-type poll and write counts over the whole trace, and how many of them found nothing to send.
	// Type stats belong to the game instance, so they are not summed per connection.
	TArray<TraceServices::FNetProfilerAggregatedTypeStats> SortedTypeStats;
	TUniquePtr<TraceServices::ITable<TraceServices::FNetProfilerAggregatedTypeStats>> AggregationTable(Context.Provider.CreateGameInstanceTypeStatsAggregation(Context.GameInstanceIndex));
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

	OutCsv = TEXT("Name,PollCount,PollWasteCount,WriteCount,WriteWasteCount,WriteBits,WriteWasteBits,ConnectionCount\n");
	for (const TraceServices::FNetProfilerAggregatedTypeStats& Stats : SortedTypeStats)
	{
		OutCsv += FString::Printf(TEXT("\"%s\",%llu,%llu,%llu,%llu,%llu,%llu,%u\n"),
			*GetCsvName(Context.Provider, Stats.TypeNameIndex), Stats.PollCount, Stats.PollWasteCount, Stats.WriteCount, Stats.WriteWasteCount,
			Stats.WriteBits, Stats.WriteWasteBits, ConnectionCount);
	}
	return SortedTypeStats.Num();
}

static int32 ExportNetStatsTree(const FExportContext& Context, FString& OutCsv)
{
	const uint32 ConnectionCount = CountConnectionsWithPackets(Context);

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

	for (const TraceServices::FNetProfilerConnection& Connection : Context.Connections)
	{
		for (TraceServices::ENetProfilerConnectionMode Mode : Context.Modes)
		{
			const uint32 PacketCount = Context.Provider.GetPacketCount(Connection.ConnectionIndex, Mode);
			if (PacketCount == 0)
			{
				continue;
			}

			// Content events are indexed per connection; find the end of the range from the packets.
			uint32 MaxEventIndexEnd = 0;
			Context.Provider.EnumeratePackets(Connection.ConnectionIndex, Mode, 0, PacketCount - 1, [&MaxEventIndexEnd](const TraceServices::FNetProfilerPacket& Packet)
			{
				MaxEventIndexEnd = FMath::Max(MaxEventIndexEnd, Packet.StartEventIndex + Packet.EventCount);
			});
			if (MaxEventIndexEnd == 0)
			{
				continue;
			}

			NodeStack.Reset();
			Context.Provider.EnumeratePacketContentEventsByIndex(Connection.ConnectionIndex, Mode, 0, MaxEventIndexEnd - 1, [&Nodes, &NodeMap, &NodeStack](const TraceServices::FNetProfilerContentEvent& Event)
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

	OutCsv = TEXT("NodeId,ParentId,Name,Level,TotalInclusiveBits,TotalExclusiveBits,InstanceCount,ConnectionCount\n");
	for (int32 NodeId = 0; NodeId < Nodes.Num(); ++NodeId)
	{
		const FTreeNode& Node = Nodes[NodeId];
		// Exclusive bits = a node's own bits minus those attributed to its children.
		const uint64 Exclusive = Node.Inclusive >= Node.ChildInclusive ? Node.Inclusive - Node.ChildInclusive : 0;
		OutCsv += FString::Printf(TEXT("%d,%d,\"%s\",%u,%llu,%llu,%llu,%u\n"),
			NodeId, Node.ParentId, *GetCsvEventName(Context.Provider, Node.EventTypeIndex), static_cast<uint32>(Node.Level),
			Node.Inclusive, Exclusive, Node.Count, ConnectionCount);
	}
	return Nodes.Num();
}

static int32 ExportNetStats(const FExportContext& Context, FString& OutCsv)
{
	const uint32 ConnectionCount = CountConnectionsWithPackets(Context);

	// Flat per-event-type totals, summed across all connections.
	struct FEventTypeAccumulator
	{
		uint64 TotalInclusiveBits = 0;
		uint64 TotalExclusiveBits = 0;
		uint64 InstanceCount = 0;
	};
	TMap<uint32, FEventTypeAccumulator> AccumulatedStats;

	for (const TraceServices::FNetProfilerConnection& Connection : Context.Connections)
	{
		for (TraceServices::ENetProfilerConnectionMode Mode : Context.Modes)
		{
			const uint32 PacketCount = Context.Provider.GetPacketCount(Connection.ConnectionIndex, Mode);
			if (PacketCount == 0)
			{
				continue;
			}

			TUniquePtr<TraceServices::ITable<TraceServices::FNetProfilerAggregatedStats>> AggregationTable(
				Context.Provider.CreateAggregation(Connection.ConnectionIndex, Mode, 0, PacketCount - 1, 0, TNumericLimits<uint32>::Max()));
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

	OutCsv = TEXT("EventTypeIndex,Name,Level,TotalInclusiveBits,TotalExclusiveBits,InstanceCount,ConnectionCount\n");
	for (const TPair<uint32, FEventTypeAccumulator>& Pair : AccumulatedStats)
	{
		uint16 Level = 0;
		Context.Provider.ReadEventType(Pair.Key, [&Level](const TraceServices::FNetProfilerEventType& EventType)
		{
			Level = EventType.Level;
		});

		OutCsv += FString::Printf(TEXT("%u,\"%s\",%u,%llu,%llu,%llu,%u\n"),
			Pair.Key, *GetCsvEventName(Context.Provider, Pair.Key), static_cast<uint32>(Level),
			Pair.Value.TotalInclusiveBits, Pair.Value.TotalExclusiveBits, Pair.Value.InstanceCount, ConnectionCount);
	}
	return AccumulatedStats.Num();
}

static void WriteUtf8Line(FArchive& FileWriter, FStringView Line)
{
	const auto Utf8Line = StringCast<UTF8CHAR>(Line.GetData(), Line.Len());
	FileWriter.Serialize(const_cast<UTF8CHAR*>(Utf8Line.Get()), Utf8Line.Length() * sizeof(UTF8CHAR));
	UTF8CHAR LineEnd = UTF8CHAR('\n');
	FileWriter.Serialize(&LineEnd, sizeof(LineEnd));
}

static int32 ExportPackets(const FExportContext& Context, FArchive& FileWriter)
{
	const TraceServices::INetProfilerProvider& Provider = Context.Provider;
	const FExportArguments& Arguments = Context.Arguments;
	const uint32 GameInstanceIndex = Context.GameInstanceIndex;

	TMap<uint32, bool> ObjectMatchesNetId;
	auto PacketContainsNetId = [&Provider, &Arguments, GameInstanceIndex, &ObjectMatchesNetId](uint32 ConnectionIndex, TraceServices::ENetProfilerConnectionMode Mode, const TraceServices::FNetProfilerPacket& Packet) -> bool
	{
		bool bContainsNetId = false;
		EnumeratePacketContentEvents(Provider, ConnectionIndex, Mode, Packet, [&Provider, &Arguments, GameInstanceIndex, &ObjectMatchesNetId, &bContainsNetId](const TraceServices::FNetProfilerContentEvent& Event)
		{
			if (bContainsNetId || Event.ObjectInstanceIndex == 0)
			{
				return;
			}
			if (const bool* bCachedMatch = ObjectMatchesNetId.Find(Event.ObjectInstanceIndex))
			{
				bContainsNetId = *bCachedMatch;
				return;
			}
			bool bMatch = false;
			Provider.ReadObject(GameInstanceIndex, Event.ObjectInstanceIndex, [&Arguments, &bMatch](const TraceServices::FNetProfilerObjectInstance& ObjectInstance)
			{
				bMatch = ObjectInstance.NetObjectId == Arguments.NetId.GetValue();
			});
			ObjectMatchesNetId.Add(Event.ObjectInstanceIndex, bMatch);
			bContainsNetId = bMatch;
		});
		return bContainsNetId;
	};

	int32 RowCount = 0;
	WriteUtf8Line(FileWriter, TEXTVIEW("ConnectionId,ConnectionIndex,ConnectionName,ConnectionAddress,Mode,PacketIndex,SequenceNumber,TimeStamp,ContentSizeBits,DeliveryStatus,ConnectionState,EventCount"));
	for (const TraceServices::FNetProfilerConnection& Connection : Context.Connections)
	{
		const uint32 ConnectionIndex = Connection.ConnectionIndex;
		const uint32 ConnectionId = Connection.ConnectionId;
		const FString ConnectionName = EscapeCsvText(Connection.Name);
		const FString ConnectionAddress = EscapeCsvText(Connection.AddressString);

		for (TraceServices::ENetProfilerConnectionMode Mode : Context.Modes)
		{
			const uint32 PacketCount = Provider.GetPacketCount(ConnectionIndex, Mode);
			if (PacketCount == 0)
			{
				continue;
			}

			uint32 PacketIndex = 0;
			Provider.EnumeratePackets(ConnectionIndex, Mode, 0, PacketCount - 1,
				[&FileWriter, &RowCount, &PacketIndex, &Arguments, &PacketContainsNetId, &ConnectionName, &ConnectionAddress, ConnectionIndex, ConnectionId, Mode](const TraceServices::FNetProfilerPacket& Packet)
			{
				if (FileWriter.IsError())
				{
					return;
				}
				const uint32 CurrentPacketIndex = PacketIndex++;
				if ((Arguments.Sequence.IsSet() && Packet.SequenceNumber != Arguments.Sequence.GetValue())
					|| Packet.ContentSizeInBits < Arguments.MinSizeBits
					|| (Arguments.bDroppedOnly && Packet.DeliveryStatus != TraceServices::ENetProfilerDeliveryStatus::Dropped)
					|| (Arguments.NetId.IsSet() && !PacketContainsNetId(ConnectionIndex, Mode, Packet)))
				{
					return;
				}

				WriteUtf8Line(FileWriter, FString::Printf(TEXT("%u,%u,\"%s\",\"%s\",%s,%u,%u,%.6f,%u,%s,%s,%u"),
					ConnectionId, ConnectionIndex, *ConnectionName, *ConnectionAddress, GetModeName(Mode), CurrentPacketIndex, Packet.SequenceNumber, Packet.TimeStamp,
					Packet.ContentSizeInBits, GetDeliveryStatusName(Packet.DeliveryStatus), LexToString(Packet.ConnectionState), Packet.EventCount));
				++RowCount;
			});
		}
	}
	return RowCount;
}

static int32 ExportPacketContent(const FExportContext& Context, FString& OutCsv)
{
	const TraceServices::INetProfilerProvider& Provider = Context.Provider;
	const TCHAR* CommandName = Context.Command.Name;
	FOutputDevice& Ar = Context.Ar;

	if (!Context.Arguments.Sequence.IsSet())
	{
		Ar.Logf(ELogVerbosity::Error, TEXT("%s: missing -sequence=<N>."), CommandName);
		return INDEX_NONE;
	}
	if (Context.Modes.Num() != 1)
	{
		Ar.Logf(ELogVerbosity::Error, TEXT("%s: -mode=both is not supported; pass -mode=outgoing or -mode=incoming."), CommandName);
		return INDEX_NONE;
	}

	const uint32 Sequence = Context.Arguments.Sequence.GetValue();
	const TraceServices::ENetProfilerConnectionMode Mode = Context.Modes[0];

	TArray<const TraceServices::FNetProfilerConnection*> ConnectionsWithPackets;
	for (const TraceServices::FNetProfilerConnection& Connection : Context.Connections)
	{
		if (Provider.GetPacketCount(Connection.ConnectionIndex, Mode) > 0)
		{
			ConnectionsWithPackets.Add(&Connection);
		}
	}
	if (ConnectionsWithPackets.Num() != 1)
	{
		if (ConnectionsWithPackets.IsEmpty())
		{
			const TraceServices::ENetProfilerConnectionMode OtherMode = Mode == TraceServices::ENetProfilerConnectionMode::Outgoing ? TraceServices::ENetProfilerConnectionMode::Incoming : TraceServices::ENetProfilerConnectionMode::Outgoing;
			const bool bOtherModeHasPackets = Context.Connections.ContainsByPredicate([&Provider, OtherMode](const TraceServices::FNetProfilerConnection& Connection)
			{
				return Provider.GetPacketCount(Connection.ConnectionIndex, OtherMode) > 0;
			});
			if (bOtherModeHasPackets)
			{
				Ar.Logf(ELogVerbosity::Error, TEXT("%s: no selected connection has %s packets; try -mode=%s."), CommandName, GetModeName(Mode), GetModeName(OtherMode));
			}
			else
			{
				Ar.Logf(ELogVerbosity::Error, TEXT("%s: no selected connection has packets."), CommandName);
			}
		}
		else
		{
			const TCHAR* Hint = Context.Arguments.ConnectionId.IsSet() ? TEXT("-connectionIndex=<index>") : TEXT("-connection=<id> or -connectionIndex=<index>");
			Ar.Logf(ELogVerbosity::Error, TEXT("%s: %d connections have %s packets; pass %s. Available connection ids: [%s]."),
				CommandName, ConnectionsWithPackets.Num(), GetModeName(Mode), Hint, *FormatConnectionIds(ConnectionsWithPackets));
		}
		return INDEX_NONE;
	}

	const TraceServices::FNetProfilerConnection& Connection = *ConnectionsWithPackets[0];
	const uint32 ConnectionIndex = Connection.ConnectionIndex;
	const uint32 ConnectionId = Connection.ConnectionId;
	const int32 PacketIndex = Provider.FindPacketIndexFromPacketSequence(ConnectionIndex, Mode, Sequence);
	if (PacketIndex < 0)
	{
		const uint32 PacketCount = Provider.GetPacketCount(ConnectionIndex, Mode);
		uint32 FirstSequence = 0;
		uint32 LastSequence = 0;
		Provider.EnumeratePackets(ConnectionIndex, Mode, 0, 0, [&FirstSequence](const TraceServices::FNetProfilerPacket& Packet)
		{
			FirstSequence = Packet.SequenceNumber;
		});
		Provider.EnumeratePackets(ConnectionIndex, Mode, PacketCount - 1, PacketCount - 1, [&LastSequence](const TraceServices::FNetProfilerPacket& Packet)
		{
			LastSequence = Packet.SequenceNumber;
		});
		Ar.Logf(ELogVerbosity::Error, TEXT("%s: connection %u has no %s packet with sequence %u. Its %s packets have sequences %u to %u."),
			CommandName, ConnectionId, GetModeName(Mode), Sequence, GetModeName(Mode), FirstSequence, LastSequence);
		return INDEX_NONE;
	}

	TraceServices::FNetProfilerPacket Packet = {};
	Provider.EnumeratePackets(ConnectionIndex, Mode, static_cast<uint32>(PacketIndex), static_cast<uint32>(PacketIndex), [&Packet](const TraceServices::FNetProfilerPacket& InPacket)
	{
		Packet = InPacket;
	});

	Ar.Logf(TEXT("%s: connection %u (index %u), %s packet %d (sequence %u): %u content bits, %s."),
		CommandName, ConnectionId, ConnectionIndex, GetModeName(Mode), PacketIndex, Packet.SequenceNumber, Packet.ContentSizeInBits, GetDeliveryStatusName(Packet.DeliveryStatus));

	const uint32 GameInstanceIndex = Context.GameInstanceIndex;
	int32 EventIndex = 0;
	OutCsv = TEXT("EventIndex,Level,Name,ObjectName,NetId,StartPos,EndPos,Bits,ChannelIndex,BunchSeq,Reliable,Open,Close,Partial,PartialInitial,PartialFinal,CommitInjectDepth,IsCommitSummary\n");
	EnumeratePacketContentEvents(Provider, ConnectionIndex, Mode, Packet, [&Provider, &OutCsv, &EventIndex, GameInstanceIndex](const TraceServices::FNetProfilerContentEvent& Event)
	{
		// Like the Packet Content view, name object events by their object, which may have been renamed from "Pending" after the event.
		uint32 NameIndex = Event.NameIndex;
		FString ObjectName;
		FString NetId;
		if (Event.ObjectInstanceIndex != 0)
		{
			Provider.ReadObject(GameInstanceIndex, Event.ObjectInstanceIndex, [&Provider, &NameIndex, &ObjectName, &NetId](const TraceServices::FNetProfilerObjectInstance& ObjectInstance)
			{
				NameIndex = ObjectInstance.NameIndex;
				ObjectName = GetCsvName(Provider, ObjectInstance.NameIndex);
				NetId = FString::Printf(TEXT("%llu"), ObjectInstance.NetObjectId);
			});
		}

		FString BunchColumns = TEXT(",,,,,,,");
		if (Event.BunchInfo.bIsValid)
		{
			BunchColumns = FString::Printf(TEXT("%u,%u,%u,%u,%u,%u,%u,%u"),
				static_cast<uint32>(Event.BunchInfo.ChannelIndex), static_cast<uint32>(Event.BunchInfo.Seq),
				static_cast<uint32>(Event.BunchInfo.bReliable), static_cast<uint32>(Event.BunchInfo.bOpen), static_cast<uint32>(Event.BunchInfo.bClose),
				static_cast<uint32>(Event.BunchInfo.bPartial), static_cast<uint32>(Event.BunchInfo.bPartialInitial), static_cast<uint32>(Event.BunchInfo.bPartialFinal));
		}

		const uint32 StartPos = static_cast<uint32>(Event.StartPos);
		const uint32 EndPos = static_cast<uint32>(Event.EndPos);
		OutCsv += FString::Printf(TEXT("%d,%u,\"%s\",\"%s\",%s,%u,%u,%u,%s,%u,%u\n"),
			EventIndex, static_cast<uint32>(Event.Level), *GetCsvName(Provider, NameIndex), *ObjectName, *NetId,
			StartPos, EndPos, EndPos - StartPos, *BunchColumns, static_cast<uint32>(Event.CommitInjectDepth), static_cast<uint32>(Event.bIsCommitSummary));
		++EventIndex;
	});
	return EventIndex;
}

} // namespace NetworkingExport

////////////////////////////////////////////////////////////////////////////////////////////////////

bool FNetworkingProfilerManager::Exec(const TCHAR* Cmd, FOutputDevice& Ar)
{
	using namespace NetworkingExport;

	const FExportCommand* Command = nullptr;
	for (const FExportCommand& ExportCommand : ExportCommands)
	{
		if (FParse::Command(&Cmd, ExportCommand.Name))
		{
			Command = &ExportCommand;
			break;
		}
	}
	if (!Command)
	{
		return false;
	}

	const TCHAR* CommandName = Command->Name;
	Ar.Logf(TEXT("%s %s"), CommandName, Cmd);

	FExportArguments Arguments;
	if (!ParseExportArguments(*Command, Cmd, Ar, Arguments))
	{
		return true;
	}

	if (Command->Type == EExportType::NetWaste && Arguments.bExportIncoming)
	{
		Ar.Logf(ELogVerbosity::Warning, TEXT("%s: network waste is only recorded for outgoing packets; exporting outgoing only."), CommandName);
		Arguments.bExportOutgoing = true;
		Arguments.bExportIncoming = false;
	}

	TSharedPtr<const TraceServices::IAnalysisSession> Session = FInsightsManager::Get()->GetSession();
	if (!Session.IsValid())
	{
		Ar.Logf(ELogVerbosity::Error, TEXT("%s: no analysis session."), CommandName);
		return true;
	}

	FString Output;
	int32 RowCount = 0;
	bool bFileWritten = false;

	{
		TraceServices::FAnalysisSessionReadScope SessionReadScope(*Session.Get());

		const TraceServices::INetProfilerProvider* NetProfilerProvider = TraceServices::ReadNetProfilerProvider(*Session.Get());
		if (!NetProfilerProvider || NetProfilerProvider->GetNetTraceVersion() == 0)
		{
			Ar.Logf(ELogVerbosity::Error, TEXT("%s: trace has no network data."), CommandName);
			return true;
		}

		TArray<TraceServices::FNetProfilerGameInstance> GameInstances;
		const TraceServices::FNetProfilerGameInstance* TargetGameInstance = ResolveGameInstance(*NetProfilerProvider, Arguments, CommandName, Ar, GameInstances);
		if (!TargetGameInstance)
		{
			return true;
		}

		FExportContext Context{ *NetProfilerProvider, *Command, Arguments, Ar, TargetGameInstance->GameInstanceIndex };
		if (!CollectConnections(Context))
		{
			return true;
		}

		if (Arguments.bExportOutgoing)
		{
			Context.Modes.Add(TraceServices::ENetProfilerConnectionMode::Outgoing);
		}
		if (Arguments.bExportIncoming)
		{
			Context.Modes.Add(TraceServices::ENetProfilerConnectionMode::Incoming);
		}

		switch (Command->Type)
		{
		case EExportType::NetWaste:
			RowCount = ExportNetWaste(Context, Output);
			break;
		case EExportType::NetStatsTree:
			RowCount = ExportNetStatsTree(Context, Output);
			break;
		case EExportType::Packets:
		{
			TUniquePtr<FArchive> FileWriter(IFileManager::Get().CreateFileWriter(*Arguments.Filename));
			if (!FileWriter)
			{
				Ar.Logf(ELogVerbosity::Error, TEXT("%s: failed to write file \"%s\"."), CommandName, *Arguments.Filename);
				return true;
			}
			RowCount = ExportPackets(Context, *FileWriter);
			if (!FileWriter->Close())
			{
				FileWriter.Reset();
				IFileManager::Get().Delete(*Arguments.Filename);
				Ar.Logf(ELogVerbosity::Error, TEXT("%s: failed to write file \"%s\"."), CommandName, *Arguments.Filename);
				return true;
			}
			bFileWritten = true;
			break;
		}
		case EExportType::PacketContent:
			RowCount = ExportPacketContent(Context, Output);
			break;
		case EExportType::NetStats:
		default:
			RowCount = ExportNetStats(Context, Output);
			break;
		}
	}

	if (RowCount == INDEX_NONE)
	{
		return true;
	}

	if (!bFileWritten && !FFileHelper::SaveStringToFile(Output, *Arguments.Filename, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
	{
		Ar.Logf(ELogVerbosity::Error, TEXT("%s: failed to write file \"%s\"."), CommandName, *Arguments.Filename);
		return true;
	}

	Ar.Logf(TEXT("%s: wrote %d rows to \"%s\"."), CommandName, RowCount, *Arguments.Filename);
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
