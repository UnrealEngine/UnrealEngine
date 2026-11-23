# Copyright Epic Games, Inc. All Rights Reserved.

using { /Verse.org/Native }
using { /Verse.org/SceneGraph }
using { /Verse.org/Simulation }

@available{MinUploadedAtFNVersion := 4420}
Vehicles<public> := module:

    # vehicle_component is the component that makes an entity a vehicle. Owns both the backing Actor's
    # spawn/bind/lifecycle and the apply/relay/event
    @doc("the component that makes an entity a vehicle")
    @available{MinUploadedAtFNVersion := 4420}
    vehicle_component<epic_internal><native> := class<final_super>(component):

        # Vehicle lifecycle is tied to the SIMULATION, not scene add/remove.
        OnBeginSimulation<native><override>():void
        OnEndSimulation<native><override>():void

        OnAddedToScene<native><override>():void
        OnRemovingFromScene<native><override>():void
