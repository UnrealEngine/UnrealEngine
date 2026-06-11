// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "Entity/Public/Component.h"
#include "SceneGraph.agent_changed_result.gen.h"
#include "SceneGraph.possessable_component.gen.h"

#define UE_API COMPONENT_API

namespace verse
{
	struct agent_changed_result
	{
		AGENT_CHANGED_RESULT_BODY()
		TOptional<TNonNullPtr<agent>> CurrentAgent;
		TOptional<TNonNullPtr<agent>> PreviousAgent;
	};

	class possessable_component : public component
	{
		POSSESSABLE_COMPONENT_DEF();

	public:
		/** Returns the agent currently possessing this component */
		const TOptional<TNonNullPtr<agent>>& GetPossessingAgent() const { return Agent.Get(); }

	private:
		UE_API void SignalAgentChangeEventInternal(agent_changed_result const& AgentChangedResult) const;

		TPtr<TOptional<TNonNullPtr<agent>>> Agent;
		TVal<TInterfaceInstance<listenable>> AgentChangeEvent{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
	};
}

#undef UE_API
