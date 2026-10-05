# Copyright Epic Games, Inc. All Rights Reserved.

using { /Verse.org/Native }

@doc("Where the entity transform sits relative to the actor mirrored by a transform_component_bridge.")
transform_bridge_origin<native><epic_internal> := enum:
    @doc("The entity transform matches the actor transform; for a pawn, the middle of its capsule.")
    Center
    @doc("The entity transform sits at the bottom of the actor's collision; for a pawn, the bottom of its capsule.")
    Ground

@doc("Implemented by components that want to place the entity transform somewhere other than the actor transform mirrored by a transform_component_bridge.")
transform_bridge_offset_interface<native><epic_internal> := interface<epic_internal>():

    @doc("Returns where the entity transform sits relative to the actor, or false if this component doesn't pick an origin.")
    GetTransformOrigin<protected><native_callable>()<reads>:?transform_bridge_origin
