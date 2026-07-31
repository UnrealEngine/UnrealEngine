// Copyright Epic Games, Inc. All Rights Reserved.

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
			}
			
			// we have to return a valid something here due to TInterfaceInstance not allowing for returning nullptr.
			// in the very unlikely scenario that the subsystem is invalid, return a new dummy group.
			// we also have a check here, as this is likely uncovering a bug condition that needs to be investigated.
			checkNoEntry();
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
