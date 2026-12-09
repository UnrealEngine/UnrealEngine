// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

	/**
	 * An agent group is a set of agents that share a common ownership, along with per-member info.
	 *
	 * Membership is managed in agent_group.native.verse, so that the VM keeps each member_info alive for as
	 * long as the membership exists. What remains here is the backing storage that Verse binds to, plus the
	 * VNI event stubs and the helpers that signal them.
	 */
	class agent_group : public UObject
	{
		AGENT_GROUP_DEF();

	public:
		
		/**
		 * @return An immutable reference to the member map. This is Verse VM storage, so the reference is only
		 * valid until the next membership mutation - copy out of it if you need to hold on to the contents.
		 */
		[[nodiscard]] const TMap<TNonNullPtr<agent>, TInterfaceInstance<member_info_interface>>& GetMemberMapRef() const
		{
			return MemberMap.Get();
		}

	private:
		
		/** This group's members. Declared in agent_group.native.verse and bound here. */
		TPtr<TMap<TNonNullPtr<agent>, TInterfaceInstance<member_info_interface>>> MemberMap;

		/**
		 * Drop Agent from MemberMap. Called by Verse RemoveMember() to efficiently modify MemberMap.
		 * Note: This should not be exposed to remove a member via external code; use RemoveMemberInternal
		 * (declared in agent_group.native.verse) to ensure events get signaled.
		 * Exported because VNI emits this function's dispatch thunk into every module that references agent_group.
		 */
		AGENTGROUP_API void RemoveFromMemberMap(TNonNullPtr<agent> Agent);

		/**
		 * Signal the corresponding event. Delivery is best effort: an event that is uninitialised or not
		 * signalable is ensured on and dropped, and the calling Verse function still reports success.
		 * Exported as above.
		 */
		AGENTGROUP_API void SignalAddMemberEvent(TNonNullPtr<agent> Agent, TInterfaceInstance<member_info_interface> MemberInfo);
		AGENTGROUP_API void SignalRemoveMemberEvent(TNonNullPtr<agent> Agent, TInterfaceInstance<member_info_interface> MemberInfo);
		AGENTGROUP_API void SignalMemberInfoChangeEvent(TNonNullPtr<agent> Agent, TInterfaceInstance<member_info_interface> MemberInfo);

		void SignalMemberEvent(const TVal<TInterfaceInstance<listenable>>& Event, TNonNullPtr<agent> Agent, TInterfaceInstance<member_info_interface> MemberInfo);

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
