// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Templates/Function.h"

class FAIAwarenessTimeline;
struct FAIAwarenessGroupThreatRecord;
struct FAIAwarenessShareRecord;

/** Every receiver one sender shared one target with at the same moment, through the same group and mechanism. */
struct FAIAwarenessShareFanOut
{
	/** The first share of the fan-out; its sender, group, target, mechanism and time apply to all of them. */
	const FAIAwarenessShareRecord* First = nullptr;
	TArray<uint64> AcceptedBy;
	TArray<uint64> RejectedBy;
};

/** Wording for awareness sharing, shared by the timing tracks, the panel's event list and the map tooltips. */
namespace UE::AIAwarenessInsights::SharingText
{
	/** Whose point of view a group threat change is described from. */
	enum class EGroupThreatPerspective : uint8
	{
		/** The member that reported: "Reported PlayerOne to Squad Alpha: seeing". */
		Reporter,
		/** The group: "Guard_7 reported PlayerOne: seeing". */
		Group
	};

	/** The sender's shares that IsShown keeps, grouped into fan-outs in time order. */
	TArray<FAIAwarenessShareFanOut> CollectFanOuts(const FAIAwarenessTimeline& Timeline, uint64 SenderId, TFunctionRef<bool(const FAIAwarenessShareRecord&)> IsShown);

	/** "Shared awareness of PlayerOne via Squad Alpha [GroupBroadcast]. Accepted by: A, B. Rejected by: C" */
	FString DescribeFanOut(const FAIAwarenessTimeline& Timeline, const FAIAwarenessShareFanOut& FanOut);

	/** Shares that went through the group or that it relayed, that IsShown keeps, grouped into fan-outs per sender in time order. */
	TArray<FAIAwarenessShareFanOut> CollectGroupFanOuts(const FAIAwarenessTimeline& Timeline, uint64 GroupId, TFunctionRef<bool(const FAIAwarenessShareRecord&)> IsShown);

	/** A fan-out seen from the group: "Guard_7 shared PlayerOne through this squad [...]" or "Relayed PlayerOne (reported by Guard_7) [...]". */
	FString DescribeGroupFanOut(const FAIAwarenessTimeline& Timeline, const FAIAwarenessShareFanOut& FanOut);

	/** A change of the group's memory of a target: a member reporting it or no longer reporting it, or the group forgetting it. */
	FString DescribeGroupThreat(const FAIAwarenessTimeline& Timeline, const FAIAwarenessGroupThreatRecord& Change, EGroupThreatPerspective Perspective);

	/** Agent display names joined with ", ". */
	FString JoinAgentNames(const FAIAwarenessTimeline& Timeline, TConstArrayView<uint64> AgentIds);

	/** "Squad Alpha": the group's type from its model, then its name. */
	FString GetGroupLabel(const FAIAwarenessTimeline& Timeline, uint64 GroupId);

	/**
	 * Where the receiver's awareness came from, e.g. "Guard_7 via Squad Alpha" or "Squad Alpha (reported by Guard_7,
	 * Guard_8)". Relays name the members that had reported the target to the group by the time of the share.
	 */
	FString DescribeShareSource(const FAIAwarenessTimeline& Timeline, const FAIAwarenessShareRecord& Share);

	/** "accepted", "refreshed" or "rejected: AlreadySeeing". */
	FString DescribeShareResult(const FAIAwarenessTimeline& Timeline, const FAIAwarenessShareRecord& Share);
}
