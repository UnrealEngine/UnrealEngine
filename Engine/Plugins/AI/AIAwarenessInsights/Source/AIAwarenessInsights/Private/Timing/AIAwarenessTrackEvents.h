// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/ArrayView.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"

class FAIAwarenessViewFilter;
class FAIAwarenessTimeline;

/** One event of an agent's timing track. Depth 0 = alert level spans, 1 = stimulus / perception / goal / sharing, 2 = alertness meter spans. */
struct FAIAwarenessTrackEvent
{
	double StartTime = 0.0;
	double EndTime = 0.0;
	uint32 Depth = 0;
	uint32 Color = 0;
	/** A span still open at the end of the trace; views extend it to the session's current duration. */
	bool bOpenEnded = false;
	FString Name;
	FString Details;
};

namespace UE::AIAwarenessInsights
{
	/** Builds the agent's track events sorted by depth, then start time. Spans still open at the end of the trace end at SessionEndTime. Stimuli and perception changes Filter hides are left out. */
	TArray<FAIAwarenessTrackEvent> BuildAgentTrackEvents(const FAIAwarenessTimeline& Timeline, uint64 AgentId, double SessionEndTime, const FAIAwarenessViewFilter* Filter = nullptr);

	/**
	 * First event at Depth overlapping [StartTime, EndTime], or nullptr. A span's end is exclusive, so a probe at the boundary of
	 * two adjacent spans finds the later one. Events must be sorted as BuildAgentTrackEvents returns them.
	 */
	const FAIAwarenessTrackEvent* FindTrackEvent(TConstArrayView<FAIAwarenessTrackEvent> Events, uint32 Depth, double StartTime, double EndTime);
}
