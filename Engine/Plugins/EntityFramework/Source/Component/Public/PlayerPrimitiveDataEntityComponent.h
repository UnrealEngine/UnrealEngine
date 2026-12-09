// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Component.h"
#include "VersePredictsTypes.h"

#include "SceneGraph.player_primitive_data_component.gen.h"

namespace verse {

	class listenable;
	class player_primitive_data_payload;
	class subscribable_event_intrnl;

	// Hosts the events and dispatch logic for player primitive data. Looks up the sibling mesh_component to write its CPD.
	class player_primitive_data_component : public component
	{
		PLAYER_PRIMITIVE_DATA_COMPONENT_DEF();

	public:

		COMPONENT_API virtual void OnInitializedInternal() override;
		COMPONENT_API virtual void OnBeginSimulation() override;
		COMPONENT_API virtual void OnPredictsClientSetObjectID() override;

	protected:

		void OnPredictsFuncRegistered(const FPredictsFuncRegistration& Reg);
		COMPONENT_API void RecomputePlayerPrimitiveData(TNonNullPtr<verse::player_primitive_data_payload> UserData);

		TVal<TNonNullPtr<subscribable_event_intrnl>> PlayerPrimitiveDataTransportEvent{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
		TVal<TInterfaceInstance<verse::listenable>> ComputePlayerPrimitiveDataEvent{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };

		// Listener entries in the predicts module are keyed by the ContextObject (here, PlayerPrimitiveDataTransportEvent)
		// and reaped when that UObject is garbage-collected. PlayerPrimitiveDataTransportEvent is a sub-object of this
		// component, so we never need an explicit Remove call.
		FDelegateHandle OnPredictsFuncRegisteredHandle;
	};

} // verse
