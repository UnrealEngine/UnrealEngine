// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Team/TeamCollection.h"

#include "AgentGroup.gen.ipp"
#include "AgentGroup.h"
#include "AgentGroup.team_collection.gen.ipp"
#include "AgentGroup.team_collection_component.gen.ipp"
#include "VerseEvent.h"
#include "VerseStm.h"

using namespace verse;

TEAM_COLLECTION_COMPONENT_IMPL()

namespace verse::AgentGroup
{
	void SignalTeamEventInternal(const TNonNullPtr<event> Event, const TInterfaceInstance<agent_group_interface> Team)
	{
		::Verse::Stm::OnCommit([Event, Team]
		{
			Event->Signal(FVerseValue(Team));
		});
	}
}