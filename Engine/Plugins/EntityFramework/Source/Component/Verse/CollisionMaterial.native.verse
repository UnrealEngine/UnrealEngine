# Copyright Epic Games, Inc. All Rights Reserved.

using { /Verse.org/Native }
using { /Verse.org/Verse }
using { /Verse.org/Temporary/EpicGamesRestricted/Network }

# Temp <epic_internal> hack for creating a collision_material at module scope needed for HasCollisionInvalids
MakeCollisionMaterial<epic_internal><native>(StaticFriction:float, DynamicFriction:float, Restitution:float)<converges>:collision_material

@replicatable
collision_material<epic_internal><native> := struct<epic_internal>():

    @doc("Friction coefficient for stationary contacts")
    StaticFriction<native>:float = 0.5

    @doc("Friction coefficient for sliding contacts")
    DynamicFriction<native>:float = 0.5

    @doc("Bounciness of the object")
    Restitution<native>:float = 0.5
