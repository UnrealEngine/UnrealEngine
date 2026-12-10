// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#pragma once

#include "AgentGroup.h"
#include "GameFramework/OnlineReplStructs.h"
#include "VerseSocialSynergy.gen.h"
#include "Social.agent_group_party.gen.h"
#include "Social.party_member_info.gen.h"

class APlayerController;

namespace verse
{
	namespace Social
	{
		TInterfaceInstance<agent_group_interface> operator_U_2eGetLocalParty_U(TNonNullPtr<player> InPlayer);
	}
	
	class party_member_info : public UObject
	{
		PARTY_MEMBER_INFO_DEF()
	};
	
	class agent_group_party : public agent_group
	{
		AGENT_GROUP_PARTY_DEF()
		
	public:
		
		void SetLeaderNetId(const FUniqueNetIdRepl& InLeaderNetId);
		const FUniqueNetIdRepl& GetLeaderNetId() const { return PartyLeaderNetId; }
		
	private:
		
		UPROPERTY(Transient)
		FUniqueNetIdRepl PartyLeaderNetId;
		
	};
}
