// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NetTraceAnalyzer.h"

#include "AnalysisServicePrivate.h"
#include "Common/Utils.h"
#include "TraceServices/Model/Frames.h"
#include "HAL/LowLevelMemTracker.h"
#include "Logging/LogMacros.h"
#include "TraceServices/Model/Threads.h"


DEFINE_LOG_CATEGORY_STATIC(LogNetTrace, Log, All);

namespace TraceServices
{

enum ENetTraceAnalyzerVersion
{
	ENetTraceAnalyzerVersion_Initial = 1,
	ENetTraceAnalyzerVersion_BunchChannelIndex = 2,
	ENetTraceAnalyzerVersion_BunchChannelInfo = 3,
	ENetTraceAnalyzerVersion_FixedBunchSizeEncoding = 4,
	ENetTraceAnalyzerVersion_DebugNameIndexIs32Bits = 5,
	ENetTraceAnalyzerVersion_PacketContentCommit = 6,
};

// Positions are stored in the 24 bit StartPos/EndPos fields of FNetProfilerContentEvent
static constexpr uint64 MaxContentEventBitPos = (1ULL << 24) - 1ULL;

// Walks back over the scratch events counting only the records the runtime also counted, an injected stream expands to many
static int32 FindFirstBunchEventIndex(const TArray<FNetProfilerContentEvent>& Events, uint32 RuntimeEventCount)
{
	int32 EventIndex = Events.Num();
	uint32 RemainingCount = RuntimeEventCount;

	while (RemainingCount > 0U && EventIndex > 0)
	{
		--EventIndex;
		if (Events[EventIndex].CommitInjectDepth == 0U)
		{
			--RemainingCount;
		}
	}

	if (RemainingCount > 0U)
	{
		UE_LOGF(LogNetTrace, Warning, "BunchHeaderEvent reported %u events but only %u were decoded", RuntimeEventCount, RuntimeEventCount - RemainingCount);
	}

	return EventIndex;
}


FNetTraceAnalyzer::FNetTraceAnalyzer(IAnalysisSession& InSession, FNetProfilerProvider& InNetProfilerProvider)
	: Session(InSession)
	, NetProfilerProvider(InNetProfilerProvider)
	, FrameProvider(ReadFrameProvider(InSession))
	, NetTraceVersion(0)
	, NetTraceReporterVersion(0)
{
}

void FNetTraceAnalyzer::OnAnalysisBegin(const FOnAnalysisContext& Context)
{
	auto& Builder = Context.InterfaceBuilder;

	Builder.RouteEvent(RouteId_InitEvent, "NetTrace", "InitEvent");
	Builder.RouteEvent(RouteId_InstanceDestroyedEvent, "NetTrace", "InstanceDestroyedEvent");
	Builder.RouteEvent(RouteId_NameEvent, "NetTrace", "NameEvent");
	Builder.RouteEvent(RouteId_PacketContentEvent, "NetTrace", "PacketContentEvent");
	Builder.RouteEvent(RouteId_PacketEvent, "NetTrace", "PacketEvent");
	Builder.RouteEvent(RouteId_PacketDroppedEvent, "NetTrace", "PacketDroppedEvent");
	Builder.RouteEvent(RouteId_ConnectionCreatedEvent, "NetTrace", "ConnectionCreatedEvent");
	Builder.RouteEvent(RouteId_ConnectionUpdatedEvent, "NetTrace", "ConnectionUpdatedEvent");
	// Add some default event types that we use for generic type events to make it easier to extend
	// ConnectionAdded/Removed connections state /name etc?
	Builder.RouteEvent(RouteId_ConnectionClosedEvent, "NetTrace", "ConnectionClosedEvent");
	Builder.RouteEvent(RouteId_PacketStatsCounterEvent, "NetTrace", "PacketStatsCounterEvent");
	Builder.RouteEvent(RouteId_FrameStatsCounterEvent, "NetTrace", "FrameStatsCounterEvent");
	Builder.RouteEvent(RouteId_ObjectCreatedEvent, "NetTrace", "ObjectCreatedEvent");
	Builder.RouteEvent(RouteId_ObjectExistsEvent, "NetTrace", "ObjectExistsEvent");
	Builder.RouteEvent(RouteId_ObjectDestroyedEvent, "NetTrace", "ObjectDestroyedEvent");
	Builder.RouteEvent(RouteId_ConnectionStateUpdatedEvent, "NetTrace", "ConnectionStateUpdatedEvent");
	Builder.RouteEvent(RouteId_InstanceUpdatedEvent, "NetTrace", "InstanceUpdatedEvent");
	Builder.RouteEvent(RouteId_NetTypeStatsEvent, "NetTrace", "NetTypeStatsEvent");
	Builder.RouteEvent(RouteId_NetPropertyStatsEvent, "NetTrace", "NetPropertyStatsEvent");
	Builder.RouteEvent(RouteId_PacketContentCommitEvent, "NetTrace", "PacketContentCommitEvent");

	// Default names
	{
		FAnalysisSessionEditScope _(Session);
		BunchHeaderNameIndex = NetProfilerProvider.AddNetProfilerName(TEXT("BunchHeader"));
		PendingNameIndex = NetProfilerProvider.AddNetProfilerName(TEXT("Pending"));
		MissingCommitDataNameIndex = NetProfilerProvider.AddNetProfilerName(TEXT("MissingCommittedData"));
	}
}

void FNetTraceAnalyzer::OnAnalysisEnd()
{
}

uint32 FNetTraceAnalyzer::GetTracedEventTypeIndex(FNetProfilerNameIndexType NameIndex, uint8 Level)
{
	const uint64 TracedEventTypeKey = (((uint64)NameIndex) << 8U) | (uint64)Level;

	if (const uint32* NetProfilerEventTypeIndex = TraceEventTypeToNetProfilerEventTypeIndexMap.Find(TracedEventTypeKey))
	{
		return *NetProfilerEventTypeIndex;
	}
	else
	{
		// Add new EventType
		uint32 NewEventTypeIndex = NetProfilerProvider.AddNetProfilerEventType(NameIndex, Level);
		TraceEventTypeToNetProfilerEventTypeIndexMap.Add(TracedEventTypeKey, NewEventTypeIndex);

		return NewEventTypeIndex;
	}
}

bool FNetTraceAnalyzer::OnEvent(uint16 RouteId, EStyle Style, const FOnEventContext& Context)
{
	LLM_SCOPE_BYNAME(TEXT("Insights/FNetTraceAnalyzer"));

	FAnalysisSessionEditScope _(Session);

	// sometimes when a trace starts, the cache buffer contains some events which get written before the init event can be written,
	// so we need to discard those. NameEvents are part of the ImportantEvents, so are also expected to arrive before InitEvent
	if ((NetTraceVersion == 0) && (RouteId != RouteId_InitEvent) && (RouteId != RouteId_NameEvent))
	{
		return true;
	}

	const auto& EventData = Context.EventData;
	switch (RouteId)
	{
		case RouteId_InitEvent:
		{
			const uint64 TimestampCycles = EventData.GetValue<uint64>("Timestamp");
			StartTimeStamp = Context.EventTime.AsSeconds(TimestampCycles);
			LastTimeStamp = StartTimeStamp;

			// we always trace the version so that we make sure that we are backwards compatible with older trace stream
			NetTraceVersion = EventData.GetValue<uint32>("NetTraceVersion");
			NetTraceReporterVersion = EventData.GetValue<uint32>("NetTraceReporterVersion");

			NetProfilerProvider.SetNetTraceVersion(NetTraceVersion);
		}
		break;

		case RouteId_InstanceDestroyedEvent:
		{
			const uint8 GameInstanceId = EventData.GetValue<uint8>("GameInstanceId");
			DestroyActiveGameInstanceState(GameInstanceId);
		}
		break;

		case RouteId_NameEvent:
		{
			FNetProfilerNameIndexType TraceNameId = EventData.GetValue<FNetProfilerNameIndexType>("NameId");
			if (TracedNameIdToNetProfilerNameIdMap.Contains(TraceNameId))
			{
				// need to update the name
				check(false);
			}
			else
			{
				FString Name = FTraceAnalyzerUtils::LegacyAttachmentString<UTF8CHAR>("Name", Context);
				TracedNameIdToNetProfilerNameIdMap.Add(TraceNameId, NetProfilerProvider.AddNetProfilerName(*Name));
			}
		}
		break;

		case RouteId_PacketContentEvent:
		{
			HandlePacketContentEvent(Context, EventData);
		}
		break;

		case RouteId_PacketEvent:
		{
			HandlePacketEvent(Context, EventData);
		}
		break;

		case RouteId_PacketDroppedEvent:
		{
			HandlePacketDroppedEvent(Context, EventData);
		}
		break;

		case RouteId_ConnectionCreatedEvent:
		{
			HandleConnectionCreatedEvent(Context, EventData);
		}
		break;

		case RouteId_PacketStatsCounterEvent:
		{
			HandlePacketStatsCounterEvent(Context, EventData);
		}
		break;

		case RouteId_FrameStatsCounterEvent:
		{
			HandleFrameStatsCounterEvent(Context, EventData);
		}
		break;

		case RouteId_ConnectionStateUpdatedEvent:
		{
			HandleConnectionStateUpdatedEvent(Context, EventData);
		}
		break;

		case RouteId_ConnectionUpdatedEvent:
		{
			HandleConnectionUpdatedEvent(Context, EventData);
		}
		break;

		case RouteId_ConnectionClosedEvent:
		{
			HandleConnectionClosedEvent(Context, EventData);
		}
		break;

		case RouteId_ObjectCreatedEvent:
		{
			HandleObjectCreatedEvent(Context, EventData);
		}
		break;

		case RouteId_ObjectExistsEvent:
		{
			HandleObjectExistsEvent(Context, EventData);
		}
		break;

		case RouteId_ObjectDestroyedEvent:
		{
			HandleObjectDestroyedEvent(Context, EventData);
		}
		break;

		case RouteId_InstanceUpdatedEvent:
		{
			HandleGameInstanceUpdatedEvent(Context, EventData);
		}
		break;

		case RouteId_NetPropertyStatsEvent:
		{
			HandleNetPropertyStatsEvent(Context, EventData);
		}
		break;

		case RouteId_NetTypeStatsEvent:
		{
			HandleNetTypeStatsEvent(Context, EventData);
		}
		break;

		case RouteId_PacketContentCommitEvent:
		{
			HandlePacketContentCommitEvent(Context, EventData);
		}
		break;
	}

	return true;
}

void FNetTraceAnalyzer::HandlePacketContentEvent(const FOnEventContext& Context, const FEventData& EventData)
{
	const uint16 ConnectionId = EventData.GetValue<uint16>("ConnectionId");
	const uint8 GameInstanceId = EventData.GetValue<uint8>("GameInstanceId");
	const uint8 PacketType =  EventData.GetValue<uint8>("PacketType");

	//UE_LOGF(LogNetTrace, Display, "FNetTraceAnalyzer::HandlePacketContentEvent: GameInstanceId: %u, ConnectionId: %u, %ls", (uint32)GameInstanceId, (uint32)ConnectionId, PacketType ? TEXT("Incoming") : TEXT("Outgoing"));

	TSharedRef<FNetTraceGameInstanceState> GameInstanceState = GetOrCreateActiveGameInstanceState(GameInstanceId);
	FNetTraceConnectionState* ConnectionState = GetActiveConnectionState(GameInstanceId, ConnectionId);
	if (!ConnectionState)
	{
		return;
	}

	const ENetProfilerConnectionMode ConnectionMode = ENetProfilerConnectionMode(PacketType);

	TArray<FNetProfilerContentEvent>& Events = (ConnectionState->BunchEvents)[ConnectionMode];
	TArray<FBunchInfo>& BunchInfos = (ConnectionState->BunchInfos)[ConnectionMode];

	// Decode batched events
	TArrayView<const uint8> DataView = FTraceAnalyzerUtils::LegacyAttachmentArray("Data", Context);
	uint64 BufferSize = DataView.Num();
	const uint8* BufferPtr = DataView.GetData();
	const uint8* BufferEnd = BufferPtr + BufferSize;
	uint64 LastOffset = 0;

	uint64 CurrentBunchOffset = 0U;

	while (BufferPtr < BufferEnd)
	{
		// Decode data
		const EContentEventType DecodedEventType = EContentEventType(*BufferPtr++);
		switch (DecodedEventType)
		{
			case EContentEventType::Object:
			case EContentEventType::NameId:
			{
				const uint8 DecodedNestingLevel = *BufferPtr++;

				const uint64 DecodedNameOrObjectId = FTraceAnalyzerUtils::Decode7bit(BufferPtr);
				const uint64 DecodedEventStartPos = FTraceAnalyzerUtils::Decode7bit(BufferPtr) + LastOffset;
				LastOffset = DecodedEventStartPos;
				const uint64 DecodedEventEndPos = FTraceAnalyzerUtils::Decode7bit(BufferPtr) + DecodedEventStartPos;

				ResolveAndAddContentEvent(*GameInstanceState, Events, DecodedEventType, DecodedNameOrObjectId, DecodedEventStartPos + CurrentBunchOffset, DecodedEventEndPos + CurrentBunchOffset, DecodedNestingLevel, 0U);
			}
			break;

			case EContentEventType::CommitReference:
			{
				const uint8 DecodedNestingLevel = *BufferPtr++;

				const uint64 DecodedCommitId = FTraceAnalyzerUtils::Decode7bit(BufferPtr);
				const uint64 DecodedEventStartPos = FTraceAnalyzerUtils::Decode7bit(BufferPtr) + LastOffset;
				LastOffset = DecodedEventStartPos;
				const uint64 DecodedRefBitCount = FTraceAnalyzerUtils::Decode7bit(BufferPtr);

				// The expanded stream is anchored at the reference, the view relocates groups that overflow their parent event
				const uint64 RefStartPos = DecodedEventStartPos + CurrentBunchOffset;

				const int32 NumEventsBeforeInject = Events.Num();
				InjectReferencedEvents(*GameInstanceState, DecodedCommitId, RefStartPos, DecodedRefBitCount, DecodedNestingLevel, 0U, Events);

				UE_LOGF(LogNetTrace, Verbose, "CommitReference CommitId: %llu appended %d events at %llu", DecodedCommitId, Events.Num() - NumEventsBeforeInject, RefStartPos);
			}
			break;

			case EContentEventType::BunchEvent:
			{
				const FNetProfilerNameIndexType DecodedNameId = IntCastChecked<FNetProfilerNameIndexType>(FTraceAnalyzerUtils::Decode7bit(BufferPtr));

				uint32 DecodedBunchBits = 0U;
				if (NetTraceVersion >= ENetTraceAnalyzerVersion_FixedBunchSizeEncoding)
				{
					DecodedBunchBits = IntCastChecked<uint32>(FTraceAnalyzerUtils::Decode7bit(BufferPtr));
				}
				else
				{
					const uint64 DecodedEventStartPos = FTraceAnalyzerUtils::Decode7bit(BufferPtr);
					const uint64 DecodedEventEndPos = FTraceAnalyzerUtils::Decode7bit(BufferPtr);
					DecodedBunchBits = IntCastChecked<uint32>((uint32)DecodedEventEndPos + (uint32)DecodedEventStartPos);
				}

				const FNetProfilerNameIndexType* NetProfilerNameIndex = DecodedNameId ? TracedNameIdToNetProfilerNameIdMap.Find(DecodedNameId) : nullptr;

				FBunchInfo BunchInfo;

				BunchInfo.BunchInfo.Value = 0;
				BunchInfo.HeaderBits = 0U;
				BunchInfo.BunchBits = DecodedBunchBits;
				BunchInfo.FirstBunchEventIndex = Events.Num();
				BunchInfo.NameIndex = NetProfilerNameIndex ? *NetProfilerNameIndex : 0U;

				BunchInfos.Add(BunchInfo);

				// Must reset LastOffset after reading bunch data
				LastOffset = 0U;
			}
			break;

			case EContentEventType::BunchHeaderEvent:
			{
				const uint32 DecodedEventCount = IntCastChecked<uint32>(FTraceAnalyzerUtils::Decode7bit(BufferPtr));
				const uint32 DecodedHeaderBits = IntCastChecked<uint32>(FTraceAnalyzerUtils::Decode7bit(BufferPtr));

				FBunchInfo& BunchInfo = BunchInfos.Last();

				// The runtime count covers its own records only, injected commits expand to more scratch events
				BunchInfo.FirstBunchEventIndex = FindFirstBunchEventIndex(Events, DecodedEventCount);
				BunchInfo.EventCount = static_cast<uint32>(Events.Num() - BunchInfo.FirstBunchEventIndex);

				// A bunch with header bits set is an actual bunch
				if (DecodedHeaderBits)
				{
					if (NetTraceVersion >= ENetTraceAnalyzerVersion_BunchChannelIndex)
					{
						const uint64 DecodedBunchInfo = FTraceAnalyzerUtils::Decode7bit(BufferPtr);
						if (NetTraceVersion >= ENetTraceAnalyzerVersion_BunchChannelInfo)
						{
							BunchInfo.BunchInfo.Value = DecodedBunchInfo;
						}
						else
						{
							BunchInfo.BunchInfo.Value = uint64(0);
							BunchInfo.BunchInfo.ChannelIndex = DecodedBunchInfo;
						}

						if (BunchInfo.NameIndex)
						{
							GameInstanceState->ChannelNames.FindOrAdd(BunchInfo.BunchInfo.ChannelIndex) = BunchInfo.NameIndex;
						}
						else
						{
							const FNetProfilerNameIndexType* ExistingChannelNameIndex = GameInstanceState->ChannelNames.Find(BunchInfo.BunchInfo.ChannelIndex);
							BunchInfo.NameIndex = ExistingChannelNameIndex ? *ExistingChannelNameIndex : 0U;
						}

						BunchInfo.BunchInfo.bIsValid = 1U;
					}

					BunchInfo.HeaderBits = DecodedHeaderBits;
					CurrentBunchOffset = 0U;
				}
				else
				{
					// Merged bunch, set offset for events
					CurrentBunchOffset = BunchInfo.BunchBits;
				}
			}
			break;

			default:
			{
				// Unknown record types cannot be skipped as the size is unknown, bail out
				UE_LOGF(LogNetTrace, Warning, "PacketContentEvent GameInstanceId: %u, ConnectionId: %u, unknown event type %u", (uint32)GameInstanceId, (uint32)ConnectionId, (uint32)DecodedEventType);
				return;
			}
		};

	}

	// A record decoded past the buffer end means the event data is malformed, report instead of asserting
	if (BufferPtr != BufferEnd)
	{
		UE_LOGF(LogNetTrace, Warning, "PacketContentEvent GameInstanceId: %u, ConnectionId: %u, malformed event data (%" INT64_FMT " byte overrun)", (uint32)GameInstanceId, (uint32)ConnectionId, int64(BufferPtr - BufferEnd));
	}
}

void FNetTraceAnalyzer::HandlePacketContentCommitEvent(const FOnEventContext& Context, const FEventData& EventData)
{
	const uint64 CommitId = EventData.GetValue<uint64>("CommitId");
	const uint8 GameInstanceId = EventData.GetValue<uint8>("GameInstanceId");

	TSharedRef<FNetTraceGameInstanceState> GameInstanceState = GetOrCreateActiveGameInstanceState(GameInstanceId);

	// FindOrAdd as large commits are split over multiple parts sharing the same id
	FCommittedEvents& Committed = GameInstanceState->CommittedEvents.FindOrAdd(CommitId);

	// An earlier part failed to decode, the remaining parts cannot be trusted either
	if (Committed.bMalformed)
	{
		return;
	}

	TArrayView<const uint8> DataView = FTraceAnalyzerUtils::LegacyAttachmentArray("Data", Context);
	const uint8* BufferPtr = DataView.GetData();
	const uint8* BufferEnd = BufferPtr + DataView.Num();
	uint64 LastOffset = 0;

	while (BufferPtr < BufferEnd)
	{
		const EContentEventType DecodedEventType = EContentEventType(*BufferPtr++);
		switch (DecodedEventType)
		{
			// Object, NameId and CommitReference records share the same wire layout
			case EContentEventType::Object:
			case EContentEventType::NameId:
			case EContentEventType::CommitReference:
			{
				const uint8 DecodedNestingLevel = *BufferPtr++;

				const uint64 DecodedNameOrObjectId = FTraceAnalyzerUtils::Decode7bit(BufferPtr);
				const uint64 DecodedEventStartPos = FTraceAnalyzerUtils::Decode7bit(BufferPtr) + LastOffset;
				LastOffset = DecodedEventStartPos;
				const uint64 DecodedEventEndPos = FTraceAnalyzerUtils::Decode7bit(BufferPtr) + DecodedEventStartPos;

				// Positions from a desynced stream cannot be represented, report instead of asserting
				if (DecodedEventStartPos > MaxContentEventBitPos || DecodedEventEndPos > MaxContentEventBitPos)
				{
					UE_LOGF(LogNetTrace, Warning, "PacketContentCommitEvent CommitId: %llu, event position out of range (%llu - %llu)", CommitId, DecodedEventStartPos, DecodedEventEndPos);
					Committed.bMalformed = true;
					return;
				}

				FCommittedContentEvent& Event = Committed.Events.Emplace_GetRef();
				Event.NameOrObjectId = DecodedNameOrObjectId;
				Event.StartPos = static_cast<uint32>(DecodedEventStartPos);
				Event.EndPos = static_cast<uint32>(DecodedEventEndPos);
				Event.Level = DecodedNestingLevel;
				Event.EventType = DecodedEventType;

				Committed.BitCount = FMath::Max(Committed.BitCount, Event.EndPos);
			}
			break;

			default:
			{
				// Commit blobs cannot contain bunch records, bail out on malformed data
				UE_LOGF(LogNetTrace, Warning, "PacketContentCommitEvent CommitId: %llu contains unexpected event type %u", CommitId, (uint32)DecodedEventType);
				Committed.bMalformed = true;
				return;
			}
		}
	}

	// A record decoded past the buffer end means the event data is malformed, report instead of asserting
	if (BufferPtr != BufferEnd)
	{
		UE_LOGF(LogNetTrace, Warning, "PacketContentCommitEvent CommitId: %llu, malformed event data (%" INT64_FMT " byte overrun)", CommitId, int64(BufferPtr - BufferEnd));
		Committed.bMalformed = true;
		return;
	}

	UE_LOGF(LogNetTrace, Verbose, "PacketContentCommitEvent CommitId: %llu GameInstanceId: %u Events: %d BitCount: %u", CommitId, (uint32)GameInstanceId, Committed.Events.Num(), Committed.BitCount);
}

void FNetTraceAnalyzer::ResolveAndAddContentEvent(FNetTraceGameInstanceState& GameInstanceState, TArray<FNetProfilerContentEvent>& Events, EContentEventType EventType, uint64 NameOrObjectId, uint64 StartPos, uint64 EndPos, uint32 Level, uint32 CommitInjectDepth)
{
	FNetProfilerContentEvent& Event = Events.Emplace_GetRef();

	Event.StartPos = StartPos;
	Event.EndPos = EndPos;
	Event.Level = Level;
	Event.bIsCommitSummary = 0;
	Event.CommitInjectDepth = CommitInjectDepth;

	Event.ObjectInstanceIndex = 0;
	Event.NameIndex = 0;
	Event.BunchInfo.Value = 0;

	checkSlow(Event.EndPos > Event.StartPos);

	if (EventType == EContentEventType::Object)
	{
		// Object index, need to lookup name indirectly
		if (const FNetTraceActiveObjectState* ActiveObjectState = GameInstanceState.ActiveObjects.Find(NameOrObjectId))
		{
			Event.NameIndex = ActiveObjectState->NameIndex;
			Event.ObjectInstanceIndex = ActiveObjectState->ObjectIndex;
		}
		else if (NameOrObjectId != 0)
		{
			// Sometime we report data for objects that are still pending creation, which we will update as soon as we have more data.
			FNetProfilerObjectInstance& ObjectInstance = NetProfilerProvider.CreateObject(GameInstanceState.GameInstanceIndex);

			// Fill in the object data we currently have
			ObjectInstance.LifeTime.Begin = GetLastTimestamp();
			ObjectInstance.NameIndex = PendingNameIndex;
			ObjectInstance.NetObjectId = NameOrObjectId;
			ObjectInstance.TypeId = 0;

			// Add to active objects
			GameInstanceState.ActiveObjects.Add(NameOrObjectId, { ObjectInstance.ObjectIndex, ObjectInstance.NameIndex });

			Event.NameIndex = ObjectInstance.NameIndex;
			Event.ObjectInstanceIndex = ObjectInstance.ObjectIndex;
		}
	}
	else if (EventType == EContentEventType::NameId)
	{
		if (const FNetProfilerNameIndexType* NetProfilerNameIndex = TracedNameIdToNetProfilerNameIdMap.Find(IntCastChecked<FNetProfilerNameIndexType>(NameOrObjectId)))
		{
			Event.NameIndex = *NetProfilerNameIndex;
		}
		else
		{
			UE_LOGF(LogNetTrace, Warning, "PacketContentEvent Missing NameIndex: %llu", NameOrObjectId);
		}
	}

	// EventTypeIndex does not match NameIndex as we might see the same name on different levels
	Event.EventTypeIndex = GetTracedEventTypeIndex(Event.NameIndex, static_cast<uint8>(Event.Level));
}

void FNetTraceAnalyzer::InjectReferencedEvents(FNetTraceGameInstanceState& GameInstanceState, uint64 CommitId, uint64 RefStartPos, uint64 RefBitCount, uint32 Level, uint32 Depth, TArray<FNetProfilerContentEvent>& Events)
{
	const uint64 SummaryEndPos = RefStartPos + FMath::Max<uint64>(RefBitCount, 1U);

	const FCommittedEvents* Committed = GameInstanceState.CommittedEvents.Find(CommitId);
	if (!Committed || Committed->bMalformed || Committed->Events.IsEmpty() || Depth >= MaxCommitInjectDepth)
	{
		// Unknown commit data or malformed nesting, emit a placeholder covering the referenced extent
		FNetProfilerContentEvent& Event = Events.Emplace_GetRef();
		Event.StartPos = RefStartPos;
		Event.EndPos = SummaryEndPos;
		Event.Level = Level;
		Event.bIsCommitSummary = 0;
		Event.CommitInjectDepth = Depth;
		Event.ObjectInstanceIndex = 0;
		Event.NameIndex = MissingCommitDataNameIndex;
		Event.BunchInfo.Value = 0;
		Event.EventTypeIndex = GetTracedEventTypeIndex(Event.NameIndex, static_cast<uint8>(Event.Level));
		return;
	}

	// Summary event named after the stream root, carrying the truthful reference extent so the UI can collapse the group
	{
		const FCommittedContentEvent* RootEvent = &Committed->Events[0];

		// A commit rooted in a nested reference resolves its name through the referenced commit
		for (uint32 ChaseDepth = Depth; RootEvent && RootEvent->EventType == EContentEventType::CommitReference && ChaseDepth < MaxCommitInjectDepth; ++ChaseDepth)
		{
			const FCommittedEvents* NestedCommit = GameInstanceState.CommittedEvents.Find(RootEvent->NameOrObjectId);
			RootEvent = (NestedCommit && !NestedCommit->bMalformed && !NestedCommit->Events.IsEmpty()) ? &NestedCommit->Events[0] : nullptr;
		}

		if (RootEvent && RootEvent->EventType != EContentEventType::CommitReference)
		{
			ResolveAndAddContentEvent(GameInstanceState, Events, RootEvent->EventType, RootEvent->NameOrObjectId, RefStartPos, SummaryEndPos, Level, Depth);
		}
		else
		{
			FNetProfilerContentEvent& Event = Events.Emplace_GetRef();
			Event.StartPos = RefStartPos;
			Event.EndPos = SummaryEndPos;
			Event.Level = Level;
			Event.CommitInjectDepth = Depth;
			Event.ObjectInstanceIndex = 0;
			Event.NameIndex = MissingCommitDataNameIndex;
			Event.BunchInfo.Value = 0;
			Event.EventTypeIndex = GetTracedEventTypeIndex(Event.NameIndex, static_cast<uint8>(Event.Level));
		}
		Events.Last().bIsCommitSummary = 1;
	}

	for (const FCommittedContentEvent& CommittedEvent : Committed->Events)
	{
		if (CommittedEvent.EventType == EContentEventType::CommitReference)
		{
			// Nested commits are expanded at their recorded positions and levels
			InjectReferencedEvents(GameInstanceState, CommittedEvent.NameOrObjectId, RefStartPos + CommittedEvent.StartPos, CommittedEvent.EndPos - CommittedEvent.StartPos, Level + CommittedEvent.Level, Depth + 1U, Events);
		}
		else
		{
			ResolveAndAddContentEvent(GameInstanceState, Events, CommittedEvent.EventType, CommittedEvent.NameOrObjectId, RefStartPos + CommittedEvent.StartPos, RefStartPos + CommittedEvent.EndPos, Level + CommittedEvent.Level, Depth + 1U);
		}
	}
}

void FNetTraceAnalyzer::AddEvent(TPagedArray<FNetProfilerContentEvent>& Events, const FNetProfilerContentEvent& InEvent, uint32 Offset, uint32 LevelOffset)
{
	FNetProfilerContentEvent& Event = Events.PushBack();

	Event.EventTypeIndex = GetTracedEventTypeIndex(InEvent.NameIndex, IntCastChecked<uint8>(InEvent.Level + LevelOffset));
	Event.NameIndex = InEvent.NameIndex;
	Event.ObjectInstanceIndex = InEvent.ObjectInstanceIndex;
	Event.StartPos = InEvent.StartPos + Offset;
	Event.EndPos = InEvent.EndPos + Offset;
	Event.Level = InEvent.Level + LevelOffset;
	Event.bIsCommitSummary = InEvent.bIsCommitSummary;
	Event.CommitInjectDepth = InEvent.CommitInjectDepth;
	Event.BunchInfo = InEvent.BunchInfo;
}

void FNetTraceAnalyzer::AddEvent(TPagedArray<FNetProfilerContentEvent>& Events, uint32 StartPos, uint32 EndPos, uint32 Level, FNetProfilerNameIndexType NameIndex, FNetProfilerBunchInfo BunchInfo)
{
	FNetProfilerContentEvent& Event = Events.PushBack();

	Event.EventTypeIndex = GetTracedEventTypeIndex(NameIndex, IntCastChecked<uint8>(Level));
	Event.NameIndex = NameIndex;
	Event.ObjectInstanceIndex = 0;
	Event.StartPos = StartPos;
	Event.EndPos = EndPos;
	Event.Level = Level;
	Event.bIsCommitSummary = 0;
	Event.CommitInjectDepth = 0;
	Event.BunchInfo = BunchInfo;
}

void FNetTraceAnalyzer::FlushPacketEvents(FNetTraceConnectionState& ConnectionState, FNetProfilerConnectionData& ConnectionData, const ENetProfilerConnectionMode ConnectionMode)
{
	TPagedArray<FNetProfilerContentEvent>& Events = ConnectionData.ContentEvents;

	TArray<FNetProfilerContentEvent>& BunchEvents = ConnectionState.BunchEvents[ConnectionMode];

	int32 CurrentBunchEventIndex = 0;

	// Track bunch offsets
	uint32 NextBunchOffset = 0U;

	int32 NonBunchEventCount = ConnectionState.BunchInfos[ConnectionMode].Num() ? ConnectionState.BunchInfos[ConnectionMode][0].FirstBunchEventIndex : BunchEvents.Num();

	// Inject any events reported before the first bunch
	while (CurrentBunchEventIndex < NonBunchEventCount)
	{
		const FNetProfilerContentEvent& BunchEvent = BunchEvents[CurrentBunchEventIndex];

		AddEvent(Events, BunchEvent, 0U, 0U);

		NextBunchOffset = FMath::Max(static_cast<uint32>(BunchEvent.EndPos), NextBunchOffset);
		++CurrentBunchEventIndex;
		++ConnectionData.ContentEventChangeCount;
	}

	uint32 EventsToAdd = 0U;
	for (const FBunchInfo& Bunch : ConnectionState.BunchInfos[ConnectionMode])
	{
		uint32 BunchOffset = NextBunchOffset + Bunch.HeaderBits;
		EventsToAdd += Bunch.EventCount;

		// Report events for committed bunches
		if (Bunch.HeaderBits)
		{
			// Bunch event
			AddEvent(Events, NextBunchOffset, NextBunchOffset + Bunch.HeaderBits + Bunch.BunchBits, 0, Bunch.NameIndex, Bunch.BunchInfo);

			// Bunch header event
			AddEvent(Events, NextBunchOffset, NextBunchOffset + Bunch.HeaderBits, 1, BunchHeaderNameIndex, FNetProfilerBunchInfo::MakeBunchInfo(0));

			// Add events belonging to bunch, including the ones from merged bunches
			for (uint32 EventIt = 0; EventIt < EventsToAdd; ++EventIt)
			{
				const FNetProfilerContentEvent& BunchEvent = BunchEvents[CurrentBunchEventIndex];

				AddEvent(Events, BunchEvent, BunchOffset, 1U);
				++CurrentBunchEventIndex;
			}

			// Accumulate offset
			NextBunchOffset += Bunch.BunchBits + Bunch.HeaderBits;

			// Reset event count
			EventsToAdd = 0U;
		}

		++ConnectionData.ContentEventChangeCount;
	}

	ConnectionState.BunchEvents[ConnectionMode].Reset();
	ConnectionState.BunchInfos[ConnectionMode].Reset();
}

void FNetTraceAnalyzer::HandlePacketEvent(const FOnEventContext& Context, const FEventData& EventData)
{
	const uint64 TimestampCycles = EventData.GetValue<uint64>("Timestamp");
	const uint32 PacketBits = EventData.GetValue<uint32>("PacketBits");
	const uint32 SequenceNumber = EventData.GetValue<uint32>("SequenceNumber");
	const uint8 GameInstanceId = EventData.GetValue<uint8>("GameInstanceId");
	const uint16 ConnectionId = EventData.GetValue<uint16>("ConnectionId");
	const uint8 PacketType = EventData.GetValue<uint8>("PacketType");

	const ENetProfilerConnectionMode ConnectionMode = ENetProfilerConnectionMode(PacketType);

	// Update LastTimestamp, later on we will be able to get timestamps piggybacked from other analyzers
	LastTimeStamp = Context.EventTime.AsSeconds(TimestampCycles);

	// Get the NetProfilerFrameIndex for the current engine frame/timestamp
	const uint32 NetProfilerFrameIndex = GetCurrentNetProfilerFrameIndexAndFlushFrameStatsCountersIfNeeded(
		GameInstanceId,
		FrameProvider.GetFrameNumberForTimestamp(ETraceFrameType::TraceFrameType_Game, LastTimeStamp)
	);

	FNetTraceConnectionState* ConnectionState = GetActiveConnectionState(GameInstanceId, ConnectionId);
	if (!ConnectionState)
	{
		return;
	}

	// Add the packet
	FNetProfilerConnectionData& ConnectionData = NetProfilerProvider.EditConnectionData(ConnectionState->ConnectionIndex, ConnectionMode);

	if (ConnectionMode == ENetProfilerConnectionMode::Incoming)
	{
		if (ConnectionData.Packets.Num() > 0)
		{
			uint32 ExpectedSequenceNumber = ConnectionData.Packets.Last().SequenceNumber + 1U;
			while (ExpectedSequenceNumber < SequenceNumber)
			{
				// Inject packets to visualize missing packets
				FNetProfilerPacket& Packet = ConnectionData.Packets.PushBack();
				Packet.SequenceNumber = ExpectedSequenceNumber;

				// Fake it
				Packet.StartEventIndex = ConnectionState->CurrentPacketStartIndex[ConnectionMode];
				Packet.EventCount = 0;
				Packet.TimeStamp = GetLastTimestamp();
				Packet.NetProfilerFrameIndex = NetProfilerFrameIndex;
				Packet.DeliveryStatus = ENetProfilerDeliveryStatus::Dropped;
				Packet.ConnectionState = ConnectionState->ConnectionState;
				Packet.ContentSizeInBits = 0;
				Packet.TotalPacketSizeInBytes = (Packet.ContentSizeInBits + 7u) >> 3u;

				++ExpectedSequenceNumber;
				++ConnectionData.PacketChangeCount;
			}
		}
	}

	FNetProfilerPacket& Packet = ConnectionData.Packets.PushBack();
	++ConnectionData.PacketChangeCount;

	// Flush packet events
	FlushPacketEvents(*ConnectionState, ConnectionData, ConnectionMode);

	Packet.NetProfilerFrameIndex = NetProfilerFrameIndex;

	// Fill in packet data a packet must have at least 1 event?
	Packet.StartEventIndex = ConnectionState->CurrentPacketStartIndex[ConnectionMode];
	Packet.EventCount = static_cast<uint32>(ConnectionData.ContentEvents.Num()) - Packet.StartEventIndex;
	Packet.TimeStamp = GetLastTimestamp();
	Packet.SequenceNumber = SequenceNumber;
	Packet.DeliveryStatus = ENetProfilerDeliveryStatus::Unknown;
	Packet.ConnectionState = ConnectionState->ConnectionState;

	Packet.ContentSizeInBits = PacketBits;
	Packet.TotalPacketSizeInBytes = (Packet.ContentSizeInBits + 7u) >> 3u;
	Packet.DeliveryStatus = ENetProfilerDeliveryStatus::Delivered;

	// Flush PacketStats
	Packet.StartStatsIndex = static_cast<uint32>(ConnectionData.PacketStats.Num());
	Packet.StatsCount = ConnectionState->PacketStats.Num();
	for (const FNetProfilerStats& Stat : ConnectionState->PacketStats)
	{
		ConnectionData.PacketStats.EmplaceBack(Stat);
	}

	ConnectionState->PacketStats.Reset();
	++ConnectionData.PacketStatsChangeCount;


	// Mark the beginning of a new packet
	ConnectionState->CurrentPacketStartIndex[ConnectionMode] = static_cast<uint32>(ConnectionData.ContentEvents.Num());
	ConnectionState->CurrentPacketBitOffset[ConnectionMode] = 0U;
	ConnectionState->CurrentPacketStatsStartIndex[ConnectionMode] = static_cast<uint32>(ConnectionData.PacketStats.Num());

	//UE_LOGF(LogNetTrace, Log, "PacketEvent GameInstanceId: %u, ConnectionId: %u, %ls, Seq: %u PacketBits: %u", (uint32)GameInstanceId, (uint32)ConnectionId, ConnectionMode ? TEXT("Incoming") : TEXT("Outgoing"), SequenceNumber, Packet.ContentSizeInBits);
}

void FNetTraceAnalyzer::FlushFrameStatsCounters(FNetTraceAnalyzer::FNetTraceGameInstanceState& GameInstanceState)
{
	if (FNetProfilerGameInstanceInternal* GameInstance = NetProfilerProvider.EditGameInstance(GameInstanceState.GameInstanceIndex))
	{
		const bool bIsNewFrame = (GameInstance->Frames->Num() == 0) || (GameInstance->Frames->Last().EngineFrameNumber != GameInstanceState.CurrentEngineFrameIndex);

		if (bIsNewFrame)
		{
			FNetProfilerFrame& Frame = GameInstance->Frames->EmplaceBack();
			Frame.EngineFrameNumber = GameInstanceState.CurrentEngineFrameIndex;
			Frame.StartStatsIndex = static_cast<uint32>(GameInstance->FrameStats->Num());
			Frame.StatsCount = GameInstanceState.FrameStatsCounters.Num();
			Frame.TimeStamp = LastTimeStamp;
		}
		else
		{
			FNetProfilerFrame& Frame = GameInstance->Frames->Last();
			Frame.StatsCount += GameInstanceState.FrameStatsCounters.Num();
		}

		for (const FNetProfilerStats& Stat : GameInstanceState.FrameStatsCounters)
		{
			GameInstance->FrameStats->EmplaceBack(Stat);
		}

		GameInstanceState.FrameStatsCounters.Reset();
		GameInstanceState.CurrentNetProfilerFrameIndex = static_cast<uint32>(GameInstance->Frames->Num());

		// Mark frames dirty
		++GameInstance->FramesChangeCount;
	}
}

uint32 FNetTraceAnalyzer::GetCurrentNetProfilerFrameIndexAndFlushFrameStatsCountersIfNeeded(uint32 GameInstanceId, uint32 EngineFrameIndex)
{
	TSharedRef<FNetTraceAnalyzer::FNetTraceGameInstanceState> GameInstanceStateRef = GetOrCreateActiveGameInstanceState(GameInstanceId);
	FNetTraceAnalyzer::FNetTraceGameInstanceState& GameInstanceState = GameInstanceStateRef.Get();
	if (EngineFrameIndex > GameInstanceState.CurrentEngineFrameIndex)
	{
		FlushFrameStatsCounters(GameInstanceState);
		GameInstanceState.CurrentEngineFrameIndex = EngineFrameIndex;
	}

	return GameInstanceState.CurrentNetProfilerFrameIndex;
}

void FNetTraceAnalyzer::HandlePacketDroppedEvent(const FOnEventContext& Context, const FEventData& EventData)
{
	const uint64 TimestampCycles = EventData.GetValue<uint64>("Timestamp");
	const uint32 SequenceNumber = EventData.GetValue<uint32>("SequenceNumber");
	const uint8 GameInstanceId = EventData.GetValue<uint8>("GameInstanceId");
	const uint16 ConnectionId = EventData.GetValue<uint16>("ConnectionId");
	const uint8 PacketType = EventData.GetValue<uint8>("PacketType");

	// Update LastTimestamp, later on we will be able to get timestamps piggybacked from other analyzers
	LastTimeStamp = Context.EventTime.AsSeconds(TimestampCycles);

	FNetTraceConnectionState* ConnectionState = GetActiveConnectionState(GameInstanceId, ConnectionId);
	if (!ConnectionState)
	{
		return;
	}

	FNetProfilerConnectionData& ConnectionData = NetProfilerProvider.EditConnectionData(ConnectionState->ConnectionIndex, ENetProfilerConnectionMode(PacketType));

	// Update packet delivery status
	NetProfilerProvider.EditPacketDeliveryStatus(ConnectionState->ConnectionIndex, ENetProfilerConnectionMode(PacketType), SequenceNumber, ENetProfilerDeliveryStatus::Dropped);
}

void FNetTraceAnalyzer::HandleConnectionCreatedEvent(const FOnEventContext& Context, const FEventData& EventData)
{
	const uint8 GameInstanceId = EventData.GetValue<uint8>("GameInstanceId");
	const uint16 ConnectionId = EventData.GetValue<uint16>("ConnectionId");

	TSharedRef<FNetTraceGameInstanceState> GameInstanceState = GetOrCreateActiveGameInstanceState(GameInstanceId);

	//Sometimes it's possible for CreateConnection to be called multiple times for a ConnectionId if the capture was made using the TailBuffer (can cause multiple OnConnection calls)
	if (!GameInstanceState->ActiveConnections.Contains(ConnectionId))
	{
		// Add to both active connections and to persistent connections
		FNetProfilerConnectionInternal& Connection = NetProfilerProvider.CreateConnection(GameInstanceState->GameInstanceIndex);
		TSharedRef<FNetTraceConnectionState> ConnectionState = MakeShared<FNetTraceConnectionState>();
		GameInstanceState->ActiveConnections.Add(ConnectionId, ConnectionState);

		// Fill in Connection data
		Connection.Connection.ConnectionId = ConnectionId;
		Connection.Connection.LifeTime.Begin = GetLastTimestamp();
		ConnectionState->ConnectionIndex = Connection.Connection.ConnectionIndex;
		ConnectionState->CurrentPacketStartIndex[ENetProfilerConnectionMode::Outgoing] = 0U;
		ConnectionState->CurrentPacketStartIndex[ENetProfilerConnectionMode::Incoming] = 0U;

		ConnectionState->CurrentPacketBitOffset[ENetProfilerConnectionMode::Outgoing] = 0U;
		ConnectionState->CurrentPacketBitOffset[ENetProfilerConnectionMode::Incoming] = 0U;

		ConnectionState->CurrentPacketStatsStartIndex[ENetProfilerConnectionMode::Outgoing] = 0U;
		ConnectionState->CurrentPacketStatsStartIndex[ENetProfilerConnectionMode::Incoming] = 0U;
	}
}

uint32 FNetTraceAnalyzer::GetOrCreateNetProfilerStatsCounterTypeIndex(FNetProfilerNameIndexType NameId, ENetProfilerStatsCounterType StatsType)
{
	if (const uint32* ExistingNetProfilerStatsCounterTypeIndex = TraceNetStatsCounterIdToNetProfilerStatsCounterTypeIndexMap.Find(NameId))
	{
		return *ExistingNetProfilerStatsCounterTypeIndex;
	}
	else
	{
		// Add new counter type
		const FNetProfilerNameIndexType* NetProfilerNameIndex = TracedNameIdToNetProfilerNameIdMap.Find(NameId);
		const FNetProfilerNameIndexType NameIndex = NetProfilerNameIndex ? *NetProfilerNameIndex : 0u;

		uint32 NetProfilerStatsCounterTypeIndex = NetProfilerProvider.AddNetProfilerStatsCounterType(NameIndex, StatsType);
		TraceNetStatsCounterIdToNetProfilerStatsCounterTypeIndexMap.Add(NameId, NetProfilerStatsCounterTypeIndex);

		return NetProfilerStatsCounterTypeIndex;
	}
}

void FNetTraceAnalyzer::HandlePacketStatsCounterEvent(const FOnEventContext& Context, const FEventData& EventData)
{
	const uint32 StatsCounterValue = EventData.GetValue<uint32>("StatsValue");
	const uint8 GameInstanceId = EventData.GetValue<uint8>("GameInstanceId");
	const uint16 ConnectionId = EventData.GetValue<uint16>("ConnectionId");
	const FNetProfilerNameIndexType NameId = EventData.GetValue<FNetProfilerNameIndexType>("NameId");

	FNetProfilerStats Stats;
	Stats.StatsCounterTypeIndex = GetOrCreateNetProfilerStatsCounterTypeIndex(NameId, ENetProfilerStatsCounterType::Packet);
	Stats.StatsValue = StatsCounterValue;

	// Accumulate stats for current packet
	TSharedRef<FNetTraceGameInstanceState> GameInstanceState = GetOrCreateActiveGameInstanceState(GameInstanceId);
	if (TSharedRef<FNetTraceConnectionState>* ConnectionState = GameInstanceState->ActiveConnections.Find(ConnectionId))
	{
		(*ConnectionState)->PacketStats.Emplace(Stats);
	}
}

void FNetTraceAnalyzer::HandleFrameStatsCounterEvent(const FOnEventContext& Context, const FEventData& EventData)
{
	const uint64 TimestampCycles = EventData.GetValue<uint64>("Timestamp");
	const uint32 StatsCounterValue = EventData.GetValue<uint32>("StatsValue");
	const uint8 GameInstanceId = EventData.GetValue<uint8>("GameInstanceId");
	const FNetProfilerNameIndexType NameId = EventData.GetValue<FNetProfilerNameIndexType>("NameId");

	// Update LastTimestamp, later on we will be able to get timestamps piggybacked from other analyzers
	LastTimeStamp = Context.EventTime.AsSeconds(TimestampCycles);

	// Get the NetProfilerFrameIndex for the current engine frame/timestamp
	const uint32 NetProfilerFrameIndex = GetCurrentNetProfilerFrameIndexAndFlushFrameStatsCountersIfNeeded(
		GameInstanceId,
		FrameProvider.GetFrameNumberForTimestamp(ETraceFrameType::TraceFrameType_Game, LastTimeStamp)
	);

	FNetProfilerStats Stats;
	Stats.StatsCounterTypeIndex = GetOrCreateNetProfilerStatsCounterTypeIndex(NameId, ENetProfilerStatsCounterType::Frame);
	Stats.StatsValue = StatsCounterValue;

	// Accumulate stats for current frame
	TSharedRef<FNetTraceGameInstanceState> GameInstanceState = GetOrCreateActiveGameInstanceState(GameInstanceId);
	GameInstanceState->FrameStatsCounters.Emplace(Stats);
}

void FNetTraceAnalyzer::HandleNetPropertyStatsEvent(const FOnEventContext& Context, const FEventData& EventData)
{
	const uint8 GameInstanceId = EventData.GetValue<uint8>("GameInstanceId");
	const FNetProfilerNameIndexType* Type = TracedNameIdToNetProfilerNameIdMap.Find(EventData.GetValue<uint32>("TypeNameId"));
	const FNetProfilerNameIndexType* State = TracedNameIdToNetProfilerNameIdMap.Find(EventData.GetValue<uint32>("StateNameId"));
	const FNetProfilerNameIndexType* Property = TracedNameIdToNetProfilerNameIdMap.Find(EventData.GetValue<uint32>("PropertyNameId"));
	if (!Type || !State || !Property)
	{
		return;
	}
	FNetProfilerPropertyStatsSample Sample;
	const double Time = Context.EventTime.AsSeconds(EventData.GetValue<uint64>("Timestamp"));
	Sample.EngineFrameNumber = FrameProvider.GetFrameNumberForTimestamp(ETraceFrameType::TraceFrameType_Game, Time);
	Sample.TypeNameIndex = *Type;
	Sample.StateNameIndex = *State;
	Sample.PropertyNameIndex = *Property;
	Sample.PollCount = EventData.GetValue<uint64>("PollCount");
	const TSharedRef<FNetTraceGameInstanceState> Game = GetOrCreateActiveGameInstanceState(GameInstanceId);
	NetProfilerProvider.AddPropertyStatsSample(Game->GameInstanceIndex, Sample);
}

void FNetTraceAnalyzer::HandleNetTypeStatsEvent(const FOnEventContext& Context, const FEventData& EventData)
{
	const uint8 GameInstanceId = EventData.GetValue<uint8>("GameInstanceId");
	const FNetProfilerNameIndexType TraceNameId = EventData.GetValue<FNetProfilerNameIndexType>("NameId");

	FNetProfilerNameIndexType ResolvedNameIndex = 0;
	if (FNetProfilerNameIndexType* Mapped = TracedNameIdToNetProfilerNameIdMap.Find(TraceNameId))
	{
		ResolvedNameIndex = *Mapped;
	}

	TSharedRef<FNetTraceGameInstanceState> GameInstanceState = GetOrCreateActiveGameInstanceState(GameInstanceId);

	FNetProfilerTypeStatsSample Sample;
	Sample.EngineFrameNumber = GameInstanceState->CurrentEngineFrameIndex;
	Sample.TypeNameIndex = ResolvedNameIndex;
	Sample.PollCount = EventData.GetValue<uint32>("PollCount");
	Sample.PollWasteCount = EventData.GetValue<uint32>("PollWasteCount");
	Sample.WriteCount = EventData.GetValue<uint32>("WriteCount");
	Sample.WriteWasteCount = EventData.GetValue<uint32>("WriteWasteCount");
	Sample.WriteBits = EventData.GetValue<uint32>("WriteBits");
	Sample.WriteWasteBits = EventData.GetValue<uint32>("WriteWasteBits");

	NetProfilerProvider.AddTypeStatsSample(GameInstanceState->GameInstanceIndex, Sample);
}

void FNetTraceAnalyzer::HandleConnectionStateUpdatedEvent(const FOnEventContext& Context, const FEventData& EventData)
{
	const uint8 GameInstanceId = EventData.GetValue<uint8>("GameInstanceId");
	const uint16 ConnectionId = EventData.GetValue<uint16>("ConnectionId");
	const uint8 ConnectionStateValue = EventData.GetValue<uint8>("ConnectionStateValue");

	TSharedRef<FNetTraceGameInstanceState> GameInstanceState = GetOrCreateActiveGameInstanceState(GameInstanceId);

	if (TSharedRef<FNetTraceConnectionState>* ConnectionState = GameInstanceState->ActiveConnections.Find(ConnectionId))
	{
		(*ConnectionState)->ConnectionState = ENetProfilerConnectionState(ConnectionStateValue);
	}
}

void FNetTraceAnalyzer::HandleConnectionUpdatedEvent(const FOnEventContext& Context, const FEventData& EventData)
{
	const uint8 GameInstanceId = EventData.GetValue<uint8>("GameInstanceId");
	const uint16 ConnectionId = EventData.GetValue<uint16>("ConnectionId");
	FString Name;
	EventData.GetString("Name", Name);
	FString AddressString;
	EventData.GetString("Address", AddressString);

	TSharedRef<FNetTraceGameInstanceState> GameInstanceState = GetOrCreateActiveGameInstanceState(GameInstanceId);

	if (TSharedRef<FNetTraceConnectionState>* ConnectionState = GameInstanceState->ActiveConnections.Find(ConnectionId))
	{
		if (FNetProfilerConnectionInternal* Connection = NetProfilerProvider.EditConnection((*ConnectionState)->ConnectionIndex))
		{
			Connection->Connection.Name = Session.StoreString(Name);
			Connection->Connection.AddressString = Session.StoreString(AddressString);
		}
	}
	else
	{
		// Incomplete trace?  Ignore?
		UE_LOGF(LogNetTrace, Warning, "Connection %d is missing", ConnectionId);
	}

}

void FNetTraceAnalyzer::HandleConnectionClosedEvent(const FOnEventContext& Context, const FEventData& EventData)
{
	const uint8 GameInstanceId = EventData.GetValue<uint8>("GameInstanceId");
	const uint16 ConnectionId = EventData.GetValue<uint16>("ConnectionId");

	TSharedRef<FNetTraceGameInstanceState> GameInstanceState = GetOrCreateActiveGameInstanceState(GameInstanceId);

	if (TSharedRef<FNetTraceConnectionState>* ConnectionState = GameInstanceState->ActiveConnections.Find(ConnectionId))
	{
		if (FNetProfilerConnectionInternal* Connection = NetProfilerProvider.EditConnection((*ConnectionState)->ConnectionIndex))
		{
			// Update connection state
			Connection->Connection.LifeTime.End =  GetLastTimestamp();
		}
		GameInstanceState->ActiveConnections.Remove(ConnectionId);
	}
	else
	{
		// Incomplete trace?  Ignore?
		UE_LOGF(LogNetTrace, Warning, "Connection %d is missing", ConnectionId);
	}
}

void FNetTraceAnalyzer::HandleObjectCreatedEvent(const FOnEventContext& Context, const FEventData& EventData)
{
	const uint64 TypeId = EventData.GetValue<uint64>("TypeId");
	const uint64 ObjectId = EventData.GetValue<uint64>("ObjectId");
	//const uint32 OwnerId = EventData.GetValue<uint32>("OwnerId");
	const FNetProfilerNameIndexType NameId = EventData.GetValue<FNetProfilerNameIndexType>("NameId");
	const uint8 GameInstanceId = EventData.GetValue<uint8>("GameInstanceId");

	TSharedRef<FNetTraceGameInstanceState> GameInstanceState = GetOrCreateActiveGameInstanceState(GameInstanceId);
	const FNetProfilerNameIndexType* NetProfilerNameIndex = TracedNameIdToNetProfilerNameIdMap.Find(NameId);
	const FNetProfilerNameIndexType NameIndex = NetProfilerNameIndex ? *NetProfilerNameIndex : 0u;

	if (FNetTraceActiveObjectState* ActiveObjectInstance = GameInstanceState->ActiveObjects.Find(ObjectId))
	{
		if (FNetProfilerObjectInstance* ExistingInstance = NetProfilerProvider.EditObject(GameInstanceState->GameInstanceIndex, ActiveObjectInstance->ObjectIndex))
		{
			if (ExistingInstance->NameIndex == NameIndex || ExistingInstance->NameIndex == PendingNameIndex)
			{
				// Update existing object instance
				ExistingInstance->LifeTime.Begin = GetLastTimestamp();
				ExistingInstance->NetObjectId = ObjectId;
				ExistingInstance->TypeId = TypeId;

				// Update name in both the persistent instance and the active one
				ExistingInstance->NameIndex = NameIndex;
				ActiveObjectInstance->NameIndex = NameIndex;

				return;
			}

			// End instance and remove it from ActiveObjects
			ExistingInstance->LifeTime.End = GetLastTimestamp();
			GameInstanceState->ActiveObjects.Remove(ObjectId);
		}
	}

	// Add persistent object representation
	FNetProfilerObjectInstance& ObjectInstance = NetProfilerProvider.CreateObject(GameInstanceState->GameInstanceIndex);

	// Fill in object data
	ObjectInstance.LifeTime.Begin = GetLastTimestamp();
	ObjectInstance.NameIndex = NameIndex;
	ObjectInstance.NetObjectId = ObjectId;
	ObjectInstance.TypeId = TypeId;

	// Add to active objects
	GameInstanceState->ActiveObjects.Add(ObjectId, { ObjectInstance.ObjectIndex, ObjectInstance.NameIndex });
}

void FNetTraceAnalyzer::HandleObjectExistsEvent(const FOnEventContext& Context, const FEventData& EventData)
{
	const uint64 TypeId = EventData.GetValue<uint64>("TypeId");
	const uint64 ObjectId = EventData.GetValue<uint64>("ObjectId");
	const FNetProfilerNameIndexType NameId = EventData.GetValue<FNetProfilerNameIndexType>("NameId");
	const uint8 GameInstanceId = EventData.GetValue<uint8>("GameInstanceId");

	TSharedRef<FNetTraceGameInstanceState> GameInstanceState = GetOrCreateActiveGameInstanceState(GameInstanceId);
	const FNetProfilerNameIndexType* NetProfilerNameIndex = TracedNameIdToNetProfilerNameIdMap.Find(NameId);
	const FNetProfilerNameIndexType NameIndex = NetProfilerNameIndex ? *NetProfilerNameIndex : 0u;

	if (FNetTraceActiveObjectState* ActiveObjectInstance = GameInstanceState->ActiveObjects.Find(ObjectId))
	{
		if (FNetProfilerObjectInstance* ExistingInstance = NetProfilerProvider.EditObject(GameInstanceState->GameInstanceIndex, ActiveObjectInstance->ObjectIndex))
		{
			if (ExistingInstance->NameIndex == NameIndex || ExistingInstance->NameIndex == PendingNameIndex)
			{
				// Update existing object instance
				ExistingInstance->LifeTime.Begin = StartTimeStamp;
				ExistingInstance->NetObjectId = ObjectId;
				ExistingInstance->TypeId = TypeId;

				// Update name in both the persistent instance and the active one
				ExistingInstance->NameIndex = NameIndex;
				ActiveObjectInstance->NameIndex = NameIndex;

				return;
			}

			// End instance and remove it from ActiveObjects
			ExistingInstance->LifeTime.End = GetLastTimestamp();
			GameInstanceState->ActiveObjects.Remove(ObjectId);
		}
	}

	// Add persistent object representation
	FNetProfilerObjectInstance& ObjectInstance = NetProfilerProvider.CreateObject(GameInstanceState->GameInstanceIndex);

	// Fill in object data
	ObjectInstance.LifeTime.Begin = StartTimeStamp;
	ObjectInstance.NameIndex = NameIndex;
	ObjectInstance.NetObjectId = ObjectId;
	ObjectInstance.TypeId = TypeId;

	// Add to active objects
	GameInstanceState->ActiveObjects.Add(ObjectId, { ObjectInstance.ObjectIndex, ObjectInstance.NameIndex });
}

void FNetTraceAnalyzer::HandleObjectDestroyedEvent(const FOnEventContext& Context, const FEventData& EventData)
{
	// Remove from active instances and mark the end timestamp in the persistent instance list
	const uint8 GameInstanceId = EventData.GetValue<uint8>("GameInstanceId");
	const uint64 ObjectId = EventData.GetValue<uint64>("ObjectId");

	TSharedRef<FNetTraceGameInstanceState> GameInstanceState = GetOrCreateActiveGameInstanceState(GameInstanceId);

	FNetTraceActiveObjectState DestroyedObjectState;
	if (GameInstanceState->ActiveObjects.RemoveAndCopyValue(ObjectId, DestroyedObjectState))
	{
		if (FNetProfilerObjectInstance* ObjectInstance = NetProfilerProvider.EditObject(GameInstanceState->GameInstanceIndex, DestroyedObjectState.ObjectIndex))
		{
			// Update object data
			ObjectInstance->LifeTime.End = GetLastTimestamp();
		}
	}
}

TSharedRef<FNetTraceAnalyzer::FNetTraceGameInstanceState> FNetTraceAnalyzer::GetOrCreateActiveGameInstanceState(uint32 GameInstanceId)
{
	if (TSharedRef<FNetTraceAnalyzer::FNetTraceGameInstanceState>* FoundState = ActiveGameInstances.Find(GameInstanceId))
	{
		return *FoundState;
	}
	else
	{
		// Persistent GameInstance
		FNetProfilerGameInstanceInternal& GameInstance = NetProfilerProvider.CreateGameInstance();
		GameInstance.Instance.GameInstanceId = GameInstanceId;
		GameInstance.Instance.LifeTime.Begin = GetLastTimestamp();

		// Active GameInstanceState
		TSharedRef<FNetTraceGameInstanceState> GameInstanceState = MakeShared<FNetTraceGameInstanceState>();
		ActiveGameInstances.Add(GameInstanceId, GameInstanceState);
		GameInstanceState->GameInstanceIndex = GameInstance.Instance.GameInstanceIndex;

		const uint32 FrameCount = static_cast<uint32>(FrameProvider.GetFrameCount(TraceFrameType_Game));
		GameInstanceState->CurrentEngineFrameIndex = (FrameCount > 0) ? FrameCount - 1 : 0;

		return GameInstanceState;
	}
}

void FNetTraceAnalyzer::DestroyActiveGameInstanceState(uint32 GameInstanceId)
{
	if (TSharedRef<FNetTraceAnalyzer::FNetTraceGameInstanceState>* FoundState = ActiveGameInstances.Find(GameInstanceId))
	{
		// Mark as closed
		if (FNetProfilerGameInstanceInternal* GameInstance = NetProfilerProvider.EditGameInstance((*FoundState)->GameInstanceIndex))
		{
			GameInstance->Instance.LifeTime.End = GetLastTimestamp();
			NetProfilerProvider.MarkGameInstancesDirty();
		}
		// Removing the instance state also retires the committed events it owns
		ActiveGameInstances.Remove(GameInstanceId);
	}
}

FNetTraceAnalyzer::FNetTraceConnectionState* FNetTraceAnalyzer::GetActiveConnectionState(uint32 GameInstanceId, uint32 ConnectionId)
{
	if (TSharedRef<FNetTraceAnalyzer::FNetTraceGameInstanceState>* FoundState = ActiveGameInstances.Find(GameInstanceId))
	{
		if (TSharedRef<FNetTraceConnectionState>* ConnectionState =  (*FoundState)->ActiveConnections.Find(ConnectionId))
		{
			return &(*ConnectionState).Get();
		}
	}

	return nullptr;
}

void FNetTraceAnalyzer::HandleGameInstanceUpdatedEvent(const FOnEventContext& Context, const FEventData& EventData)
{
	const uint8 GameInstanceId = EventData.GetValue<uint8>("GameInstanceId");
	const bool bIsServer = EventData.GetValue<bool>("bIsServer");
	FString InstanceName;
	EventData.GetString("Name", InstanceName);

	TSharedRef<FNetTraceGameInstanceState> GameInstanceState = GetOrCreateActiveGameInstanceState(GameInstanceId);

	if (FNetProfilerGameInstanceInternal* InternalGameInstance = NetProfilerProvider.EditGameInstance(GameInstanceState->GameInstanceIndex))
	{
		InternalGameInstance->Instance.bIsServer = bIsServer;
		InternalGameInstance->Instance.InstanceName = Session.StoreString(InstanceName);
		NetProfilerProvider.MarkGameInstancesDirty();
	}
}

} // namespace TraceServices
