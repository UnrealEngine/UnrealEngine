# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }

@doc("Where the entity transform sits relative to the actor mirrored by a transform_component_bridge.")
transform_bridge_origin<native><epic_internal> := enum:
    @doc("The entity transform matches the actor transform; for a pawn, the middle of its capsule.")
    Center
    @doc("The entity transform sits at the bottom of the actor's collision; for a pawn, the bottom of its capsule.")
    Ground

@doc("Implemented by entities to select the origin mirrored by a transform_component_bridge. If the entity doesn't select an origin, the world's default origin for the actor is used. The selection is read when the bridge binds and when its capsule is resized.")
transform_bridge_offset_interface<native><epic_internal> := interface():

    @doc("Returns where the entity transform sits relative to the actor, or false to leave the origin unspecified.")
    GetTransformOrigin<protected><native_callable>()<reads>:?transform_bridge_origin
