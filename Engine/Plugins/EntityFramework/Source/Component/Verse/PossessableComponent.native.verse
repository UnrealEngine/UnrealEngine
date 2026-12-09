# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }
using { /Verse.org/SceneGraph }
using { /Verse.org/Simulation }
using { /Verse.org/Temporary/EpicGamesRestricted/Network }

@doc("Payload of the AgentChangeEvent. Contains the previous and the current possessing agent.")
agent_changed_result<native><epic_internal> := struct:
    PreviousAgent<native>:?agent = false
    CurrentAgent<native>:?agent = false

@doc("Marks an entity that can be possessed by an agent.")
@hide_in_editor
possessable_component<native><public> := class<final_super><epic_internal>(component):
    @doc("Which agent is this entity currently possessed by.")
    # Replicated so every client knows whose input drives the entity, the owner and every observer alike.
    @replicated("RepNotify")
    var<private> Agent<native><public><final>:?agent = false

    # Local snapshot for the previous-agent payload of client replication notifications.
    var LastReplicatedAgent<private>:?agent = false

    OnRep_Agent<private>():void =
        PreviousAgent := LastReplicatedAgent
        set LastReplicatedAgent = Agent
        SignalAgentChangeEvent(PreviousAgent)

    OnEndSimulation<override>():void=
        (super:)OnEndSimulation()
        if(PossessorComponent := Agent?.GetComponent[possessor_component]):
            PossessorComponent.EndPossess(Self)

    @doc("Notify when the possessing agent changes.")
    AgentChangeEvent<native><epic_internal><final>:listenable(agent_changed_result) = subscribable_event_intrnl(agent_changed_result){}

    @doc("Entity's opinion on whether it can be possessed by a specific agent.\n{
    } By default it fails if the entity is already possessed.")
    CanBePossessedBy<native_callable><epic_internal>(AgentToCheck:agent)<decides><reads>:void =
        if(PossessingAgent := Agent?):
            false?

    @doc("Internal function to call when possessing for updating status and triggering the AgentChangeEvent.")
    BeginPossess<epic_internal><final>(NewPossessingAgent:agent)<transacts>:void =
        set Agent = option{ NewPossessingAgent }

    @doc("Internal function to call when unpossessing for updating status and triggering the AgentChangeEvent.")
    EndPossess<epic_internal><final>()<transacts>:void =
        set Agent = false

    @doc("Signals the AgentChangeEvent.")
    SignalAgentChangeEvent<epic_internal><final>(PreviousAgent:?agent)<transacts>:void =
        SignalAgentChangeEventInternal(agent_changed_result{ PreviousAgent := PreviousAgent, CurrentAgent := Agent})
    
    @doc("Internal function that signals the AgentChangeEvent.")
    SignalAgentChangeEventInternal<native><epic_internal><final>(AgentChangedResult:agent_changed_result)<transacts>:void
