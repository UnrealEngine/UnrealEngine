# Copyright Epic Games, Inc. All Rights Reserved.

using { /Verse.org/Native }
using { /Verse.org/SceneGraph }
using { /Verse.org/Simulation }
using { /Verse.org/Temporary/EpicGamesRestricted/Network } # @replicated

Seat_EnabledToolTip<localizes>:message = "Whether this seat can be occupied. A disabled seat is skipped by the entry seat search."

@doc("A generic seat (derives possessable_component)")
@available{MinUploadedAtFNVersion := 4400}
seat_component<public><native> := class<final_super>(possessable_component, enableable):

    Enable<native><override>():void
    Disable<native><override>():void
    IsEnabled<native><override>()<decides><transacts>:void

    @doc("Fires when this seat is enabled or disabled.")
    SeatEnabledChangedEvent<public><native><final>:listenable(seat_component) = subscribable_event_intrnl(seat_component){}

    @doc("Whether this seat can be occupied. A disabled seat is skipped by the entry seat search.")
    @editable:
        ToolTip := Seat_EnabledToolTip
    @category("Seat")
    @replicated("RepNotify")
    var Enabled<epic_internal><native>:logic = true

    OnRep_Enabled<private><native>():void
