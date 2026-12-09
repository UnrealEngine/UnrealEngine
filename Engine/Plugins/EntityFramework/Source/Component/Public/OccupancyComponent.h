// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "PossessableComponent.h"
#include "VerseEvent.h"
#include "VersePointer.h"

#include "SceneGraph.occupancy_component.gen.h"

#define UE_API COMPONENT_API

namespace verse
{
	class entity;

	// A possessable component that lets its entity hold exactly one occupant entity.
	class occupancy_component : public possessable_component
	{
		OCCUPANCY_COMPONENT_DEF();

	public:
		/** Returns the entity currently occupying this component, if any. */
		const TOptional<TNonNullPtr<entity>>& GetOccupant() const { return Occupant.Get(); }

	protected:
		UE_API virtual void Enable();
		UE_API virtual void Disable();
		UE_API TOptional<EVerseTrue> IsEnabled();
		void OnRep_Enabled() { SignalEnabledChanged(); }

		/** Records NewOccupant and fires OccupiedEvent. For subclasses whose occupancy is driven externally. */
		UE_API void NotifyOccupied(TNonNullPtr<entity> NewOccupant);

		/** Clears Occupant and fires VacatedEvent for whoever was recorded */
		UE_API void NotifyVacated();

		TPtr<bool> Enabled;
		TPtr<TOptional<TNonNullPtr<entity>>> Occupant;

	private:
		UE_API void SignalEnabledChanged();
		UE_API void SignalOccupied(TNonNullPtr<entity> NewOccupant);
		UE_API void SignalVacated(TNonNullPtr<entity> FormerOccupant);
		UE_API void SignalOccupancyEvent(TVal<TInterfaceInstance<listenable>>& Event, TNonNullPtr<entity> OccupantEntity);

		TVal<TInterfaceInstance<listenable>> EnabledChangedEvent{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
		TVal<TInterfaceInstance<listenable>> OccupiedEvent{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
		TVal<TInterfaceInstance<listenable>> VacatedEvent{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
	};
}

#undef UE_API
