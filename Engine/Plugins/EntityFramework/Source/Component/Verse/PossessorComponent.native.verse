# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }
using { /Verse.org/SceneGraph }
using { /Verse.org/Simulation }
using { /Verse.org/Temporary/EpicGamesRestricted/Network }

@doc("Agent component to manage possessed entities.")
@hide_in_editor
possessor_component<native><internal> := class<final_super>(component):
    
    @doc("All entities possessed by this agent.")
    @replicated("")
    var<private> PossessedEntities<native><internal> : []possessable_component = array{}

    @doc("Event that will fire when a new entity is possessed.")
    BeginPossessEvent<native><internal> : listenable(possessable_component) = subscribable_event_intrnl(possessable_component){}

    @doc("Event that will fire when an entity is unpossessed.\n{
    } Entities are automatically unpossessed when removed from the scene")
    EndPossessEvent<native><internal> : listenable(possessable_component) = subscribable_event_intrnl(possessable_component){}

    @doc("Possess an entity. Fails if PossessableComponent.CanBePossessedBy[Self] fails.")
    BeginPossess<native_callable><internal>(PossessableComponent:possessable_component)<decides><transacts>:void =
        if:
            Agent:=agent[Entity]
            PossessableComponent.CanBePossessedBy[Agent]
        then:
            if(not IsEntityPossessed[PossessableComponent]):
                set PossessedEntities += array{ PossessableComponent }
                PreviousAgent := PossessableComponent.Agent
                PossessableComponent.BeginPossess(Agent)
                SignalBeginPossessEvent(PossessableComponent)
                PossessableComponent.SignalAgentChangeEvent(PreviousAgent)
        else:
            false?

    @doc("Unpossess an entity.")
    EndPossess<native_callable><internal>(PossessableComponent:possessable_component)<transacts>:void =
        if(IsEntityPossessed[PossessableComponent]):
            if (NewPossessedEntities := PossessedEntities.RemoveFirstElement[PossessableComponent]):
                set PossessedEntities = NewPossessedEntities
            PreviousAgent := PossessableComponent.Agent
            PossessableComponent.EndPossess()
            SignalEndPossessEvent(PossessableComponent)
            PossessableComponent.SignalAgentChangeEvent(PreviousAgent)
    
    @doc("Checks if an entity is possessed.")
    IsEntityPossessed<native_callable><internal>(PossessableComponent:possessable_component)<decides><reads>:void =
        if (not PossessedEntities.Find[PossessableComponent]):
            false?

    @doc("Signals the BeginPossessEvent.")
    SignalBeginPossessEvent<native><internal>(PossessableComponent:possessable_component)<transacts>:void

    @doc("Signals the EndPossessEvent.")
    SignalEndPossessEvent<native><internal>(PossessableComponent:possessable_component)<transacts>:void
    
# Extension functions for agents    
    
@doc("All entities possessed by this agent.")
(InAgent:agent).GetPossessedEntities<public>()<reads>:[]possessable_component =
    if (PossessorComponent:=InAgent.GetComponent[possessor_component]):
        return PossessorComponent.PossessedEntities
    else:
        return array{}

@doc("Checks if an entity is possessed.")
(InAgent:agent).IsEntityPossessed<public>(PossessableComponent:possessable_component)<decides><reads>:void =
    InAgent.GetComponent[possessor_component].IsEntityPossessed[PossessableComponent]
       
@doc("Gets the possessor_component of the agent, and creates a transient one if it does not exist.")
(InAgent:agent).GetOrCreatePossessorComponent<native><internal>()<transacts><decides>:possessor_component
@doc("Adds the possessor_component that BeginPossess needs to the agent; does nothing if it already has one. Native because an agent refuses components added from Verse, which is how the possess-event accessors create it.")
(InAgent:agent).AddPossessorComponent<native><epic_internal>():void

@doc("Possess an entity. Fails if PossessableComponent.CanBePossessedBy[Self] fails.")
(InAgent:agent).BeginPossess<epic_internal>(PossessableComponent:possessable_component)<decides><transacts>:void =
    InAgent.GetOrCreatePossessorComponent[].BeginPossess[PossessableComponent]

@doc("Unpossess an entity.")   
(InAgent:agent).EndPossess<epic_internal>(PossessableComponent:possessable_component)<transacts>:void =
    if (PossessorComponent:=InAgent.GetComponent[possessor_component]):
        PossessorComponent.EndPossess(PossessableComponent)
        
@doc("Event that will fire when a new entity is possessed.")
(InAgent:agent).GetBeginPossessEvent<epic_internal>():listenable(possessable_component) =
    if (PossessorComponent:=InAgent.GetComponent[possessor_component]):
        return PossessorComponent.BeginPossessEvent
    else:
        PossessorComponent:possessor_component=possessor_component{Entity := InAgent}
        InAgent.AddComponents(array{PossessorComponent})
        return PossessorComponent.BeginPossessEvent
        
@doc("Event that will fire when an entity is unpossessed.\n{
    } Entities are automatically unpossessed when removed from the scene")
(InAgent:agent).GetEndPossessEvent<epic_internal>():listenable(possessable_component) =
    if (PossessorComponent:=InAgent.GetComponent[possessor_component]):
        return PossessorComponent.EndPossessEvent
    else:
        PossessorComponent:possessor_component=possessor_component{Entity := InAgent}
        InAgent.AddComponents(array{PossessorComponent})
        return PossessorComponent.EndPossessEvent
