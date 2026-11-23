# Copyright Epic Games, Inc. All Rights Reserved.

using { /Verse.org/Native }
using { /Verse.org/SceneGraph }

@available{MinUploadedAtFNVersion := 4420}
Vehicles<public> := module:

    @doc("Empty base class for vehicle suspension components. Derive from this instead of component directly\n{
        } so that code can GetComponent[vehicle_suspension_component] to find any suspension component\n{
        } regardless of its concrete type.")
    @available{MinUploadedAtFNVersion := 4420}
    vehicle_suspension_component<epic_internal><native> := class<final_super>(component):
