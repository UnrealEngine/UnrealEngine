# Copyright Epic Games, Inc. All Rights Reserved.

using { /Verse.org/Native }
using { /Verse.org/SceneGraph }
using { /Verse.org/Simulation }

@experimental
@hide_in_editor
transform_origin_override_probe<native><epic_internal> := class<concrete><final>(entity, transform_bridge_offset_interface):

    GetTransformOrigin<override>()<reads>:?transform_bridge_origin = option{transform_bridge_origin.Ground}
