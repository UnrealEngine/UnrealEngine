// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "NetReplicationHotspots.h"

#define LOCTEXT_NAMESPACE "UE::Insights::NetworkingProfiler::NetReplicationHotspots"

namespace UE::Insights::NetworkingProfiler
{

namespace NetReplicationHotspots_Private
{

static constexpr double WarmPayloadShare = 0.05;
static constexpr double HotPayloadShare = 0.10;

void AddStats(FNetReplicationNodeStats& Total, const FNetReplicationNodeStats& Stats)
{
	Total.InstanceCount += Stats.InstanceCount;
	Total.TotalInclusive += Stats.TotalInclusive;
	Total.TotalExclusive += Stats.TotalExclusive;
	Total.MaxInclusive = FMath::Max(Total.MaxInclusive, Stats.MaxInclusive);
	Total.MaxExclusive = FMath::Max(Total.MaxExclusive, Stats.MaxExclusive);
	Total.AverageInclusive = Total.InstanceCount > 0 ? Total.TotalInclusive / Total.InstanceCount : 0;
}

FNetReplicationHotspotPtr MakeGroup(const FText& Name, TConstArrayView<FNetReplicationHotspotPtr> Members)
{
	FNetReplicationHotspotPtr Root = MakeShared<FNetReplicationHotspot>();
	Root->Name = Name.ToString();
	TMap<FString, FNetReplicationHotspotPtr> Owners;
	for (const FNetReplicationHotspotPtr& Member : Members)
	{
		FNetReplicationHotspotPtr& Owner = Owners.FindOrAdd(Member->OwnerKey);
		if (!Owner)
		{
			Owner = MakeShared<FNetReplicationHotspot>();
			Owner->Name = Member->OwnerName;
			Owner->OwnerKey = Member->OwnerKey;
			Root->Children.Add(Owner);
		}
		Owner->Children.Add(Member);
		AddStats(Owner->Stats, Member->Stats);
		AddStats(Root->Stats, Member->Stats);
	}
	return Root;
}

FNetReplicationHotspotPtr MakePayloadNode(const FNetReplicationNodePtr& Node, const FNetReplicationHotspot& Member, uint64 ParentBits)
{
	if (!Node)
	{
		return nullptr;
	}
	FNetReplicationHotspotPtr Row = MakeShared<FNetReplicationHotspot>();
	Row->Name = Node->GetDisplayName().ToString();
	Row->OwnerName = Member.OwnerName;
	Row->OwnerKey = Member.OwnerKey;
	Row->Node = Node;
	Row->Stats = Node->GetReplicationStats();
	Row->ParentBits = ParentBits;
	Row->bIsRPC = Member.bIsRPC;
	const double SelfShare = Member.Stats.TotalInclusive > 0 ? double(Row->Stats.TotalExclusive) / double(Member.Stats.TotalInclusive) : 0.0;
	Row->Heat = SelfShare >= HotPayloadShare ? 1.0f : (SelfShare >= WarmPayloadShare ? 0.5f : 0.0f);
	Row->bHasPayloadHotspot = Row->Heat > 0.0f;
	for (const FBaseTreeNodePtr& Child : Node->GetChildren())
	{
		FNetReplicationHotspotPtr ChildRow = MakePayloadNode(StaticCastSharedPtr<FNetReplicationNode>(Child), Member, Row->Stats.TotalInclusive);
		Row->bHasPayloadHotspot |= ChildRow->bHasPayloadHotspot;
		Row->Children.Add(MoveTemp(ChildRow));
	}
	return Row;
}

} // namespace NetReplicationHotspots_Private

FNetReplicationHotspotPtr MakeReplicationPayloadTree(const FNetReplicationHotspotPtr& Member)
{
	if (!Member || !Member->Node)
	{
		return nullptr;
	}
	return NetReplicationHotspots_Private::MakePayloadNode(Member->Node, *Member, Member->Stats.TotalInclusive);
}

FNetReplicationHotspotResult MakeReplicationHotspots(FNetReplicationStats& Aggregation)
{
	FNetReplicationHotspotResult Result;
	Result.Duration = Aggregation.GetDuration();
	uint64 MaximumBits = 0;
	struct FCategory
	{
		FNetReplicationNodePtr Root;
		bool bIsRPC = false;
	};
	const FCategory Categories[] = { { Aggregation.GetObjectTypes(), false }, { Aggregation.GetRPCs(), true } };
	for (const FCategory& Category : Categories)
	{
		const bool bIsRPC = Category.bIsRPC;
		TArray<FNetReplicationHotspotPtr>& Members = bIsRPC ? Result.RPCs : Result.Properties;
		uint64& TotalBits = bIsRPC ? Result.RPCBits : Result.PropertyBits;
		for (const FBaseTreeNodePtr& Owner : Category.Root->GetChildren())
		{
			const FString OwnerKey = Owner->GetDisplayName().ToString();
			const int32 ProtocolOffset = OwnerKey.Find(TEXT(" [Protocol "));
			const FString OwnerName = ProtocolOffset == INDEX_NONE ? OwnerKey : OwnerKey.Left(ProtocolOffset);
			for (const FBaseTreeNodePtr& Child : Owner->GetChildren())
			{
				FNetReplicationHotspotPtr Row = MakeShared<FNetReplicationHotspot>();
				Row->Node = StaticCastSharedPtr<FNetReplicationNode>(Child);
				Row->Name = Child->GetDisplayName().ToString();
				Row->OwnerName = OwnerName;
				Row->OwnerKey = OwnerKey;
				Row->Stats = Row->Node->GetReplicationStats();
				Row->bIsRPC = bIsRPC;
				TotalBits += Row->Stats.TotalInclusive;
				MaximumBits = FMath::Max(MaximumBits, Row->Stats.TotalInclusive);
				Members.Add(MoveTemp(Row));
			}
		}
	}

	for (const TArray<FNetReplicationHotspotPtr>* Members : { &Result.Properties, &Result.RPCs })
	{
		for (const FNetReplicationHotspotPtr& Member : *Members)
		{
			Member->Heat = MaximumBits > 0 ? float(double(Member->Stats.TotalInclusive) / double(MaximumBits)) : 0.0f;
		}
	}
	if (!Result.Properties.IsEmpty())
	{
		Result.Roots.Add(NetReplicationHotspots_Private::MakeGroup(LOCTEXT("ObjectTypes", "Object types"), Result.Properties));
	}
	if (!Result.RPCs.IsEmpty())
	{
		Result.Roots.Add(NetReplicationHotspots_Private::MakeGroup(LOCTEXT("RPCs", "RPCs"), Result.RPCs));
	}
	return Result;
}

FNetReplicationHotspotResult QueryReplicationHotspots(const TraceServices::IAnalysisSession& Session, const FNetReplicationHotspotQuery& Query, const FThreadSafeBool& Cancelled)
{
	if (Cancelled || Query.ConnectionIndices.IsEmpty() || Query.StartIndex > Query.EndIndex)
	{
		return {};
	}

	struct FConnectionRange
	{
		uint32 ConnectionIndex = 0;
		uint32 StartPacket = 0;
		uint32 EndPacket = 0;
	};

	TArray<FString> Names;
	TArray<FConnectionRange> Ranges;
	bool bHasGameInstance = false;
	{
		TraceServices::FAnalysisSessionReadScope ReadScope(Session);
		const TraceServices::INetProfilerProvider* Provider = TraceServices::ReadNetProfilerProvider(Session);
		if (!Provider)
		{
			return {};
		}
		Provider->ReadGameInstances(
			[&Query, &bHasGameInstance]
			(const TraceServices::FNetProfilerGameInstance& Game)
			{
				bHasGameInstance |= Game.GameInstanceIndex == Query.GameInstanceIndex;
			});
		if (!bHasGameInstance)
		{
			return {};
		}
		Provider->ReadNames(
			[&Names](const TraceServices::FNetProfilerName* InNames, uint64 Count)
			{
				Names.SetNum(int32(Count));
				for (uint64 Index = 0; Index < Count; ++Index)
				{
					Names[int32(Index)] = InNames[Index].Name;
				}
			});
		Provider->ReadConnections(Query.GameInstanceIndex,
			[Provider, &Query, &Ranges]
			(const TraceServices::FNetProfilerConnection& Connection)
			{
				if (!Query.ConnectionIndices.Contains(Connection.ConnectionIndex))
				{
					return;
				}
				const uint32 Count = Provider->GetPacketCount(Connection.ConnectionIndex, Query.Mode);
				if (Query.PacketRanges.IsSet())
				{
					for (const TraceServices::FNetProfilerPacketRange& PacketRange : *Query.PacketRanges)
					{
						const uint32 EndPacket = FMath::Min(PacketRange.PacketEndIndex, Count - 1) + 1;
						if (PacketRange.ConnectionIndex == Connection.ConnectionIndex && Count > 0 && PacketRange.PacketStartIndex < EndPacket)
						{
							Ranges.Add({ Connection.ConnectionIndex, PacketRange.PacketStartIndex, EndPacket });
						}
					}
					return;
				}
				const bool bPacketRange = Query.StartIndex < Query.EndIndex;
				const uint32 StartPacket = bPacketRange ? FMath::Min(Query.StartIndex, Count) : 0;
				const uint32 EndPacket = bPacketRange ? FMath::Min(Query.EndIndex, Count) : Count;
				if (StartPacket < EndPacket)
				{
					Ranges.Add({ Connection.ConnectionIndex, StartPacket, EndPacket });
				}
			});
	}

	constexpr uint32 PacketsPerReadScope = 256;
	FNetReplicationStats Aggregation;
	TMap<uint32, TraceServices::FNetProfilerObjectInstance> Objects;
	TArray<FNetReplicationEvent> Events;
	uint64 PacketCount = 0;
	uint32 ConnectionCount = 0;
	for (const FConnectionRange& Range : Ranges)
	{
		const uint64 PreviousPacketCount = PacketCount;
		for (uint32 ChunkStart = Range.StartPacket; ChunkStart < Range.EndPacket && !Cancelled; )
		{
			const uint32 ChunkEnd = ChunkStart + FMath::Min(PacketsPerReadScope, Range.EndPacket - ChunkStart);
			TraceServices::FAnalysisSessionReadScope ReadScope(Session);
			const TraceServices::INetProfilerProvider* Provider = TraceServices::ReadNetProfilerProvider(Session);
			if (!Provider)
			{
				break;
			}
			const uint32 ObjectCount = Provider->GetObjectCount(Query.GameInstanceIndex);
			Provider->EnumeratePackets(Range.ConnectionIndex, Query.Mode, ChunkStart, ChunkEnd - 1,
				[&](const TraceServices::FNetProfilerPacket& Packet)
				{
					if (Cancelled)
					{
						return;
					}
					Events.Reset();
					if (Packet.EventCount > 0 && Packet.EventCount - 1 <= MAX_uint32 - Packet.StartEventIndex)
					{
						Provider->EnumeratePacketContentEventsByIndex(Range.ConnectionIndex, Query.Mode, Packet.StartEventIndex, Packet.StartEventIndex + Packet.EventCount - 1,
							[&](const TraceServices::FNetProfilerContentEvent& Content)
							{
								if (Cancelled)
								{
									return;
								}
								FNetReplicationEvent& Event = Events.AddDefaulted_GetRef();
								Event.Content = Content;
								// Names is filled once before the packet loop, so views into it stay valid for the whole query.
								Event.Name = Names.IsValidIndex(Content.NameIndex) ? FStringView(Names[Content.NameIndex]) : FStringView(TEXT("Unknown scope"));
								if (Content.ObjectInstanceIndex > 0 && Content.ObjectInstanceIndex < ObjectCount)
								{
									TraceServices::FNetProfilerObjectInstance* Object = Objects.Find(Content.ObjectInstanceIndex);
									if (!Object)
									{
										Provider->ReadObject(Query.GameInstanceIndex, Content.ObjectInstanceIndex,
											[&Objects](const TraceServices::FNetProfilerObjectInstance& InObject)
											{
												Objects.Add(InObject.ObjectIndex, InObject);
											});
										Object = Objects.Find(Content.ObjectInstanceIndex);
									}
									if (Object)
									{
										Event.ObjectName = Names.IsValidIndex(Object->NameIndex) ? FStringView(Names[Object->NameIndex]) : Event.Name;
										Event.TypeId = Object->TypeId;
									}
								}
							});
					}
					if (!Cancelled)
					{
						Aggregation.AddPacket(Packet.TimeStamp, Events);
						++PacketCount;
					}
				});
			ChunkStart = ChunkEnd;
		}
		ConnectionCount += PacketCount > PreviousPacketCount ? 1 : 0;
		if (Cancelled)
		{
			break;
		}
	}

	FNetReplicationHotspotResult Result;
	if (!Cancelled)
	{
		Result = MakeReplicationHotspots(Aggregation);
		Result.PacketCount = PacketCount;
		Result.ConnectionCount = ConnectionCount;
	}
	return Result;
}

} // namespace UE::Insights::NetworkingProfiler

#undef LOCTEXT_NAMESPACE
