// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "CoreTypes.h"
#include "Math/Color.h"

class FAIAwarenessTimeline;
class FAIAwarenessViewFilter;

/** One row of the Diagnostics list: an NPC or a group, depending on the browse mode. */
struct FAIAwarenessListRow
{
	/** Agent id of the NPC or the group. */
	uint64 Id = 0;
	FString Text;
	FLinearColor Color = FLinearColor::White;
};

/** One event in the selected NPC's or group's history. */
struct FAIAwarenessEventRow
{
	double Time = 0.0;
	FString Text;
	FLinearColor Color = FLinearColor::White;
};

namespace UE::AIAwarenessInsights
{
	/** NPCs with awareness state, sorted by text (which starts with the name), each labelled with its model and peak alert level. */
	TArray<FAIAwarenessListRow> BuildAgentRows(const FAIAwarenessTimeline& Timeline);

	/** The NPC's stimuli, perception, goal, meter, alert and sharing events in time order. Events Filter hides are left out. */
	TArray<FAIAwarenessEventRow> BuildEventRows(const FAIAwarenessTimeline& Timeline, uint64 AgentId, const FAIAwarenessViewFilter& Filter);

	/** Groups, sorted by label, each labelled with how many targets were reported to it, by how many NPCs, and how many shares went through it. */
	TArray<FAIAwarenessListRow> BuildGroupRows(const FAIAwarenessTimeline& Timeline);

	/** The group's memory changes (who reported or stopped reporting what, what it forgot) and the shares through it, in time order. Events Filter hides are left out. */
	TArray<FAIAwarenessEventRow> BuildGroupEventRows(const FAIAwarenessTimeline& Timeline, uint64 GroupId, const FAIAwarenessViewFilter& Filter);
}
