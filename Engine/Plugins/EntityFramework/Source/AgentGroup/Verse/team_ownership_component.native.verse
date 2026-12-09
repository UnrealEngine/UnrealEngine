# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }
using { /Verse.org/SceneGraph }

@doc("An event sent up the scene graph to find the teams that own this entity, directly or through its ancestors.")
@available{MinUploadedAtFNVersion := 4500}
find_owning_teams_event<native><public> := class(scene_event):

    # Native so that C++ can send the event and read what it found.
    @doc("Owning teams found by the event.")
    var<private> OwningTeams<public><native>:[]agent_group_interface(member_info_interface) = array{}

    @doc("Adds `Team` to the event, unless it was already added, so a team that owns more than one entity in the hierarchy is listed once. Called by each entity that replies.")
    Add<public>(Team:agent_group_interface(member_info_interface)):void =
        if (not OwningTeams.Find[Team]):
            set OwningTeams += array{Team}

# Native so that C++ can send it when a team_ownership_component enters or leaves the scene.
@doc("An event sent down the scene graph when an entity's owning team changes. {
     }Receivers should send `find_owning_teams_event` to get their current owning teams, which may be unchanged. {
     }Entities and components are not sent this event when they are added to the scene, so they should also send `find_owning_teams_event` then.")
@available{MinUploadedAtFNVersion := 4500}
owning_team_changed_event<native><public> := class(scene_event):

@doc("Tracks which teams an entity is owned by. {
     }Ownership is intended to be one-way, the `agent_group_interface` does not know the entities it owns. {
     }If a team needs to reference an entity, store the entity on the team itself.")
@available{MinUploadedAtFNVersion := 4500}
team_ownership_component<native><public> := class<final_super>(component):

    # Send owning_team_changed_event down when a component with teams enters or leaves the scene.
    OnAddedToSceneInternal<native><override>():void
    OnRemovingFromSceneInternal<native><override>():void

    @doc("The teams this component's entity is owned by.")
    var<protected> Teams<public><native>:[]agent_group_interface(member_info_interface) = array{}

    # Sends owning_team_changed_event down from this component's entity when the add succeeds.
    @doc("Adds `Team` to this entity's owners. Returns `void` if the add is successful, or an error if it fails.")
    AddTeam<public>(Team:agent_group_interface(member_info_interface))<transacts>:result(void, team_ownership_add_error) =
        if (Teams.Find[Team]):
            return MakeError(team_ownership_add_error{})

        set Teams += array{Team}
        SendDownInternal(owning_team_changed_event{})
        MakeSuccess()

    # Sends owning_team_changed_event down from this component's entity when the remove succeeds.
    @doc("Removes `Team` from this entity's owners. Returns `void` if the remove is successful, or an error if it fails.")
    RemoveTeam<public>(Team:agent_group_interface(member_info_interface))<transacts>:result(void, team_ownership_remove_error) =
        if (not Teams.Find[Team]):
            return MakeError(team_ownership_remove_error{})

        set Teams = for (ExistingTeam : Teams, ExistingTeam <> Team):
            ExistingTeam
        SendDownInternal(owning_team_changed_event{})
        MakeSuccess()

    @doc("Replies to `find_owning_teams_event` by adding this component's teams. {
         }Does not consume the event, so components higher in the hierarchy can also reply.")
    OnReceive<override>(SceneEvent:scene_event):logic =
        if (FindOwningTeamsEvent := find_owning_teams_event[SceneEvent]):
            for (Team : Teams):
                FindOwningTeamsEvent.Add(Team)
        false

    # Native because `entity.SendDown` has the `no_rollback` effect, which a <transacts> function cannot call.
    # The event is sent when the calling transaction commits, so a change that is rolled back is never sent.
    SendDownInternal<private><native>(SceneEvent:scene_event)<transacts>:void

@doc("Returned by `team_ownership_component.AddTeam` when the entity could not be owned by a team.")
@available{MinUploadedAtFNVersion := 4500}
team_ownership_add_error<public> := class<computes>():

@doc("Returned by `team_ownership_component.RemoveTeam` when the entity's owning team could not be removed.")
@available{MinUploadedAtFNVersion := 4500}
team_ownership_remove_error<public> := class<computes>():
