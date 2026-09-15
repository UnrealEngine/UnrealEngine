// Copyright Epic Games, Inc. All Rights Reserved.

#include "SeatComponent.h"

#include "VehicleFramework.seat_component.gen.ipp"

namespace verse
{
	SEAT_COMPONENT_IMPL();

	void seat_component::Enable()
	{
		if (!Enabled.Get())
		{
			Enabled.Set(true, this);
			SignalEnabledChanged();
		}
	}

	void seat_component::Disable()
	{
		if (Enabled.Get())
		{
			Enabled.Set(false, this);
			SignalEnabledChanged();
		}
	}

	TOptional<EVerseTrue> seat_component::IsEnabled()
	{
		return Enabled.Get() ? TOptional<EVerseTrue>{EVerseTrue::Value} : TOptional<EVerseTrue>{};
	}

	void seat_component::SignalEnabledChanged()
	{
		if (subscribable_event_intrnl* Event = Cast<subscribable_event_intrnl>(SeatEnabledChangedEvent.Get().GetObject().Get()))
		{
			Event->Signal(FVerseValue(TNonNullPtr<seat_component>(this)));
		}
	}
}
