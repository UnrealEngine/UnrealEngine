# Copyright Epic Games, Inc. All Rights Reserved.

using { /Verse.org/Native }
using { /Verse.org/SceneGraph }

@doc("Holds an entity's TickPredicts event as a <predicts> field, so the event replicates with the entity and clients can signal it. Added by GetTickPredictsEvent.")
@available{MinUploadedAtFNVersion := 4000}
predicts_tick_events_component<native><epic_internal> := class<final_super>(component):

    @doc("Signaled once per Cadence frame with that frame's delta time: on the server, on every client the entity replicates to, and again for every frame a client resimulates.")
    TickEvent<epic_internal><native><predicts>:listenable(float) = subscribable_event_intrnl(float){}

@doc("Returns the entity's TickPredicts event, adding its predicts_tick_events_component on first use. Subscribe <predicts> handlers on the server: they run once per Cadence fixed frame on the server, on clients and on resimulated frames, while Cadence runs.")
(Entity:entity).GetTickPredictsEvent<epic_internal>():listenable(float) =
    if (Existing := Entity.GetComponent[predicts_tick_events_component]):
        Existing.TickEvent
    else:
        Added := predicts_tick_events_component{Entity := Entity}
        Entity.AddComponents(array{Added})
        Added.TickEvent

@doc("Logs Message with the world, PIE instance, net mode, Cadence frame and whether the frame is being resimulated. Temporary, for testing <predicts> stepping.")
LogPredicts<epic_internal><native>(Source:component, Message:string)<predicts>:void
