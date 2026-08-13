# Copyright Epic Games, Inc. All Rights Reserved.

using { /Verse.org/Native }
using { /Verse.org/SpatialMath }

transform_bridge_offset_info<native><epic_internal> := struct {}

@doc("Implemented by components that want to offset the entity transform from the actor transform mirrored by a transform_component_bridge.")
transform_bridge_offset_interface<native><epic_internal> := interface<epic_internal>():

    @doc("Returns the world space translation to add to the actor transform to produce the entity transform, or false if this component doesn't contribute an offset.")
    GetTransformOffset<protected><native_callable>(Info:transform_bridge_offset_info)<reads>:?vector3
