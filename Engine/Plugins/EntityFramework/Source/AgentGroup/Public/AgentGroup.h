// Copyright Epic Games, Inc. All Rights Reserved.

#pragma once

#include "AgentGroup.agent_group.gen.h"
#include "AgentGroup.agent_group_interface.gen.h"
#include "AgentGroup.add_member_error.gen.h"
#include "AgentGroup.member_info_interface.gen.h"
#include "AgentGroup.remove_member_error.gen.h"
#include "Result.h"
#include "UObject/Object.h"

namespace verse
{
	class listenable;
	class agent;

	class agent_group : public UObject
	{
		AGENT_GROUP_DEF();

	public:
		
		/**
		 * @return A copy of the internal member map.
		 */
		[[nodiscard]] TMap<TNonNullPtr<agent>,TInterfaceInstance<member_info_interface>> GetMemberMap() const
		{
			return MemberMap;
		}
		
		/**
		 * @return An immutable reference to the internal member map.
		 */
		[[nodiscard]] const TMap<TNonNullPtr<agent>,TInterfaceInstance<member_info_interface>>& GetMemberMapRef() const
		{
			return MemberMap;
		}
		
		/* Temporary native implementations. These will be pure verse once vars in parametric members exists. */
		AGENTGROUP_API TInterfaceInstance<result> AddMemberInternal(TNonNullPtr<agent> Agent, TInterfaceInstance<member_info_interface> MemberInfo);
		AGENTGROUP_API TInterfaceInstance<result> RemoveMemberInternal(TNonNullPtr<agent> Agent);
		
	private:
		
		/**
		 * Native implementation of the map. Note this is temporary until vars in parametric members exists. 
		 */
		TMap<TNonNullPtr<agent>,TInterfaceInstance<member_info_interface>> MemberMap;
		
		/* VNI stubs for events */
		TVal<TInterfaceInstance<listenable>> AddMemberEvent{EDefaultConstructNonNullPtr::UnsafeDoNotUse};
		TVal<TInterfaceInstance<listenable>> RemoveMemberEvent{EDefaultConstructNonNullPtr::UnsafeDoNotUse};
		TVal<TInterfaceInstance<listenable>> MemberInfoChangeEvent{EDefaultConstructNonNullPtr::UnsafeDoNotUse};
		
	};

	class add_member_error : public UObject
    {
    	ADD_MEMBER_ERROR_DEF();
    };

	class remove_member_error : public UObject
	{
		REMOVE_MEMBER_ERROR_DEF();
	};
}
