// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PossessorComponent.h"
#include "Agent/VerseAgent.h"
#include "Entity.h"
#include "PossessableComponent.h"
#include "VerseEvent.h"

#include "Component.gen.h"

#include "SceneGraph.possessor_component.gen.ipp"

namespace verse
{
	TOptional<TNonNullPtr<possessor_component>> SceneGraph::operator_U_2eGetOrCreatePossessorComponent_U(TNonNullPtr<agent> InAgent)
	{
		if (possessor_component* PossessorComponent = UE::SceneGraphAPI::GetOrCreateTransientComponentByType<possessor_component>(InAgent.Get()))
		{
			return TNonNullPtr<possessor_component>(PossessorComponent);
		}
		return NullOpt;
	}

	POSSESSOR_COMPONENT_IMPL()

	void SceneGraph::operator_U_2eAddPossessorComponent_U(TNonNullPtr<agent> InAgent)
	{
		/** The native path FPossessableComponentBridge uses, which agent::AddComponents does not guard. */
		InAgent->GetOrCreateComponentByType<possessor_component>();
	}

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
