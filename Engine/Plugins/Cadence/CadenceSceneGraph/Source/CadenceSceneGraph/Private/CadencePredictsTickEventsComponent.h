// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Component.h"
#include "VerseEvent.h"

#include "Cadence.predicts_tick_events_component.gen.h"

namespace verse
{
	/** Holds an entity's TickPredicts event as a <predicts> field, so it replicates with the entity. UCadencePredictsTickSubsystem signals it once per Cadence frame. */
	class predicts_tick_events_component : public component
	{
		PREDICTS_TICK_EVENTS_COMPONENT_DEF()

	public:
		/** Server: runs the subscribers. Client: runs the replicated <predicts> subscribers, once the server's event has replicated. */
		void SignalTickPredicts(double DeltaSeconds);

		TVal<TInterfaceInstance<verse::listenable>> TickEvent{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };

	protected:
		virtual void OnBeginSimulationInternal() override;
		virtual void OnEndSimulationInternal() override;
	};
}
