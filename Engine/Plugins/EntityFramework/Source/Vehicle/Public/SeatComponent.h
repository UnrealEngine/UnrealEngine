// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "PossessableComponent.h"
#include "VerseEvent.h"
#include "VersePointer.h"

#include "VehicleFramework.seat_component.gen.h"

#define UE_API VEHICLE_API

namespace verse
{
	class agent;

	// Generic scene-graph seat: an entity that can be possessed (derives possessable_component).
	class seat_component : public possessable_component
	{
		SEAT_COMPONENT_DEF();

	protected:
		UE_API virtual void Enable();
		UE_API virtual void Disable();
		UE_API TOptional<EVerseTrue> IsEnabled();
		void OnRep_Enabled() { SignalEnabledChanged(); }

		TPtr<bool> Enabled;

	private:
		UE_API void SignalEnabledChanged();

		TVal<TInterfaceInstance<listenable>> SeatEnabledChangedEvent{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
	};
}

#undef UE_API
