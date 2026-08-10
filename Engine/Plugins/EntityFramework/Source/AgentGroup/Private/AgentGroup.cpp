// Copyright Epic Games, Inc. All Rights Reserved.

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

TInterfaceInstance<result> agent_group::AddMemberInternal(TNonNullPtr<agent> Agent, TInterfaceInstance<member_info_interface> MemberInfo)
{
	// Do we need AddMemberEvent or UpdateMemberEvent
	bool bMemberExists = MemberMap.Contains(Agent);
	
	const TInterfaceInstance<listenable> ListenableInterface = bMemberExists ? MemberInfoChangeEvent.Get() : AddMemberEvent.Get();
	TIfNoRuntimeError<TInterfaceInstance<result>> ReturnValue;
	if (ensure(ListenableInterface.GetObject().IsInitialized()))
	{
		if (subscribable_event_intrnl* Subscribable = Cast<subscribable_event_intrnl>(ListenableInterface.GetObject().Get()))
		{
			MemberMap.Add(Agent, MemberInfo);
			Subscribable->Signal(FVerseValue(tuple<TNonNullPtr<agent>,TInterfaceInstance<member_info_interface>>{Agent, MemberInfo} ));
			ReturnValue = MakeAddMemberResultInternal(FExecutionContext::GetActiveContext(), true);
		}
	}
	if (!ReturnValue.IsSet())
	{
		ReturnValue = MakeAddMemberResultInternal(FExecutionContext::GetActiveContext(), false);
	}
	check(ReturnValue.GetNativeCallResult() == EVerseNativeCallResult::Valid);
	return ReturnValue.GetValue();
}

TInterfaceInstance<result> agent_group::RemoveMemberInternal(TNonNullPtr<agent> Agent)
{
	TIfNoRuntimeError<TInterfaceInstance<result>> ReturnValue;
	if (MemberMap.Contains(Agent))
	{
		//Take a copy here not a ref as we're about to remove it from the map.
		TInterfaceInstance<member_info_interface> const MemberInfo = MemberMap[Agent];
		const TInterfaceInstance<listenable> ListenableInterface = RemoveMemberEvent.Get();
		if (ensure(ListenableInterface.GetObject().IsInitialized()))
		{
			if (subscribable_event_intrnl* Subscribable = Cast<subscribable_event_intrnl>(ListenableInterface.GetObject().Get()))
			{
				MemberMap.Remove(Agent);
				Subscribable->Signal(FVerseValue(tuple<TNonNullPtr<agent>,TInterfaceInstance<member_info_interface>>{Agent, MemberInfo} ));
				ReturnValue = MakeRemoveMemberResultInternal(FExecutionContext::GetActiveContext(), true);
			}
		}
		if (!ReturnValue.IsSet())
		{
			ReturnValue = MakeRemoveMemberResultInternal(FExecutionContext::GetActiveContext(), false);
		}
	}
	else
	{
		//If the member map does not contain the agent, return success as the end result is the same.
		ReturnValue = MakeRemoveMemberResultInternal(FExecutionContext::GetActiveContext(), true);
	}
	check(ReturnValue.GetNativeCallResult() == EVerseNativeCallResult::Valid);
	return ReturnValue.GetValue();
}

