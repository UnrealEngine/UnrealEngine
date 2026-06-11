// Copyright Epic Games, Inc. All Rights Reserved.

#include "PossessorComponent.h"
#include "PossessableComponent.h"
#include "VerseEvent.h"
#include "SceneGraph.possessor_component.gen.ipp"

namespace verse
{
	POSSESSOR_COMPONENT_IMPL()
	
	void possessor_component::SignalEndPossessEvent(TNonNullPtr<possessable_component> PossessableComponent) const
	{
		if (subscribable_event_intrnl* Event = Cast<subscribable_event_intrnl>(EndPossessEvent.Get().GetObject().Get()))
		{
			Event->Signal(FVerseValue(PossessableComponent));
		}
	}

	void possessor_component::SignalBeginPossessEvent(TNonNullPtr<possessable_component> PossessableComponent) const
	{
		if (subscribable_event_intrnl* Event = Cast<subscribable_event_intrnl>(BeginPossessEvent.Get().GetObject().Get()))
		{
			Event->Signal(FVerseValue(PossessableComponent));
		}
	}
}