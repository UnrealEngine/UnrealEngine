# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }
using { /Verse.org/SceneGraph }
using { /Verse.org/Simulation }
using { /Verse.org/Temporary/EpicGamesRestricted/Network }

Occupancy_EnabledToolTip<localizes>:message = "Whether this can be occupied. A disabled occupancy_component is skipped by occupancy searches."

@doc("A component that lets its entity be occupied by one other entity, and possessed by that occupant's agent.")
@available{MinUploadedAtFNVersion := 4400}
occupancy_component<public><native> := class<final_super>(possessable_component, enableable):

    # --- enableable -------------------------------------------------------------------------

    @doc("Enable this, allowing it to be occupied.")
    Enable<native><override>():void

    @doc("Disable this. A disabled occupancy_component cannot be occupied; an existing occupant is left alone.")
    Disable<native><override>():void

    @doc("Succeeds if this is enabled, fails if it's disabled.")
    IsEnabled<native><override>()<decides><transacts>:void

    @doc("Fires when this is enabled or disabled.")
    EnabledChangedEvent<epic_internal><native><final>:listenable(occupancy_component) = subscribable_event_intrnl(occupancy_component){}

    @doc("Whether this can be occupied. A disabled occupancy_component is skipped by occupancy searches.")
    @editable:
        ToolTip := Occupancy_EnabledToolTip
    @category("Occupancy")
    @replicated("RepNotify")
    var Enabled<epic_internal><native>:logic = true

    OnRep_Enabled<private><native>():void

    # --- Occupancy --------------------------------------------------------------------------

    @doc("The entity currently occupying this component.")
    var<private> Occupant<native><public><final>:?entity = false

    @doc("Clear the occupant. No-op when unoccupied.")
    Vacate<public><final>()<transacts>:void =
        if (FormerOccupant := Occupant?):
            CommitVacate(FormerOccupant)

    @doc("Occupies this with NewOccupant. Fails if this this component is disabled, already occupied.")
    Occupy<public><final>(NewOccupant:entity)<decides><transacts>:void =
        IsAvailable[]
        CanOccupy[NewOccupant]
        CommitOccupy[NewOccupant]

    @doc("Reports whether this component can be occupied, i.e. not disabled or already occupied.")
    CanOccupy<public>(NewOccupant:entity)<decides><reads>:void =
        # Occupying transfers control of the occupant to whatever this component is attached to, so a component
        # that would refuse the occupant's possessing agent has to refuse the occupant too.
        if (OccupantPossessable := NewOccupant.GetComponent[possessable_component], PossessingAgent := OccupantPossessable.Agent?):
            CanBePossessedBy[PossessingAgent]

    @doc("Fires when an occupant takes this. Payload is (this component, the occupant entity).")
    OccupiedEvent<public><native><final>:listenable(tuple(occupancy_component,entity)) = subscribable_event_intrnl(tuple(occupancy_component,entity)){}

    @doc("Fires when an occupant leaves. Payload is (this component, the former occupant entity).")
    VacatedEvent<public><native><final>:listenable(tuple(occupancy_component,entity)) = subscribable_event_intrnl(tuple(occupancy_component,entity)){}

    # --- Internal --------------------------------------------------------------------------

    @doc("Commits NewOccupant into this component; on failure Occupant is left untouched.")
    CommitOccupy<epic_internal><native_callable>(NewOccupant:entity)<decides><transacts>:void =
        set Occupant = option{ NewOccupant }
        SignalOccupied(NewOccupant)

    @doc("Succeeds if this can take an occupant right now: enabled and unoccupied. This is the rule an\n{
        } occupancy search uses to pick a candidate and to decide whether to offer a prompt.")
    IsAvailable<epic_internal>()<decides><transacts>:void =
        IsEnabled[]
        not Occupant?

    @doc("Releases FormerOccupant from this component")
    CommitVacate<epic_internal><native_callable>(FormerOccupant:entity)<transacts>:void =
        set Occupant = false
        SignalVacated(FormerOccupant)

    SignalOccupied<private><native>(NewOccupant:entity)<transacts>:void
    SignalVacated<private><native>(FormerOccupant:entity)<transacts>:void
