// Copyright Epic Games, Inc. All Rights Reserved.
// Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

#include "AgentGroup.h"

#include "Agent/VerseAgent.h"
#include "AgentGroup.agent_group.gen.ipp"
#include "AgentGroup.agent_group_interface.gen.ipp"
#include "AgentGroup.add_member_error.gen.ipp"
#include "AgentGroup.member_info_interface.gen.ipp"
#include "AgentGroup.remove_member_error.gen.ipp"
#include "VerseEvent.h"

using namespace verse;

AGENT_GROUP_IMPL()
ADD_MEMBER_ERROR_IMPL()
REMOVE_MEMBER_ERROR_IMPL()

void agent_group::RemoveFromMemberMap(TNonNullPtr<agent> Agent)
{
	MemberMap.Mutate(this, [&Agent](TMap<TNonNullPtr<agent>, TInterfaceInstance<member_info_interface>>& Map)
	{
		Map.Remove(Agent);
	});
}

void agent_group::SignalMemberEvent(const TVal<TInterfaceInstance<listenable>>& Event, TNonNullPtr<agent> Agent, TInterfaceInstance<member_info_interface> MemberInfo)
{
	const TInterfaceInstance<listenable> ListenableInterface = Event.Get();
	if (!ensure(ListenableInterface.GetObject().IsInitialized()))
	{
		return;
	}

	// The events are declared <final> and initialised in Verse to a subscribable_event_intrnl, so anything else
	// here means the binding is wrong rather than that the caller did something unsupported.
	subscribable_event_intrnl* Subscribable = Cast<subscribable_event_intrnl>(ListenableInterface.GetObject().Get());
	if (!ensure(Subscribable))
	{
		return;
	}

	Subscribable->Signal(FVerseValue(tuple<TNonNullPtr<agent>,TInterfaceInstance<member_info_interface>>{Agent, MemberInfo} ));
}

void agent_group::SignalAddMemberEvent(TNonNullPtr<agent> Agent, TInterfaceInstance<member_info_interface> MemberInfo)
{
	SignalMemberEvent(AddMemberEvent, Agent, MemberInfo);
}

void agent_group::SignalRemoveMemberEvent(TNonNullPtr<agent> Agent, TInterfaceInstance<member_info_interface> MemberInfo)
{
	SignalMemberEvent(RemoveMemberEvent, Agent, MemberInfo);
}

void agent_group::SignalMemberInfoChangeEvent(TNonNullPtr<agent> Agent, TInterfaceInstance<member_info_interface> MemberInfo)
{
	SignalMemberEvent(MemberInfoChangeEvent, Agent, MemberInfo);
}
