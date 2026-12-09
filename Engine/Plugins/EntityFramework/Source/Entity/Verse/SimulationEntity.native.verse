# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Verse }
using { /Verse.org/Native }
using { /Verse.org/Simulation }
using { /Verse.org/Temporary/EpicGamesRestricted/Network }

@hide_in_editor{CVar:="SimulationEntity.AllowCustomSimulationEntities", Hidden:=false}
simulation_entity<native><epic_internal> := class<concrete><unique><transacts>(entity):
    @field("Components")
    ContentScopeComponent<native>:content_scope_component = content_scope_component{ Entity:= GetSelfEntityForComponentInitialization() }

@doc("Returns the simulation entity parent for this entity.\n{
     }  * The simulation entity is the rootmost entity in an experience.\n{
     }  * Fails if this entity is not currently in the scene.")
(InEntity:entity).GetSimulationEntity<native><public>()<transacts><decides>:entity