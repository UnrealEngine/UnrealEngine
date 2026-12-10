// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "Verse/VerseParty.h"

#include "Agent/VerseAgent.h"
#include "AgentGroup.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Player/VersePlayer.h"
#include "Subsystems/VerseSocialSynergySubsystem.h"

#include "VerseSocialSynergy.gen.ipp"
#include "Social.agent_group_party.gen.ipp"
#include "Social.party_member_info.gen.ipp"

namespace verse
{
	namespace Social
	{
		TInterfaceInstance<agent_group_interface> operator_U_2eGetLocalParty_U(TNonNullPtr<player> InPlayer)
		{
			if (UWorld* World = InPlayer->GetWorld())
			{
				if (UVerseSocialSynergySubsystem* SocialSynergySubsystem = World->GetSubsystem<UVerseSocialSynergySubsystem>())
				{
					if (agent_group_party* Party = SocialSynergySubsystem->GetOrCreateLocalPartyForPlayer(InPlayer->GetPlayerController()))
					{
						return Party;
					}
				}
				else
				{
					checkf(false, TEXT("Calling GetLocalParty from Verse but USocialSynergySubsystem has not been initialized!"));
				}
			}
			
			// if we're here then the situation is likely going to be one of the following:
			// 	a) the subsystem is invalid and we have bigger problems
			//	b) the player is valid but has an invalid world or player controller because they've disconnected from the session
			// in the case it's the latter, we want to intentionally return an empty dummy group.
			// a disconnected player cannot belong to a local party group, so the fact it's empty is not a concern.
			return NewObject<agent_group_party>();
		}
	}
	
	AGENT_GROUP_PARTY_IMPL()
	PARTY_MEMBER_INFO_IMPL()

	void agent_group_party::SetLeaderNetId(const FUniqueNetIdRepl& InLeaderNetId)
	{
		PartyLeaderNetId = InLeaderNetId;
	}
}
