# Copyright Epic Games, Inc. All Rights Reserved.

using { /Verse.org/Native }
using { /Verse.org/SceneGraph }

@doc("A collection of `agent_group_interface` implementors. Implement this to define a set of related teams. {
     }A team can belong to more than one collection.")
@available{MinUploadedAtFNVersion := 4400}
team_collection<native><epic_internal> := interface<unique>:

    # No default, so that each implementation chooses its own. team_collection_component starts empty.
    @doc("The related `agent_group_interface` teams.")
    var<protected> Teams<public>:[]agent_group_interface(member_info_interface)

    @doc("Adds `Team` to this collection. {
         }Returns `void` if the add is successful, or an error if it fails, such as when `Team` is already in this collection.")
    AddTeam<public>(Team:agent_group_interface(member_info_interface))<transacts>:result(void, team_collection_add_error)

    @doc("Removes `Team` from this collection. {
         }Returns `void` if the remove is successful, or an error if it fails, such as when `Team` is not in this collection.")
    RemoveTeam<public>(Team:agent_group_interface(member_info_interface))<transacts>:result(void, team_collection_remove_error)

    # Hidden because `event.Signal` cannot be called from <transacts> functions. Implementers signal through SignalAddTeamEvent and SignalRemoveTeamEvent instead.
    SignalableAddTeamEvent<epic_internal><final>:event(agent_group_interface(member_info_interface)) = event(agent_group_interface(member_info_interface)){}
    SignalableRemoveTeamEvent<epic_internal><final>:event(agent_group_interface(member_info_interface)) = event(agent_group_interface(member_info_interface)){}

    @doc("Signals `AddTeamEvent` with `Team`. Implementers call this after `Team` is successfully added to this collection. {
         }Listeners are signalled when the calling transaction commits, so an add that is rolled back is never signalled.")
    SignalAddTeamEvent<protected><final>(Team:agent_group_interface(member_info_interface))<transacts>:void =
        SignalTeamEventInternal(SignalableAddTeamEvent, Team)

    @doc("Signals `RemoveTeamEvent` with `Team`. Implementers call this after `Team` is successfully removed from this collection. {
         }Listeners are signalled when the calling transaction commits, so a remove that is rolled back is never signalled.")
    SignalRemoveTeamEvent<protected><final>(Team:agent_group_interface(member_info_interface))<transacts>:void =
        SignalTeamEventInternal(SignalableRemoveTeamEvent, Team)

    @doc("Signalled whenever a team is successfully added to this collection. {
         }The event contains the team that was added.")
    AddTeamEvent<public><final>:listenable(agent_group_interface(member_info_interface)) = MakeProxyListenable(SignalableAddTeamEvent)

    @doc("Signalled whenever a team is successfully removed from this collection. {
         }The event contains the team that was removed.")
    RemoveTeamEvent<public><final>:listenable(agent_group_interface(member_info_interface)) = MakeProxyListenable(SignalableRemoveTeamEvent)

    # C++ cannot read an interface's fields, so it reads `Teams` through this instead.
    GetTeamsInternal<epic_internal><final><native_callable>()<reads>:[]agent_group_interface(member_info_interface) = Teams

# C++, because `event.Signal` has the `no_rollback` effect, which a <transacts> function cannot call.
# The event is signalled when the calling transaction commits, so a change that is rolled back is never signalled.
@available{MinUploadedAtFNVersion := 4400}
SignalTeamEventInternal<native><epic_internal>(Event:event(agent_group_interface(member_info_interface)), Team:agent_group_interface(member_info_interface))<transacts>:void

@doc("Returned by `team_collection.AddTeam` when a team could not be added to the collection.")
@available{MinUploadedAtFNVersion := 4400}
team_collection_add_error<epic_internal> := class<computes>():

@doc("Returned by `team_collection.RemoveTeam` when a team could not be removed from the collection.")
@available{MinUploadedAtFNVersion := 4400}
team_collection_remove_error<epic_internal> := class<computes>():

@doc("An event sent up the scene graph to find team collections. {
     }Each `team_collection` that receives the event replies with `Add`.")
@available{MinUploadedAtFNVersion := 4400}
find_team_collection_event<epic_internal> := class(scene_event):

    @doc("Team collections found by the event.")
    var<private> TeamCollections<public>:[]team_collection = array{}

    @doc("Adds `TeamCollection` to the event, unless it was already added, so each collection is listed once. Called by each entity that replies.")
    Add<public>(TeamCollection:team_collection):void =
        if (not TeamCollections.Find[TeamCollection]):
            set TeamCollections += array{TeamCollection}

@doc("A team collection that lives on an entity.")
@available{MinUploadedAtFNVersion := 4400}
team_collection_component<native><epic_internal> := class<final_super>(component, team_collection):

    var Teams<override>:[]agent_group_interface(member_info_interface) = array{}

    @doc("Adds `Team` to this collection. Override to limit which teams the collection accepts, such as capping it at two teams.")
    AddTeam<override>(Team:agent_group_interface(member_info_interface))<transacts>:result(void, team_collection_add_error) =
        if (Teams.Find[Team]):
            return MakeError(team_collection_add_error{})

        set Teams += array{Team}
        SignalAddTeamEvent(Team)
        MakeSuccess()

    @doc("Removes `Team` from this collection.")
    RemoveTeam<override>(Team:agent_group_interface(member_info_interface))<transacts>:result(void, team_collection_remove_error) =
        if (not Teams.Find[Team]):
            return MakeError(team_collection_remove_error{})

        set Teams = for (ExistingTeam : Teams, ExistingTeam <> Team):
            ExistingTeam
        SignalRemoveTeamEvent(Team)
        MakeSuccess()

    @doc("Replies to `find_team_collection_event` by adding this collection. {
         }Does not consume the event, so collections higher in the hierarchy can also reply.")
    OnReceive<override>(SceneEvent:scene_event):logic =
        if (FindTeamCollectionEvent := find_team_collection_event[SceneEvent]):
            FindTeamCollectionEvent.Add(Self)
        false
