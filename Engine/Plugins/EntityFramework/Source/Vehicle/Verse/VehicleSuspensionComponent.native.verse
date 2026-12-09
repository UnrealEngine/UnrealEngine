# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }
using { /Verse.org/SceneGraph }

@available{MinUploadedAtFNVersion := 4420}
Vehicles<public> := module:

    @doc("Empty base class for vehicle suspension components. Derive from this instead of component directly\n{
        } so that code can GetComponent[vehicle_suspension_component] to find any suspension component\n{
        } regardless of its concrete type.")
    vehicle_suspension_component<epic_internal><native> := class<final_super>(component):
