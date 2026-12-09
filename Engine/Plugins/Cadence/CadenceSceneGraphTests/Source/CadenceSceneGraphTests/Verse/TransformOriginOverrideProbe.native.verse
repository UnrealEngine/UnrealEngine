# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }
using { /Verse.org/SceneGraph }
using { /Verse.org/Simulation }

@experimental
@hide_in_editor
transform_origin_override_probe<native><epic_internal> := class<concrete><final>(entity, transform_bridge_offset_interface):

    GetTransformOrigin<override>()<reads>:?transform_bridge_origin = option{transform_bridge_origin.Ground}
