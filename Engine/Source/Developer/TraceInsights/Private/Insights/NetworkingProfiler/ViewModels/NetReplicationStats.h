// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Insights/NetworkingProfiler/ViewModels/NetEventNode.h"

namespace UE::Insights::NetworkingProfiler
{

namespace IrisReplicationStateSuffix
{
	inline constexpr const TCHAR* State = TEXT("_State");
	inline constexpr const TCHAR* InitOnly = TEXT("_InitOnly");
	inline constexpr const TCHAR* LifetimeConditionals = TEXT("_LifetimeConditionals");
	inline constexpr const TCHAR* Functions = TEXT("_Functions");
}

namespace NetReplicationStats_Private
{
	enum class ERPCField : uint8;
}

struct FNetReplicationNodeStats
{
	uint64 InstanceCount = 0;
	uint64 TotalInclusive = 0;
	uint64 MaxInclusive = 0;
	uint64 AverageInclusive = 0;
	uint64 TotalExclusive = 0;
	uint64 MaxExclusive = 0;
};

class FNetReplicationNode : public FNetEventNode
{
public:
	using FNetEventNode::FNetEventNode;

	const FNetReplicationNodeStats& GetReplicationStats() const { return Stats; }

	void AddReplicationSample(uint64 InclusiveSize, uint64 ExclusiveSize);

private:
	FNetReplicationNodeStats Stats;
};

using FNetReplicationNodePtr = TSharedPtr<FNetReplicationNode>;

/** The names are views; the strings must outlive every FNetReplicationStats::AddPacket call that uses the event. */
struct FNetReplicationEvent
{
	TraceServices::FNetProfilerContentEvent Content{};
	FStringView Name;
	FStringView ObjectName;
	uint64 TypeId = 0;
};

class FNetReplicationStats
{
public:
	FNetReplicationStats();
	FNetReplicationNodePtr GetObjectTypes() const { return Roots[ObjectTypesRootIndex]; }
	FNetReplicationNodePtr GetRPCs() const { return Roots[RPCsRootIndex]; }
	void AddPacket(double TimeStamp, TConstArrayView<FNetReplicationEvent> Events);
	double GetDuration() const { return LastTime > FirstTime ? LastTime - FirstTime : 0.0; }

private:
	static constexpr int32 ObjectTypesRootIndex = 0;
	static constexpr int32 RPCsRootIndex = 1;

	FNetReplicationNodePtr FindOrAddChild(const FNetReplicationNodePtr& Parent, FStringView Name, uint32 EventTypeIndex);

	/** Replication role of one event in the packet passed to AddPacket. */
	struct FScope
	{
		int32 Parent = INDEX_NONE;
		int32 Object = INDEX_NONE;
		int32 TargetObject = INDEX_NONE;
		NetReplicationStats_Private::ERPCField RPCFields{};
		bool bHasLegacyRPCMarker = false;
		bool bHasLegacyFieldHeader = false;
		bool bIsLegacyRPC = false;
		bool bInsideRPC = false;
		bool bInsideProperty = false;
		bool bIsProperty = false;
		bool bInsideRPCParameters = false;
		bool bIgnorePayload = false;
		int32 PayloadScope = INDEX_NONE;
		FNetReplicationNodePtr PayloadNode;
		TArray<TPair<uint32, uint32>, TInlineAllocator<4>> PayloadChildIntervals;
	};

	/** Reused by every AddPacket call, so a query over many packets does not allocate for each packet. */
	TArray<FScope> Scopes;
	TArray<int32, TInlineAllocator<32>> Stack;

	TArray<FNetReplicationNodePtr> Roots;
	TMap<FNetReplicationNode*, TMap<FString, FNetReplicationNodePtr>> Children;
	double FirstTime = TNumericLimits<double>::Max();
	double LastTime = TNumericLimits<double>::Lowest();
};

} // namespace UE::Insights::NetworkingProfiler
