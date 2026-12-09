// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "PossessableComponent.h"
#include "Agent/VerseAgent.h"
#include "Engine/World.h"
#include "GameFramework/Controller.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerState.h"
#include "Player/VersePlayer.h"
#include "VerseEvent.h"
#include "SceneGraph.agent_changed_result.gen.ipp"
#include "SceneGraph.possessable_component.gen.ipp"

namespace verse
{
	POSSESSABLE_COMPONENT_IMPL()

	APlayerState* possessable_component::ResolvePossessingPlayerState(player** OutPlayer) const
	{
		/** The replicated Agent can land set-but-null before the agent entity exists on a client. */
		const TOptional<TNonNullPtr<agent>>& PossessingAgent = GetPossessingAgent();
		player* Player = PossessingAgent.IsSet() ? Cast<player>(PossessingAgent.GetValue().Get()) : nullptr;
		if (OutPlayer != nullptr)
		{
			*OutPlayer = Player;
		}
		if (Player == nullptr)
		{
			return nullptr;
		}

		if (const AController* Controller = Player->GetController())
		{
			if (Controller->PlayerState != nullptr)
			{
				return Controller->PlayerState;
			}
		}

		/** An observer has no controller for another player but has its APlayerState; invalid net ids compare equal, so they must not match. */
		const FUniqueNetIdRepl& NetId = Player->GetNetId();
		if (!NetId.IsValid())
		{
			return nullptr;
		}
		const UWorld* World = GetWorld();
		const AGameStateBase* GameState = World ? World->GetGameState() : nullptr;
		return GameState ? GameState->GetPlayerStateFromUniqueNetId(NetId) : nullptr;
	}

	possessable_component::FOnSceneMembershipChanged& possessable_component::OnAddedToSceneNative()
	{
		static FOnSceneMembershipChanged Delegate;
		return Delegate;
	}

	possessable_component::FOnSceneMembershipChanged& possessable_component::OnRemovingFromSceneNative()
	{
		static FOnSceneMembershipChanged Delegate;
		return Delegate;
	}

	void possessable_component::OnAddedToSceneInternal()
	{
		component::OnAddedToSceneInternal();
		OnAddedToSceneNative().Broadcast(*this);
	}

	void possessable_component::OnRemovingFromSceneInternal()
	{
		OnRemovingFromSceneNative().Broadcast(*this);
		component::OnRemovingFromSceneInternal();
	}

	void possessable_component::SignalAgentChangeEventInternal(agent_changed_result const& AgentChangedResult) const
	{
		if (subscribable_event_intrnl* Event = Cast<subscribable_event_intrnl>(AgentChangeEvent.Get().GetObject().Get()))
		{
			Event->Signal(FVerseValue(AgentChangedResult));
		}
	}
}
