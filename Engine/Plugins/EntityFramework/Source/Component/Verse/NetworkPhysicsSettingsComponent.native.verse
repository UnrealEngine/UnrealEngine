# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Assets }
using { /Verse.org/Native }
using { /Verse.org/Simulation }

#This is a Coro hack (not entirely a "hack" but not something we should ever ship in its current form) do not remove <epic_internal> EVER unless otherwise told.
network_physics_settings_component<native><epic_internal> := class<epic_internal><final_super>(component):
    
    @doc("The NetworkPhysicsSettingsData Asset to use for this entity")
    @editable:
    var NetworkedPhysicsSettingsData<native><epic_internal>:network_physics_settings_data = network_physics_settings_data{}