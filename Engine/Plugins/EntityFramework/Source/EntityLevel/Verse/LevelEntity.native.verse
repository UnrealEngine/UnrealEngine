# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Verse }
using { /Verse.org/Native }
using { /Verse.org/Simulation }

@hide_in_editor
level_entity<native><epic_internal> := class<concrete><unique><transacts>(entity){}

# Internal only component which can be added to the level entity to override the subtype of simulation_entity that gets instantiated as this level's sim entity
level_subsim_component<native><epic_internal> := class<final_super>(component):
    @editable
    SimulationEntityPrefab<native><epic_internal>:subtype(simulation_entity) = simulation_entity
