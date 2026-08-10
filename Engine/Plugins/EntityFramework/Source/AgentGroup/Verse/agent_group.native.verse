# Copyright Epic Games, Inc. All Rights Reserved.

using { /Verse.org/Native }
using { /Verse.org/Simulation }

@doc("Interface that defines a class as being usable as member info in an agent group")
@available{MinUploadedAtFNVersion := 4000}
member_info_interface<public><native> := interface{}

@available{MinUploadedAtFNVersion := 4000}
@doc("Interface that defines a class as providing an agent group.")
agent_group_interface<public><native>(member_info:subtype(member_info_interface)) := interface<unique>:
    
    @doc("Get the members of this agent group with their member info")
    GetMemberMap<public>()<reads> : [agent]member_info

    @doc("Signalled whenever an agent successfully joins this agent group.{
    }Passes in the agent that joined along with their member_info.")
    AddMemberEvent<public> : listenable(tuple(agent, member_info))

    @doc("Signalled whenever an agent successfully leaves this agent group.{
    }Passes in the agent that left along with their member_info.")
    RemoveMemberEvent<public> : listenable(tuple(agent, member_info))

    @doc("Signalled whenever the MemberInfo class is re-instantiated for a given agent.{
    }Passes in the agent that was updated along with their new member_info.")
    MemberInfoChangeEvent<public> : listenable(tuple(agent, member_info))

@doc("An agent group is defined as a set of agents that share a common ownership.{
}This class stores agents and specific information about each member via the member_info type provided.")
@available{MinUploadedAtFNVersion := 4000}
agent_group<public><native>(member_info:subtype(member_info_interface)) := class<unique>(agent_group_interface(member_info)):
    
    @doc("Get the members of this agent group with their member info")
    GetMemberMap<override><native>()<reads> : [agent]member_info

    @doc("Attempt to add the given agent to this agent group.{
    }This function returns a result that will either succeed or return an error.")
    AddMember<public>(Agent:agent, MemberInfo:member_info)<transacts> : result(void, add_member_error) =
        AddMemberInternal(Agent, MemberInfo)

    # Temporary native implementation of AddMember.
    # Once parametric classes can have mutable data members this will be removed and implemented in full verse inside AddMember.
    AddMemberInternal<epic_internal><final><native>(Agent:agent, MemberInfo:member_info)<transacts> : result(void, add_member_error)

    @doc("Attempt to remove the given agent from this agent group.{
    }This function returns a result that will either succeed or return an error.")
    RemoveMember<public>(Agent:agent)<transacts> : result(void, remove_member_error) =
        RemoveMemberInternal(Agent)

    # Temporary native implementation of RemoveMember.
    # Once parametric classes can have mutable data members this will be removed and implemented in full verse inside RemoveMember.
    RemoveMemberInternal<epic_internal><final><native>(Agent:agent)<transacts> : result(void, remove_member_error)

    @doc("Signalled whenever an agent successfully joins this agent group.{
    }Passes in the agent that joined along with their member_info.")
    AddMemberEvent<override><native><final> : listenable(tuple(agent, member_info)) = subscribable_event_intrnl(tuple(agent, member_info)){}

    @doc("Signalled whenever an agent successfully leaves this agent group.{
    }Passes in the agent that left along with their member_info.")
    RemoveMemberEvent<override><native><final> : listenable(tuple(agent, member_info)) = subscribable_event_intrnl(tuple(agent, member_info)){}

    @doc("Signalled whenever the MemberInfo class is re-instantiated for a given agent.{
    }Passes in the agent that was updated along with their new member_info.")
    MemberInfoChangeEvent<override><native><final> : listenable(tuple(agent, member_info)) = subscribable_event_intrnl(tuple(agent, member_info)){}

    # Temporary native callable method for making an add member result.
    # Once parametric classes can have mutable data members this will be removed and implemented in full verse inside AddMember.
    MakeAddMemberResultInternal<epic_internal><final><native_callable>(IsSuccess:logic) : result(void, add_member_error) =
        if (IsSuccess = true):
            MakeSuccess()
        else:
            MakeError(add_member_error {})

    # Temporary native callable method for making an add member result.
    # Once parametric classes can have mutable data members this will be removed and implemented in full verse inside RemoveMember.
    MakeRemoveMemberResultInternal<epic_internal><final><native_callable>(IsSuccess:logic) : result(void, remove_member_error) =
        if (IsSuccess = true):
            MakeSuccess()
        else:
            MakeError(remove_member_error {})


@available{MinUploadedAtFNVersion := 4000}
@doc("Base class for all errors returned from agent_group.AddMember.")
add_member_error<native><public> := class<computes>():

@available{MinUploadedAtFNVersion := 4000}
@doc("Base class for all errors returned from agent_group.RemoveMember.")
remove_member_error<native><public> := class<computes>():