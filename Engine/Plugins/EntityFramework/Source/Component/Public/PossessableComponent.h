// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "Delegates/Delegate.h"
#include "Entity/Public/Component.h"
#include "SceneGraph.agent_changed_result.gen.h"
#include "SceneGraph.possessable_component.gen.h"

#define UE_API COMPONENT_API

class APlayerState;

namespace verse
{
	class player;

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

		/** This machine's APlayerState of the possessing player; null when unpossessed, possessed by a non-player agent, or the player is not resolvable here yet. */
		UE_API APlayerState* ResolvePossessingPlayerState(player** OutPlayer = nullptr) const;

		DECLARE_MULTICAST_DELEGATE_OneParam(FOnSceneMembershipChanged, possessable_component&);

		/** Every world, on server and clients: a possessable entered its world's scene. */
		UE_API static FOnSceneMembershipChanged& OnAddedToSceneNative();

		/** Every world, on server and clients: a possessable is about to leave its world's scene; GetWorld() is still valid. */
		UE_API static FOnSceneMembershipChanged& OnRemovingFromSceneNative();

	protected:
		UE_API virtual void OnAddedToSceneInternal() override;
		UE_API virtual void OnRemovingFromSceneInternal() override;

	private:
		UE_API void SignalAgentChangeEventInternal(agent_changed_result const& AgentChangedResult) const;

		TPtr<TOptional<TNonNullPtr<agent>>> Agent;
		TVal<TInterfaceInstance<listenable>> AgentChangeEvent{ EDefaultConstructNonNullPtr::UnsafeDoNotUse };
	};
}

#undef UE_API
