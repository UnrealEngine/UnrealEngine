// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NetProfilerProvider.h"
#include "Algo/BinarySearch.h"
#include "AnalysisServicePrivate.h"
#include "Containers/ArrayView.h"
#include "Common/StringStore.h"

namespace TraceServices
{

const TCHAR* LexToString(const ENetProfilerChannelCloseReason Value)
{
	switch (Value)
	{
	case ENetProfilerChannelCloseReason::Destroyed:
		return TEXT("Destroyed");
	case ENetProfilerChannelCloseReason::Dormancy:
		return TEXT("Dormancy");
	case ENetProfilerChannelCloseReason::LevelUnloaded:
		return TEXT("LevelUnloaded");
	case ENetProfilerChannelCloseReason::Relevancy:
		return TEXT("Relevancy");
	case ENetProfilerChannelCloseReason::TearOff:
		return TEXT("TearOff");
	}

	return TEXT("Unknown");
}

const TCHAR* LexToString(const ENetProfilerConnectionState Value)
{
	switch (Value)
	{
	case ENetProfilerConnectionState::USOCK_Closed:
		return TEXT("Closed");
	case ENetProfilerConnectionState::USOCK_Open:
		return TEXT("Open");
	case ENetProfilerConnectionState::USOCK_Pending:
		return TEXT("Pending");
	case ENetProfilerConnectionState::USOCK_Invalid:
	default:
		return TEXT("Invalid");
	}
}

FNetProfilerProvider::FNetProfilerProvider(IAnalysisSession& InSession)
	: Session(InSession)
	, Connections(InSession.GetLinearAllocator(), 4096)
	, NetTraceVersion(0U)
	, ConnectionChangeCount(0u)
	, GameInstanceChangeCount(0u)
{
	// Use name index 0 to indicate that we do not know the name
	AddNetProfilerName(TEXT("N/A"));

	AggregatedStatsTableLayout.
		AddColumn(&FNetProfilerAggregatedStats::EventTypeIndex, TEXT("EventTypeIndex")).
		AddColumn(&FNetProfilerAggregatedStats::InstanceCount, TEXT("Count")).
		AddColumn(&FNetProfilerAggregatedStats::TotalInclusive, TEXT("Incl")).
		AddColumn(&FNetProfilerAggregatedStats::MaxInclusive, TEXT("I.Max")).
		AddColumn(&FNetProfilerAggregatedStats::AverageInclusive, TEXT("I.Avg")).
		AddColumn(&FNetProfilerAggregatedStats::TotalExclusive, TEXT("Excl")).
		AddColumn(&FNetProfilerAggregatedStats::MaxExclusive, TEXT("E.Max"));

	AggregatedTypeStatsTableLayout.
		AddColumn(&FNetProfilerAggregatedTypeStats::TypeNameIndex, TEXT("TypeNameIndex")).
		AddColumn(&FNetProfilerAggregatedTypeStats::PollCount, TEXT("Polled")).
		AddColumn(&FNetProfilerAggregatedTypeStats::PollWasteCount, TEXT("PollWaste")).
		AddColumn(&FNetProfilerAggregatedTypeStats::WriteCount, TEXT("Written")).
		AddColumn(&FNetProfilerAggregatedTypeStats::WriteWasteCount, TEXT("WriteWaste")).
		AddColumn(&FNetProfilerAggregatedTypeStats::WriteBits, TEXT("WriteBits")).
		AddColumn(&FNetProfilerAggregatedTypeStats::WriteWasteBits, TEXT("WriteWasteBits"));

	AggregatedPropertyStatsTableLayout.
		AddColumn(&FNetProfilerAggregatedPropertyStats::StateNameIndex, TEXT("StateNameIndex")).
		AddColumn(&FNetProfilerAggregatedPropertyStats::PropertyNameIndex, TEXT("PropertyNameIndex")).
		AddColumn(&FNetProfilerAggregatedPropertyStats::PollCount, TEXT("Polled"));
}

FNetProfilerProvider::~FNetProfilerProvider()
{
}

void FNetProfilerProvider::SetNetTraceVersion(uint32 Version)
{
	Session.WriteAccessCheck();

	NetTraceVersion = Version;
}

uint32 FNetProfilerProvider::GetNetTraceVersion() const
{
	return NetTraceVersion;
}

FNetProfilerNameIndexType FNetProfilerProvider::AddNetProfilerName(const TCHAR* Name)
{
	Session.WriteAccessCheck();

	FNetProfilerName& NewName = Names.AddDefaulted_GetRef();
	NewName.NameIndex = Names.Num() - 1;
	NewName.Name = Session.StoreString(Name);

	return NewName.NameIndex;
}

const FNetProfilerName* FNetProfilerProvider::GetNetProfilerName(FNetProfilerNameIndexType NameIndex) const
{
	return NameIndex < (uint32)Names.Num() ? &Names[NameIndex] : nullptr;
}

uint32 FNetProfilerProvider::AddNetProfilerEventType(FNetProfilerNameIndexType NameIndex, uint32 Level)
{
	Session.WriteAccessCheck();

	FNetProfilerEventType& NewEventType = EventTypes.AddDefaulted_GetRef();
	NewEventType.EventTypeIndex = EventTypes.Num() - 1;
	NewEventType.NameIndex = NameIndex;
	NewEventType.Name = GetNetProfilerName(NameIndex)->Name;
	NewEventType.Level = IntCastChecked<uint16>(Level);

	return NewEventType.EventTypeIndex;
}

const FNetProfilerEventType* FNetProfilerProvider::GetNetProfilerEventType(uint32 EventTypeIndex) const
{
	return EventTypeIndex < (uint32)EventTypes.Num() ? &EventTypes[EventTypeIndex] : nullptr;
}

uint32 FNetProfilerProvider::AddNetProfilerStatsCounterType(FNetProfilerNameIndexType NameIndex, ENetProfilerStatsCounterType Type)
{
	Session.WriteAccessCheck();

	FNetProfilerStatsCounterType& NewStatsCounterType = StatsCounterTypes.AddDefaulted_GetRef();
	NewStatsCounterType.StatsCounterTypeIndex = StatsCounterTypes.Num() - 1;
	NewStatsCounterType.NameIndex = NameIndex;
	NewStatsCounterType.Type = Type;

	return NewStatsCounterType.StatsCounterTypeIndex;
}

const FNetProfilerStatsCounterType* FNetProfilerProvider::GetNetProfilerStatsCounterType(uint32 StatsCounterTypeIndex) const
{
	return StatsCounterTypeIndex < (uint32)StatsCounterTypes.Num() ? &StatsCounterTypes[StatsCounterTypeIndex] : nullptr;
}

FNetProfilerGameInstanceInternal& FNetProfilerProvider::CreateGameInstance()
{
	Session.WriteAccessCheck();

	FNetProfilerGameInstanceInternal& GameInstance = GameInstances.AddDefaulted_GetRef();
	GameInstance.Instance.GameInstanceIndex = GameInstances.Num() - 1;

	GameInstance.Objects = (TPagedArray<FNetProfilerObjectInstance>*)Session.GetLinearAllocator().Allocate(sizeof(TPagedArray<FNetProfilerObjectInstance>));
	new (GameInstance.Objects) TPagedArray<FNetProfilerObjectInstance>(Session.GetLinearAllocator(), 4096);
	GameInstance.ObjectsChangeCount = 0u;

	GameInstance.Frames = (TPagedArray<FNetProfilerFrame>*)Session.GetLinearAllocator().Allocate(sizeof(TPagedArray<FNetProfilerFrame>));
	new (GameInstance.Frames) TPagedArray<FNetProfilerFrame>(Session.GetLinearAllocator(), 4096);
	GameInstance.FramesChangeCount = 0u;

	GameInstance.FrameStats = (TPagedArray<FNetProfilerStats>*)Session.GetLinearAllocator().Allocate(sizeof(TPagedArray<FNetProfilerStats>));
	new (GameInstance.FrameStats) TPagedArray<FNetProfilerStats>(Session.GetLinearAllocator(), 4096);

	GameInstance.TypeStatsSamples = (TPagedArray<FNetProfilerTypeStatsSample>*)Session.GetLinearAllocator().Allocate(sizeof(TPagedArray<FNetProfilerTypeStatsSample>));
	new (GameInstance.TypeStatsSamples) TPagedArray<FNetProfilerTypeStatsSample>(Session.GetLinearAllocator(), 4096);

	GameInstance.PropertyStatsEntries = (TPagedArray<FNetProfilerPropertyStatsEntry>*)Session.GetLinearAllocator().Allocate(sizeof(TPagedArray<FNetProfilerPropertyStatsEntry>));
	new (GameInstance.PropertyStatsEntries) TPagedArray<FNetProfilerPropertyStatsEntry>(Session.GetLinearAllocator(), 4096);

	// We reserve object index 0 as an invalid object
	CreateObject(GameInstance.Instance.GameInstanceIndex);

	MarkGameInstancesDirty();

	return GameInstance;
}

FNetProfilerGameInstanceInternal* FNetProfilerProvider::EditGameInstance(uint32 GameInstanceIndex)
{
	Session.WriteAccessCheck();

	if (ensure(GameInstanceIndex < (uint32)GameInstances.Num()))
	{
		return &GameInstances[GameInstanceIndex];
	}
	else
	{
		return nullptr;
	}
}

void FNetProfilerProvider::MarkGameInstancesDirty()
{
	Session.WriteAccessCheck();
	++GameInstanceChangeCount;
}

FNetProfilerConnectionInternal& FNetProfilerProvider::CreateConnection(uint32 GameInstanceIndex)
{
	Session.WriteAccessCheck();

	FNetProfilerGameInstanceInternal* GameInstance = EditGameInstance(GameInstanceIndex);
	check(GameInstance);

	// Create new connection
	uint32 ConnectionIndex = static_cast<uint32>(Connections.Num());
	FNetProfilerConnectionInternal& Connection = Connections.PushBack();

	Connection.Connection.ConnectionIndex = ConnectionIndex;
	Connection.Connection.GameInstanceIndex = GameInstanceIndex;
	Connection.Connection.bHasIncomingData = false;
	Connection.Connection.bHasOutgoingData = false;

	GameInstance->Connections.Push(ConnectionIndex);

	// Allocate storage for packets and events
	Connection.Data[ENetProfilerConnectionMode::Outgoing] = (FNetProfilerConnectionData*)Session.GetLinearAllocator().Allocate(sizeof(FNetProfilerConnectionData));
	new (Connection.Data[ENetProfilerConnectionMode::Outgoing]) FNetProfilerConnectionData(Session.GetLinearAllocator());

	Connection.Data[ENetProfilerConnectionMode::Incoming] = (FNetProfilerConnectionData*)Session.GetLinearAllocator().Allocate(sizeof(FNetProfilerConnectionData));
	new (Connection.Data[ENetProfilerConnectionMode::Incoming]) FNetProfilerConnectionData(Session.GetLinearAllocator());

	++ConnectionChangeCount;

	return Connection;
}

FNetProfilerObjectInstance& FNetProfilerProvider::CreateObject(uint32 GameInstanceIndex)
{
	Session.WriteAccessCheck();

	FNetProfilerGameInstanceInternal* GameInstance = EditGameInstance(GameInstanceIndex);
	check(GameInstance);

	FNetProfilerObjectInstance& Object = GameInstance->Objects->PushBack();
	Object.ObjectIndex = static_cast<uint32>(GameInstance->Objects->Num()) - 1;
	++GameInstance->ObjectsChangeCount;

	return Object;
}

FNetProfilerObjectInstance* FNetProfilerProvider::EditObject(uint32 GameInstanceIndex, uint32 ObjectIndex)
{
	Session.WriteAccessCheck();

	FNetProfilerGameInstanceInternal* GameInstance = EditGameInstance(GameInstanceIndex);
	check(GameInstance);

	if (ensure(ObjectIndex < (uint32)GameInstance->Objects->Num()))
	{
		++GameInstance->ObjectsChangeCount;
		return &(*GameInstance->Objects)[ObjectIndex];
	}
	else
	{
		return nullptr;
	}
}

FNetProfilerConnectionInternal* FNetProfilerProvider::EditConnection(uint32 ConnectionIndex)
{
	Session.WriteAccessCheck();

	if (ensure(ConnectionIndex < (uint32)Connections.Num()))
	{
		++ConnectionChangeCount;
		return &Connections[ConnectionIndex];
	}
	else
	{
		return nullptr;
	}
}

void FNetProfilerProvider::EditPacketDeliveryStatus(uint32 ConnectionIndex, ENetProfilerConnectionMode Mode, uint32 SequenceNumber, ENetProfilerDeliveryStatus DeliveryStatus)
{
	check(ConnectionIndex < (uint32)Connections.Num());

	FNetProfilerConnectionInternal& Connection = Connections[ConnectionIndex];
	FNetProfilerConnectionData& Data = *Connections[ConnectionIndex].Data[Mode];

	// try to locate packet
	uint32 PacketCount = static_cast<uint32>(Data.Packets.Num());
	for (uint32 It = 0; It < PacketCount; ++It)
	{
		const uint32 PacketIndex = PacketCount - It - 1u;
		if (Data.Packets[PacketIndex].SequenceNumber == SequenceNumber)
		{
			Data.Packets[PacketIndex].DeliveryStatus = DeliveryStatus;
			++Data.PacketChangeCount;
			return;
		}
	}
}

FNetProfilerConnectionData& FNetProfilerProvider::EditConnectionData(uint32 ConnectionIndex, ENetProfilerConnectionMode Mode)
{
	check(ConnectionIndex < (uint32)Connections.Num());

	FNetProfilerConnectionInternal& Connection = Connections[ConnectionIndex];

	if (Mode == ENetProfilerConnectionMode::Incoming && !Connection.Connection.bHasIncomingData)
	{
		Connection.Connection.bHasIncomingData = true;
		++ConnectionChangeCount;
	}
	if (Mode == ENetProfilerConnectionMode::Outgoing && !Connection.Connection.bHasOutgoingData)
	{
		Connection.Connection.bHasOutgoingData = true;
		++ConnectionChangeCount;
	}

	return *Connections[ConnectionIndex].Data[Mode];
}

void FNetProfilerProvider::ReadNames(TFunctionRef<void(const FNetProfilerName*, uint64)> Callback) const
{
	Session.ReadAccessCheck();

	Callback(Names.GetData(), Names.Num());
}

void FNetProfilerProvider::ReadName(uint32 NameIndex, TFunctionRef<void(const FNetProfilerName&)> Callback) const
{
	Session.ReadAccessCheck();
	check(NameIndex < (uint32)Names.Num());

	Callback(*GetNetProfilerName(NameIndex));
}

void FNetProfilerProvider::ReadEventTypes(TFunctionRef<void(const FNetProfilerEventType*, uint64)> Callback) const
{
	Session.ReadAccessCheck();

	Callback(EventTypes.GetData(), EventTypes.Num());
}

void FNetProfilerProvider::ReadEventType(uint32 EventTypeIndex, TFunctionRef<void(const FNetProfilerEventType&)> Callback) const
{
	Session.ReadAccessCheck();
	check(EventTypeIndex < (uint32)EventTypes.Num());

	Callback(*GetNetProfilerEventType(EventTypeIndex));
}

void FNetProfilerProvider::ReadNetStatsCounterTypes(TFunctionRef<void(const FNetProfilerStatsCounterType*, uint64)> Callback) const
{
	Session.ReadAccessCheck();

	Callback(StatsCounterTypes.GetData(), StatsCounterTypes.Num());
}

void FNetProfilerProvider::ReadNetStatsCounterType(uint32 TypeIndex, TFunctionRef<void(const FNetProfilerStatsCounterType&)> Callback) const
{
	Session.ReadAccessCheck();
	check(TypeIndex < (uint32)StatsCounterTypes.Num());

	Callback(*GetNetProfilerStatsCounterType(TypeIndex));
}

void FNetProfilerProvider::ReadGameInstances(TFunctionRef<void(const FNetProfilerGameInstance&)> Callback) const
{
	Session.ReadAccessCheck();

	for (const FNetProfilerGameInstanceInternal& Instance : GameInstances)
	{
		Callback(Instance.Instance);
	}
}

uint32 FNetProfilerProvider::GetConnectionCount(uint32 GameInstanceIndex) const
{
	Session.ReadAccessCheck();

	check(GameInstanceIndex < (uint32)GameInstances.Num());

	const FNetProfilerGameInstanceInternal& GameInstance = GameInstances[GameInstanceIndex];

	return GameInstance.Connections.Num();
}

void FNetProfilerProvider::ReadConnections(uint32 GameInstanceIndex, TFunctionRef<void(const FNetProfilerConnection&)> Callback) const
{
	Session.ReadAccessCheck();

	check(GameInstanceIndex < (uint32)GameInstances.Num());

	const FNetProfilerGameInstanceInternal& GameInstance = GameInstances[GameInstanceIndex];

	for (uint32 ConnectionIndex : MakeArrayView(GameInstance.Connections.GetData(), GameInstance.Connections.Num()))
	{
		Callback(Connections[ConnectionIndex].Connection);
	}
}

void FNetProfilerProvider::ReadConnection(uint32 ConnectionIndex, TFunctionRef<void(const FNetProfilerConnection&)> Callback) const
{
	Session.ReadAccessCheck();

	check(ConnectionIndex < Connections.Num());

	Callback(Connections[ConnectionIndex].Connection);
}

uint32 FNetProfilerProvider::GetObjectCount(uint32 GameInstanceIndex) const
{
	Session.ReadAccessCheck();

	check(GameInstanceIndex < (uint32)GameInstances.Num());

	const FNetProfilerGameInstanceInternal& GameInstance = GameInstances[GameInstanceIndex];

	return static_cast<uint32>(GameInstance.Objects->Num());
}

void FNetProfilerProvider::ReadObjects(uint32 GameInstanceIndex, TFunctionRef<void(const FNetProfilerObjectInstance&)> Callback) const
{
	Session.ReadAccessCheck();

	check(GameInstanceIndex < (uint32)GameInstances.Num());

	const FNetProfilerGameInstanceInternal& GameInstance = GameInstances[GameInstanceIndex];
	const auto& Objects = *GameInstance.Objects;

	const uint32 ObjectsEndIt = static_cast<uint32>(GameInstance.Objects->Num());
	for (uint32 ObjectsIt = 0; ObjectsIt < ObjectsEndIt; ++ObjectsIt)
	{
		Callback(Objects[ObjectsIt]);
	}
}

void FNetProfilerProvider::ReadObject(uint32 GameInstanceIndex, uint32 ObjectIndex, TFunctionRef<void(const FNetProfilerObjectInstance&)> Callback) const
{
	Session.ReadAccessCheck();

	check(GameInstanceIndex < (uint32)GameInstances.Num());

	const FNetProfilerGameInstanceInternal& GameInstance = GameInstances[GameInstanceIndex];

	check(ObjectIndex < GameInstance.Objects->Num());

	Callback((*GameInstance.Objects)[ObjectIndex]);
}

uint32 FNetProfilerProvider::GetObjectsChangeCount(uint32 GameInstanceIndex) const
{
	Session.ReadAccessCheck();

	check(GameInstanceIndex < (uint32)GameInstances.Num());

	const FNetProfilerGameInstanceInternal& GameInstance = GameInstances[GameInstanceIndex];

	return GameInstance.ObjectsChangeCount;
}

int32 FNetProfilerProvider::FindPacketIndexFromPacketSequence(uint32 ConnectionIndex, ENetProfilerConnectionMode Mode, uint32 SequenceNumber) const
{
	Session.ReadAccessCheck();

	check(ConnectionIndex < Connections.Num());

	const auto& Packets = Connections[ConnectionIndex].Data[Mode]->Packets;
	const int32 PacketCount = (int32)Packets.Num();

	if (PacketCount == 0)
	{
		return -1;
	}

	if (SequenceNumber < Packets[0].SequenceNumber)
	{
		return -1;
	}

	if (SequenceNumber > Packets[PacketCount - 1].SequenceNumber)
	{
		return -1;
	}

	// Brute force it, we can cache some data to speed this up if necessary
	for (int32 PacketIt = 0, PacketEndIt = PacketCount - 1; PacketIt <= PacketEndIt; ++PacketIt)
	{
		if (Packets[PacketIt].SequenceNumber == SequenceNumber)
		{
			return PacketIt;
		}
	}

	return -1;
}

uint32 FNetProfilerProvider::GetPacketCount(uint32 ConnectionIndex, ENetProfilerConnectionMode Mode) const
{
	Session.ReadAccessCheck();

	check(ConnectionIndex < Connections.Num());

	const auto& Packets = Connections[ConnectionIndex].Data[Mode]->Packets;

	return static_cast<uint32>(Packets.Num());
}

void FNetProfilerProvider::EnumeratePackets(uint32 ConnectionIndex, ENetProfilerConnectionMode Mode, uint32 PacketIndexIntervalStart, uint32 PacketIndexIntervalEnd, TFunctionRef<void(const FNetProfilerPacket&)> Callback) const
{
	Session.ReadAccessCheck();

	check(ConnectionIndex < Connections.Num());

	const auto& Packets = Connections[ConnectionIndex].Data[Mode]->Packets;

	const uint32 PacketCount = static_cast<uint32>(Packets.Num());

	// [PacketIndexIntervalStart, PacketIndexIntervalEnd] is an inclusive interval.
	if (PacketCount == 0 || PacketIndexIntervalStart > PacketIndexIntervalEnd)
	{
		return;
	}

	for (uint32 PacketIt = PacketIndexIntervalStart, PacketEndIt = FMath::Min(PacketIndexIntervalEnd, PacketCount - 1u); PacketIt <= PacketEndIt; ++PacketIt)
	{
		Callback(Packets[PacketIt]);
	}
}

// Enumerate packet content events by range
void FNetProfilerProvider::EnumeratePacketContentEventsByIndex(uint32 ConnectionIndex, ENetProfilerConnectionMode Mode, uint32 StartEventIndex, uint32 EndEventIndex, TFunctionRef<void(const FNetProfilerContentEvent&)> Callback) const
{
	Session.ReadAccessCheck();

	check(ConnectionIndex < Connections.Num());

	const auto& ContentEvents = Connections[ConnectionIndex].Data[Mode]->ContentEvents;

	const uint32 EventCount = static_cast<uint32>(ContentEvents.Num());

	// [StartEventIndex, EndEventIndex] is an inclusive interval.
	if (EventCount == 0 || StartEventIndex > EndEventIndex)
	{
		return;
	}

	for (uint32 EventIt = StartEventIndex, EventEndIt = FMath::Min(EndEventIndex, EventCount - 1u); EventIt <= EventEndIt; ++EventIt)
	{
		Callback(ContentEvents[EventIt]);
	}
}

void FNetProfilerProvider::EnumeratePacketContentEventsByPosition(uint32 ConnectionIndex, ENetProfilerConnectionMode Mode, uint32 PacketIndex, uint32 StartPos, uint32 EndPos, TFunctionRef<void(const FNetProfilerContentEvent&)> Callback) const
{
	Session.ReadAccessCheck();

	check(ConnectionIndex < Connections.Num());

	 const FNetProfilerConnectionData& ConnectionData = * Connections[ConnectionIndex].Data[Mode];

	const FNetProfilerPacket& Packet = ConnectionData.Packets[PacketIndex];
	if (Packet.EventCount == 0u)
	{
		return;
	}

	const uint32 StartEventIndex = Packet.StartEventIndex;
	const uint32 EndEventIndex = StartEventIndex + Packet.EventCount - 1u;

	const auto& ContentEvents = ConnectionData.ContentEvents;

	// The input [StartPos, EndPos) is an exclusive bit range.
	// Also, the [StartPos, EndPos) for ContentEvents[EventIt] is an exclusive bit range.

	// Enumerate all events in the packet to properly support events injected as they might be injected at the end.
	for (uint32 EventIt = StartEventIndex; EventIt <= EndEventIndex; ++EventIt)
	{
		const FNetProfilerContentEvent& ContentEvent = ContentEvents[EventIt];
		if (ContentEvent.EndPos > StartPos && ContentEvent.StartPos < EndPos)
		{
			Callback(ContentEvent);
			EndPos = FMath::Max(EndPos, (uint32)ContentEvent.EndPos);
		}
	}
}

uint32 FNetProfilerProvider::GetPacketChangeCount(uint32 ConnectionIndex, ENetProfilerConnectionMode Mode) const
{
	Session.ReadAccessCheck();
	check(ConnectionIndex < Connections.Num());

	return Connections[ConnectionIndex].Data[Mode]->PacketChangeCount;
}

uint32 FNetProfilerProvider::GetPacketContentEventChangeCount(uint32 ConnectionIndex, ENetProfilerConnectionMode Mode) const
{
	Session.ReadAccessCheck();
	check(ConnectionIndex < Connections.Num());

	return Connections[ConnectionIndex].Data[Mode]->ContentEventChangeCount;
}

ITable<FNetProfilerAggregatedStats>* FNetProfilerProvider::CreateAggregation(uint32 ConnectionIndex, ENetProfilerConnectionMode Mode, uint32 PacketIndexIntervalStart, uint32 PacketIndexIntervalEnd, uint32 StartPosition, uint32 EndPosition) const
{
	Session.ReadAccessCheck();

	if (!ensure(ConnectionIndex < Connections.Num()))
	{
		return nullptr;
	}

	// [PacketIndexIntervalStart, PacketIndexIntervalEnd] is an inclusive interval.
	if (!ensure(PacketIndexIntervalStart <= PacketIndexIntervalEnd))
	{
		return nullptr;
	}

	const auto& Packets = Connections[ConnectionIndex].Data[Mode]->Packets;
	const uint32 PacketCount = static_cast<uint32>(Packets.Num());

	if (!ensure(PacketCount > 0))
	{
		return nullptr;
	}

	struct FStackEntry
	{
		uint32 EventTypeIndex = 0U;
		uint32 StartPos = 0U;
		uint32 EndPos = 0U;
		uint32 ExclusiveAccumulator = 0U;
	};

	struct FStatsHelper
	{
		TMap<uint32, FNetProfilerAggregatedStats> AggregatedStats;
		uint64 StackSize;
		TArray<FStackEntry> Stack;
	};

	FStatsHelper Helper;
	Helper.AggregatedStats.Reserve(EventTypes.Num());
	Helper.StackSize = 0; // stack is empty
	Helper.Stack.SetNum(256);

	auto GetStatsFunction = [&Helper, this](const FNetProfilerContentEvent& ContentEvent)
	{
		// Commit summaries share event type with the injected body root and would double-count it
		if (ContentEvent.bIsCommitSummary)
		{
			return;
		}

		FNetProfilerAggregatedStats* StatsEntry = Helper.AggregatedStats.Find(ContentEvent.EventTypeIndex);
		if (!StatsEntry)
		{
			StatsEntry = &Helper.AggregatedStats.Add(ContentEvent.EventTypeIndex);
			StatsEntry->EventTypeIndex = ContentEvent.EventTypeIndex;
		}

		// Fill in basics.
		const uint32 InclusiveSize = static_cast<uint32>(ContentEvent.EndPos - ContentEvent.StartPos);
		++StatsEntry->InstanceCount;
		StatsEntry->TotalInclusive += InclusiveSize;
		StatsEntry->MaxInclusive = FMath::Max(InclusiveSize, StatsEntry->MaxInclusive);

		// Pops events from the stack. Keeps only the parent hierarchy of the current event.
		while (Helper.StackSize > ContentEvent.Level)
		{
			--Helper.StackSize;
			FStackEntry& StackEntry = Helper.Stack[static_cast<uint32>(Helper.StackSize)];

			// Finalize exclusive for each poped event (all its children were already processed).
			FNetProfilerAggregatedStats& Stats = Helper.AggregatedStats.FindChecked(StackEntry.EventTypeIndex);
			const uint32 EntrySize = StackEntry.EndPos - StackEntry.StartPos;
			const uint32 ExclusiveSize = EntrySize > StackEntry.ExclusiveAccumulator ? EntrySize - StackEntry.ExclusiveAccumulator : 0U;
			Stats.TotalExclusive += ExclusiveSize;
			Stats.MaxExclusive = FMath::Max(Stats.MaxExclusive, ExclusiveSize);
		}

		// Pushes the new event on the stack.
		ensure(ContentEvent.Level == Helper.StackSize);
		Helper.StackSize = ContentEvent.Level + 1; // push
		FStackEntry& CurrentEventLevelStackEntry = Helper.Stack[ContentEvent.Level];

		// We track what we have visited to be able to update exclusive bits for our parent.
		// We accumulate during the first pass and finalize the values during the second.
		CurrentEventLevelStackEntry.EventTypeIndex = ContentEvent.EventTypeIndex;
		CurrentEventLevelStackEntry.StartPos = ContentEvent.StartPos;
		CurrentEventLevelStackEntry.EndPos = ContentEvent.EndPos;
		CurrentEventLevelStackEntry.ExclusiveAccumulator = 0U;

		if (ContentEvent.Level > 0U)
		{
			// Update parent event with the contribution from current event.
			FStackEntry& ParentStackEntry = Helper.Stack[static_cast<uint32>(ContentEvent.Level) - 1];
			ParentStackEntry.ExclusiveAccumulator += InclusiveSize;
		}
	};

	// Iterate over content events
	if (PacketIndexIntervalStart == PacketIndexIntervalEnd)
	{
		EnumeratePacketContentEventsByPosition(ConnectionIndex, Mode, PacketIndexIntervalStart, StartPosition, EndPosition, GetStatsFunction);

		// Pops the remaining events from the stack.
		while (Helper.StackSize > 0)
		{
			--Helper.StackSize;
			FStackEntry& StackEntry = Helper.Stack[static_cast<uint32>(Helper.StackSize)];

			// Finalize exclusive for each poped event (all its children were already processed).
			FNetProfilerAggregatedStats& Stats = Helper.AggregatedStats.FindChecked(StackEntry.EventTypeIndex);
			const uint32 EntrySize = StackEntry.EndPos - StackEntry.StartPos;
			const uint32 ExclusiveSize = EntrySize > StackEntry.ExclusiveAccumulator ? EntrySize - StackEntry.ExclusiveAccumulator : 0U;
			Stats.TotalExclusive += ExclusiveSize;
			Stats.MaxExclusive = FMath::Max(Stats.MaxExclusive, ExclusiveSize);
		}
	}
	else
	{
		// Iterate over packets
		for (uint32 PacketIt = PacketIndexIntervalStart, PacketEndIt = FMath::Min(PacketIndexIntervalEnd, PacketCount - 1u); PacketIt <= PacketEndIt; ++PacketIt)
		{
			const auto& ContentEvents = Connections[ConnectionIndex].Data[Mode]->ContentEvents;
			const uint32 EventCount = static_cast<uint32>(ContentEvents.Num());

			const FNetProfilerPacket& Packet = Packets[PacketIt];
			if (Packet.EventCount > 0U)
			{
				ensure(Helper.StackSize == 0); // stack should be empty (before each packet)

				const uint32 StartEventIndex = Packet.StartEventIndex;
				for (uint32 It = 0U; It < Packet.EventCount; ++It)
				{
					GetStatsFunction(ContentEvents[StartEventIndex + It]);
				}

				// Pops the remaining events from the stack, for each packet.
				while (Helper.StackSize > 0)
				{
					--Helper.StackSize;
					FStackEntry& StackEntry = Helper.Stack[static_cast<uint32>(Helper.StackSize)];

					// Finalize exclusive for each poped event (all its children were already processed).
					FNetProfilerAggregatedStats& Stats = Helper.AggregatedStats.FindChecked(StackEntry.EventTypeIndex);
					const uint32 EntrySize = StackEntry.EndPos - StackEntry.StartPos;
					const uint32 ExclusiveSize = EntrySize > StackEntry.ExclusiveAccumulator ? EntrySize - StackEntry.ExclusiveAccumulator : 0U;
					Stats.TotalExclusive += ExclusiveSize;
					Stats.MaxExclusive = FMath::Max(Stats.MaxExclusive, ExclusiveSize);
				}
			}
		}
	}

	// Calculate averages and populate table
	TTable<FNetProfilerAggregatedStats>* Table = new TTable<FNetProfilerAggregatedStats>(AggregatedStatsTableLayout);
	for (const auto& KV : Helper.AggregatedStats)
	{
		FNetProfilerAggregatedStats& Row = Table->AddRow();
		Row = KV.Value;

		// Finalize StatsEntry
		Row.AverageInclusive = static_cast<uint32>(KV.Value.TotalInclusive / KV.Value.InstanceCount);
	}
	return Table;
}

ITable<FNetProfilerAggregatedStatsCounterStats>* FNetProfilerProvider::CreateStatsCountersAggregation(uint32 ConnectionIndex, ENetProfilerConnectionMode Mode, uint32 PacketIndexIntervalStart, uint32 PacketIndexIntervalEnd) const
{
	Session.ReadAccessCheck();

	if (!ensure(ConnectionIndex < Connections.Num()))
	{
		return nullptr;
	}

	// [PacketIndexIntervalStart, PacketIndexIntervalEnd] is an inclusive interval.
	if (!ensure(PacketIndexIntervalStart <= PacketIndexIntervalEnd))
	{
		return nullptr;
	}

	if (!ensure(Connections[ConnectionIndex].Data[Mode]->Packets.Num() > 0))
	{
		return nullptr;
	}

	const FNetProfilerPacketRange PacketRange = { ConnectionIndex, PacketIndexIntervalStart, PacketIndexIntervalEnd };
	return CreateStatsCountersAggregation(MakeArrayView(&PacketRange, 1), Mode);
}

ITable<FNetProfilerAggregatedStatsCounterStats>* FNetProfilerProvider::CreateStatsCountersAggregation(TConstArrayView<FNetProfilerPacketRange> PacketRanges, ENetProfilerConnectionMode Mode) const
{
	Session.ReadAccessCheck();

	TMap<uint32, FNetProfilerAggregatedStatsCounterStats> AggregatedStatsMap;
	AggregatedStatsMap.Reserve(StatsCounterTypes.Num());

	auto AccumulateStatsFunction = [&AggregatedStatsMap, this](const FNetProfilerStats& StatsCounter)
	{
		FNetProfilerAggregatedStatsCounterStats* StatsEntry = AggregatedStatsMap.Find(StatsCounter.StatsCounterTypeIndex);
		if (!StatsEntry)
		{
			StatsEntry = &AggregatedStatsMap.Add(StatsCounter.StatsCounterTypeIndex);
			StatsEntry->StatsCounterTypeIndex = StatsCounter.StatsCounterTypeIndex;
		}
		const uint32 StatsValue = StatsCounter.StatsValue;
		StatsEntry->Sum += StatsValue;
		StatsEntry->Max = FMath::Max(StatsValue, StatsEntry->Max);
		++StatsEntry->Count;
	};

	// Frame stats are added once per packet in the frame. With multiple connections, each (game instance, frame)
	// uses the largest packet count of any one connection, so a single connection keeps its totals and the
	// result does not depend on the order of the ranges.
	TMap<TPair<uint32, uint32>, uint32> FramePacketCounts;
	TMap<uint32, uint32> ConnectionFramePacketCounts;
	for (const FNetProfilerPacketRange& PacketRange : PacketRanges)
	{
		if (PacketRange.ConnectionIndex >= static_cast<uint32>(Connections.Num()) || PacketRange.PacketStartIndex > PacketRange.PacketEndIndex)
		{
			continue;
		}

		const FNetProfilerConnectionInternal& Connection = Connections[PacketRange.ConnectionIndex];
		const FNetProfilerConnectionData* ConnectionData = Connection.Data[Mode];
		if (!ConnectionData || ConnectionData->Packets.Num() == 0)
		{
			continue;
		}

		const uint32 GameInstanceIndex = Connection.Connection.GameInstanceIndex;
		const auto& Packets = ConnectionData->Packets;
		const uint32 PacketCount = static_cast<uint32>(Packets.Num());
		const auto& PacketStatsCounters = ConnectionData->PacketStats;

		// Iterate over packets
		ConnectionFramePacketCounts.Reset();
		uint32 RunFrameIndex = 0;
		uint32 RunPacketCount = 0;
		for (uint32 PacketIt = PacketRange.PacketStartIndex, PacketEndIt = FMath::Min(PacketRange.PacketEndIndex, PacketCount - 1u); PacketIt <= PacketEndIt; ++PacketIt)
		{
			const FNetProfilerPacket& Packet = Packets[PacketIt];

			// Iterate over all StatsCounters stored for the Packet
			for (uint32 StatsCounterIt = 0; StatsCounterIt < Packet.StatsCount; ++StatsCounterIt)
			{
				AccumulateStatsFunction(PacketStatsCounters[Packet.StartStatsIndex + StatsCounterIt]);
			}

			if (RunPacketCount > 0 && Packet.NetProfilerFrameIndex != RunFrameIndex)
			{
				ConnectionFramePacketCounts.FindOrAdd(RunFrameIndex) += RunPacketCount;
				RunPacketCount = 0;
			}
			RunFrameIndex = Packet.NetProfilerFrameIndex;
			++RunPacketCount;
		}
		if (RunPacketCount > 0)
		{
			ConnectionFramePacketCounts.FindOrAdd(RunFrameIndex) += RunPacketCount;
		}

		for (const TPair<uint32, uint32>& ConnectionFrame : ConnectionFramePacketCounts)
		{
			uint32& FramePacketCount = FramePacketCounts.FindOrAdd({ GameInstanceIndex, ConnectionFrame.Key });
			FramePacketCount = FMath::Max(FramePacketCount, ConnectionFrame.Value);
		}
	}

	// Include frame stats as well
	for (const TPair<TPair<uint32, uint32>, uint32>& FramePacketCount : FramePacketCounts)
	{
		const FNetProfilerGameInstanceInternal& GameInstance = GameInstances[FramePacketCount.Key.Key];
		const uint32 NetProfilerFrameIndex = FramePacketCount.Key.Value;
		if (NetProfilerFrameIndex < GameInstance.Frames->Num())
		{
			const FNetProfilerFrame& Frame = (*GameInstance.Frames)[NetProfilerFrameIndex];
			for (uint32 PacketIt = 0; PacketIt < FramePacketCount.Value; ++PacketIt)
			{
				for (uint32 StatsCounterIt = 0; StatsCounterIt < Frame.StatsCount; ++StatsCounterIt)
				{
					AccumulateStatsFunction((*GameInstance.FrameStats)[Frame.StartStatsIndex + StatsCounterIt]);
				}
			}
		}
	}

	// Calculate averages and populate table
	TTable<FNetProfilerAggregatedStatsCounterStats>* Table = new TTable<FNetProfilerAggregatedStatsCounterStats>(AggregatedStatsCounterStatsTableLayout);
	for (const auto& KV : AggregatedStatsMap)
	{
		FNetProfilerAggregatedStatsCounterStats& Row = Table->AddRow();
		Row = KV.Value;

		// Finalize StatsEntry
		Row.Average = static_cast<uint32>(KV.Value.Sum / KV.Value.Count);
	}
	return Table;
}

void FNetProfilerProvider::AddTypeStatsSample(uint32 GameInstanceIndex, const FNetProfilerTypeStatsSample& Sample)
{
	Session.WriteAccessCheck();

	if (FNetProfilerGameInstanceInternal* GameInstance = EditGameInstance(GameInstanceIndex))
	{
		if (GameInstance->TypeStatsSamples)
		{
			GameInstance->TypeStatsSamples->EmplaceBack(Sample);
		}
	}
}

ITable<FNetProfilerAggregatedTypeStats>* FNetProfilerProvider::CreateTypeStatsAggregation(uint32 ConnectionIndex, ENetProfilerConnectionMode Mode, uint32 PacketIndexIntervalStart, uint32 PacketIndexIntervalEnd) const
{
	const FNetProfilerPacketRange PacketRange = { ConnectionIndex, PacketIndexIntervalStart, PacketIndexIntervalEnd };
	return CreateTypeStatsAggregation(MakeArrayView(&PacketRange, 1), Mode);
}

ITable<FNetProfilerAggregatedTypeStats>* FNetProfilerProvider::CreateTypeStatsAggregation(TConstArrayView<FNetProfilerPacketRange> PacketRanges, ENetProfilerConnectionMode Mode) const
{
	Session.ReadAccessCheck();

	const TMap<uint32, TArray<TPair<uint64, uint64>>> FrameRanges = GetEngineFrameRanges(PacketRanges, Mode);
	if (FrameRanges.IsEmpty())
	{
		return nullptr;
	}

	TMap<FNetProfilerNameIndexType, FNetProfilerAggregatedTypeStats> AggregatedMap;
	for (const TPair<uint32, TArray<TPair<uint64, uint64>>>& GameRanges : FrameRanges)
	{
		const FNetProfilerGameInstanceInternal& GameInstance = GameInstances[GameRanges.Key];
		if (GameInstance.TypeStatsSamples == nullptr)
		{
			continue;
		}

		// Samples are recorded in engine frame order, so each frame range is a contiguous slice.
		const auto& Samples = *GameInstance.TypeStatsSamples;
		for (const TPair<uint64, uint64>& Range : GameRanges.Value)
		{
			for (uint64 SampleIt = PagedArrayAlgo::LowerBoundBy(Samples, Range.Key, &FNetProfilerTypeStatsSample::EngineFrameNumber); SampleIt < Samples.Num() && Samples[SampleIt].EngineFrameNumber <= Range.Value; ++SampleIt)
			{
				const FNetProfilerTypeStatsSample& Sample = Samples[SampleIt];
				FNetProfilerAggregatedTypeStats& Row = AggregatedMap.FindOrAdd(Sample.TypeNameIndex);
				Row.TypeNameIndex = Sample.TypeNameIndex;
				Row.PollCount += Sample.PollCount;
				Row.PollWasteCount += Sample.PollWasteCount;
				Row.WriteCount += Sample.WriteCount;
				Row.WriteWasteCount += Sample.WriteWasteCount;
				Row.WriteBits += Sample.WriteBits;
				Row.WriteWasteBits += Sample.WriteWasteBits;
			}
		}
	}

	TTable<FNetProfilerAggregatedTypeStats>* Table = new TTable<FNetProfilerAggregatedTypeStats>(AggregatedTypeStatsTableLayout);
	for (const auto& KV : AggregatedMap)
	{
		Table->AddRow() = KV.Value;
	}
	return Table;
}

ITable<FNetProfilerAggregatedTypeStats>* FNetProfilerProvider::CreateGameInstanceTypeStatsAggregation(uint32 GameInstanceIndex) const
{
	Session.ReadAccessCheck();

	if (!ensure(GameInstanceIndex < (uint32)GameInstances.Num()))
	{
		return nullptr;
	}

	const FNetProfilerGameInstanceInternal& GameInstance = GameInstances[GameInstanceIndex];
	if (GameInstance.TypeStatsSamples == nullptr)
	{
		return nullptr;
	}

	TMap<FNetProfilerNameIndexType, FNetProfilerAggregatedTypeStats> AggregatedMap;
	const auto& Samples = *GameInstance.TypeStatsSamples;
	for (uint64 SampleIt = 0; SampleIt < Samples.Num(); ++SampleIt)
	{
		const FNetProfilerTypeStatsSample& Sample = Samples[SampleIt];
		FNetProfilerAggregatedTypeStats& Row = AggregatedMap.FindOrAdd(Sample.TypeNameIndex);
		Row.TypeNameIndex = Sample.TypeNameIndex;
		Row.PollCount += Sample.PollCount;
		Row.PollWasteCount += Sample.PollWasteCount;
		Row.WriteCount += Sample.WriteCount;
		Row.WriteWasteCount += Sample.WriteWasteCount;
		Row.WriteBits += Sample.WriteBits;
		Row.WriteWasteBits += Sample.WriteWasteBits;
	}

	TTable<FNetProfilerAggregatedTypeStats>* Table = new TTable<FNetProfilerAggregatedTypeStats>(AggregatedTypeStatsTableLayout);
	for (const auto& KV : AggregatedMap)
	{
		Table->AddRow() = KV.Value;
	}
	return Table;
}

void FNetProfilerProvider::AddPropertyStatsSample(uint32 GameInstanceIndex, const FNetProfilerPropertyStatsSample& Sample)
{
	Session.WriteAccessCheck();
	if (FNetProfilerGameInstanceInternal* GameInstance = EditGameInstance(GameInstanceIndex))
	{
		TArray<FNetProfilerPropertyStatsFrame>& Frames = GameInstance->PropertyStatsFramesByType.FindOrAdd(Sample.TypeNameIndex);
		TPagedArray<FNetProfilerPropertyStatsEntry>& Entries = *GameInstance->PropertyStatsEntries;
		// A frame record covers contiguous entries, so samples of another type in between start a new record.
		if (Frames.IsEmpty() || Frames.Last().EngineFrameNumber != Sample.EngineFrameNumber || Frames.Last().FirstEntryIndex + Frames.Last().EntryCount != Entries.Num())
		{
			FNetProfilerPropertyStatsFrame& Frame = Frames.AddDefaulted_GetRef();
			Frame.EngineFrameNumber = Sample.EngineFrameNumber;
			Frame.FirstEntryIndex = Entries.Num();
		}
		++Frames.Last().EntryCount;

		FNetProfilerPropertyStatsEntry& Entry = Entries.EmplaceBack();
		Entry.StateNameIndex = Sample.StateNameIndex;
		Entry.PropertyNameIndex = Sample.PropertyNameIndex;
		Entry.PollCount = static_cast<uint32>(FMath::Min<uint64>(Sample.PollCount, MAX_uint32));
	}
}

TMap<uint32, TArray<TPair<uint64, uint64>>> FNetProfilerProvider::GetEngineFrameRanges(TConstArrayView<FNetProfilerPacketRange> PacketRanges, ENetProfilerConnectionMode Mode) const
{
	TMap<uint32, TArray<TPair<uint64, uint64>>> FrameRanges;
	for (const FNetProfilerPacketRange& Range : PacketRanges)
	{
		if (Range.ConnectionIndex >= Connections.Num() || Range.PacketStartIndex > Range.PacketEndIndex)
		{
			continue;
		}
		const FNetProfilerConnectionInternal& Connection = Connections[Range.ConnectionIndex];
		const FNetProfilerConnectionData* Data = Connection.Data[Mode];
		const uint32 GameIndex = Connection.Connection.GameInstanceIndex;
		if (!Data || !GameInstances.IsValidIndex(GameIndex) || !GameInstances[GameIndex].Frames || Range.PacketStartIndex >= Data->Packets.Num())
		{
			continue;
		}
		const FNetProfilerGameInstanceInternal& Game = GameInstances[GameIndex];
		uint64 FirstFrame = MAX_uint64;
		uint64 LastFrame = 0;
		const uint64 EndPacket = FMath::Min<uint64>(Range.PacketEndIndex, Data->Packets.Num() - 1);
		for (uint64 PacketIndex = Range.PacketStartIndex; PacketIndex <= EndPacket; ++PacketIndex)
		{
			const uint32 FrameIndex = Data->Packets[PacketIndex].NetProfilerFrameIndex;
			if (FrameIndex < Game.Frames->Num())
			{
				const uint64 Frame = (*Game.Frames)[FrameIndex].EngineFrameNumber;
				FirstFrame = FMath::Min(FirstFrame, Frame);
				LastFrame = FMath::Max(LastFrame, Frame);
			}
		}
		if (FirstFrame <= LastFrame)
		{
			FrameRanges.FindOrAdd(GameIndex).Emplace(FirstFrame, LastFrame);
		}
	}

	// Merge overlapping ranges, so a frame selected through several connections is counted once.
	for (TPair<uint32, TArray<TPair<uint64, uint64>>>& GameRanges : FrameRanges)
	{
		TArray<TPair<uint64, uint64>>& Ranges = GameRanges.Value;
		Ranges.Sort([](const TPair<uint64, uint64>& A, const TPair<uint64, uint64>& B) { return A.Key < B.Key; });
		int32 MergedCount = 0;
		for (const TPair<uint64, uint64>& Range : Ranges)
		{
			if (MergedCount > 0 && Range.Key <= Ranges[MergedCount - 1].Value)
			{
				Ranges[MergedCount - 1].Value = FMath::Max(Ranges[MergedCount - 1].Value, Range.Value);
			}
			else
			{
				Ranges[MergedCount++] = Range;
			}
		}
		Ranges.SetNum(MergedCount);
	}

	return FrameRanges;
}

ITable<FNetProfilerAggregatedPropertyStats>* FNetProfilerProvider::CreatePropertyStatsAggregation(TConstArrayView<FNetProfilerPacketRange> PacketRanges, ENetProfilerConnectionMode Mode, FNetProfilerNameIndexType TypeNameIndex) const
{
	Session.ReadAccessCheck();
	const TMap<uint32, TArray<TPair<uint64, uint64>>> FrameRanges = GetEngineFrameRanges(PacketRanges, Mode);

	TMap<TPair<FNetProfilerNameIndexType, FNetProfilerNameIndexType>, FNetProfilerAggregatedPropertyStats> Totals;
	for (const TPair<uint32, TArray<TPair<uint64, uint64>>>& GameRange : FrameRanges)
	{
		// Frames are recorded in engine frame order, so each frame range is a contiguous slice.
		const FNetProfilerGameInstanceInternal& GameInstance = GameInstances[GameRange.Key];
		const TArray<FNetProfilerPropertyStatsFrame>* Frames = GameInstance.PropertyStatsFramesByType.Find(TypeNameIndex);
		if (Frames == nullptr)
		{
			continue;
		}
		const TPagedArray<FNetProfilerPropertyStatsEntry>& Entries = *GameInstance.PropertyStatsEntries;
		for (const TPair<uint64, uint64>& Range : GameRange.Value)
		{
			for (int32 FrameIt = Algo::LowerBoundBy(*Frames, Range.Key, &FNetProfilerPropertyStatsFrame::EngineFrameNumber); FrameIt < Frames->Num() && (*Frames)[FrameIt].EngineFrameNumber <= Range.Value; ++FrameIt)
			{
				const FNetProfilerPropertyStatsFrame& Frame = (*Frames)[FrameIt];
				for (uint64 EntryIt = Frame.FirstEntryIndex; EntryIt < Frame.FirstEntryIndex + Frame.EntryCount; ++EntryIt)
				{
					const FNetProfilerPropertyStatsEntry& Entry = Entries[EntryIt];
					FNetProfilerAggregatedPropertyStats& Total = Totals.FindOrAdd({ Entry.StateNameIndex, Entry.PropertyNameIndex });
					Total.StateNameIndex = Entry.StateNameIndex;
					Total.PropertyNameIndex = Entry.PropertyNameIndex;
					Total.PollCount += Entry.PollCount;
				}
			}
		}
	}
	TTable<FNetProfilerAggregatedPropertyStats>* Table = new TTable<FNetProfilerAggregatedPropertyStats>(AggregatedPropertyStatsTableLayout);
	for (const auto& KV : Totals)
	{
		Table->AddRow() = KV.Value;
	}
	return Table;
}

FName GetNetProfilerProviderName()
{
	static const FName Name("NetProfilerProvider");
	return Name;
}

const INetProfilerProvider* ReadNetProfilerProvider(const IAnalysisSession& Session)
{
	return Session.ReadProvider<INetProfilerProvider>(GetNetProfilerProviderName());
}

} // namespace TraceServices
