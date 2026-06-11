// Copyright Epic Games, Inc. All Rights Reserved.

#include "PossessableComponent.h"
#include "VerseEvent.h"
#include "SceneGraph.agent_changed_result.gen.ipp"
#include "SceneGraph.possessable_component.gen.ipp"

namespace verse
{
	POSSESSABLE_COMPONENT_IMPL()
	
	void possessable_component::SignalAgentChangeEventInternal(agent_changed_result const& AgentChangedResult) const
	{
		if (subscribable_event_intrnl* Event = Cast<subscribable_event_intrnl>(AgentChangeEvent.Get().GetObject().Get()))
		{
			Event->Signal(FVerseValue(AgentChangedResult));
		}
	}
}