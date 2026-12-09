// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "OccupancyComponent.h"

#include "Entity/Public/Entity.h"
#include "VerseEvent.h"

#include "SceneGraph.occupancy_component.gen.ipp"

namespace verse
{
	OCCUPANCY_COMPONENT_IMPL();

	void occupancy_component::Enable()
	{
		if (!Enabled.Get())
		{
			Enabled.Set(true, this);
			SignalEnabledChanged();
		}
	}

	void occupancy_component::Disable()
	{
		if (Enabled.Get())
		{
			Enabled.Set(false, this);
			SignalEnabledChanged();
		}
	}

	TOptional<EVerseTrue> occupancy_component::IsEnabled()
	{
		return Enabled.Get() ? TOptional<EVerseTrue>{EVerseTrue::Value} : TOptional<EVerseTrue>{};
	}

	void occupancy_component::NotifyOccupied(TNonNullPtr<entity> NewOccupant)
	{
		Occupant.Set(TOptional<TNonNullPtr<entity>>(NewOccupant), this);
		SignalOccupied(NewOccupant);
	}

	void occupancy_component::NotifyVacated()
	{
		const TOptional<TNonNullPtr<entity>> PreviousOccupant = Occupant.Get();

		// Clear unconditionally - even with nothing recorded, this component is now empty.
		Occupant.Set(TOptional<TNonNullPtr<entity>>(), this);

		if (PreviousOccupant.IsSet())
		{
			SignalVacated(*PreviousOccupant);
		}
	}

	void occupancy_component::SignalEnabledChanged()
	{
		if (subscribable_event_intrnl* Event = Cast<subscribable_event_intrnl>(EnabledChangedEvent.Get().GetObject().Get()))
		{
			Event->Signal(FVerseValue(TNonNullPtr<occupancy_component>(this)));
		}
	}

	void occupancy_component::SignalOccupied(TNonNullPtr<entity> NewOccupant)
	{
		SignalOccupancyEvent(OccupiedEvent, NewOccupant);
	}

	void occupancy_component::SignalVacated(TNonNullPtr<entity> FormerOccupant)
	{
		SignalOccupancyEvent(VacatedEvent, FormerOccupant);
	}

	void occupancy_component::SignalOccupancyEvent(TVal<TInterfaceInstance<listenable>>& Event, TNonNullPtr<entity> OccupantEntity)
	{
		if (subscribable_event_intrnl* Sink = Cast<subscribable_event_intrnl>(Event.Get().GetObject().Get()))
		{
			Sink->Signal(FVerseValue(verse::tuple<TNonNullPtr<occupancy_component>, TNonNullPtr<verse::entity>>{
				TNonNullPtr<occupancy_component>(this), OccupantEntity}));
		}
	}
}
