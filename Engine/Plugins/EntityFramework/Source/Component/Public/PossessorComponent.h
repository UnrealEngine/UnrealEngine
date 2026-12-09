// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Entity/Public/Component.h"
#include "SceneGraph.possessor_component.gen.h"

#define UE_API COMPONENT_API

namespace verse
{
	class possessor_component : public component
	{
		POSSESSOR_COMPONENT_DEF();

	public:
		/** Returns the entities currently possessed by the owning agent. */
		const TArray<TNonNullPtr<possessable_component>>& GetPossessedEntities() const { return PossessedEntities.Get(); }

	private:
		
		UE_API void SignalEndPossessEvent(TNonNullPtr<possessable_component> PossessableComponent) const;
		UE_API void SignalBeginPossessEvent(TNonNullPtr<possessable_component> PossessableComponent) const;
		
		TPtr<TArray<TNonNullPtr<possessable_component>>> PossessedEntities;

		TVal<TInterfaceInstance<listenable>> BeginPossessEvent{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
		TVal<TInterfaceInstance<listenable>> EndPossessEvent{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };

	};
}

#undef UE_API