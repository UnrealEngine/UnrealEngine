// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "HAL/ThreadSafeBool.h"
#include "Insights/NetworkingProfiler/ViewModels/NetReplicationStats.h"

namespace UE::Insights::NetworkingProfiler
{

struct FNetReplicationHotspot
{
	FString Name;
	FString OwnerName;
	FString OwnerKey;
	FNetReplicationNodePtr Node;
	FNetReplicationNodeStats Stats;
	TArray<TSharedPtr<FNetReplicationHotspot>> Children;
	uint64 ParentBits = 0;
	float Heat = -1.0f;
	bool bIsRPC = false;
	bool bHasPayloadHotspot = false;
};

using FNetReplicationHotspotPtr = TSharedPtr<FNetReplicationHotspot>;

struct FNetReplicationHotspotResult
{
	TArray<FNetReplicationHotspotPtr> Roots;
	TArray<FNetReplicationHotspotPtr> RPCs;
	TArray<FNetReplicationHotspotPtr> Properties;
	double Duration = 0.0;
	uint64 RPCBits = 0;
	uint64 PropertyBits = 0;
	uint64 PacketCount = 0;
	uint32 ConnectionCount = 0;
};

struct FNetReplicationHotspotQuery
{
	uint32 GameInstanceIndex = MAX_uint32;
	TArray<uint32> ConnectionIndices;
	TraceServices::ENetProfilerConnectionMode Mode = TraceServices::ENetProfilerConnectionMode::Outgoing;
	uint32 StartIndex = 0;
	uint32 EndIndex = 0;
	/** When set, replaces StartIndex and EndIndex with an inclusive packet range for each connection. */
	TOptional<TArray<TraceServices::FNetProfilerPacketRange>> PacketRanges;

	bool operator==(const FNetReplicationHotspotQuery&) const = default;
};

FNetReplicationHotspotResult MakeReplicationHotspots(FNetReplicationStats& Aggregation);

FNetReplicationHotspotPtr MakeReplicationPayloadTree(const FNetReplicationHotspotPtr& Member);

FNetReplicationHotspotResult QueryReplicationHotspots(const TraceServices::IAnalysisSession& Session, const FNetReplicationHotspotQuery& Query, const FThreadSafeBool& Cancelled);

} // namespace UE::Insights::NetworkingProfiler
