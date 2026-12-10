# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/SpatialMath }
using { /Verse.org/Native }
using { /Verse.org/Simulation }

@experimental
@available{MinUploadedAtFNVersion := 4200}
has_origin<epic_internal><native> := interface<epic_internal>(has_mesh_part_support):

    @doc("Returns the origin of the socket this mesh_part is attached to, or false if no socket is associated/resolvable")
    GetPartOrigin<epic_internal><final><native_callable>()<reads>:?origin =
        if:
            Part := mesh_part[Self]
            Origin := Part.HasOriginImpl.GetOriginImpl[]
        then:
            return option{Origin}
        return false

@experimental
@available{MinUploadedAtFNVersion := 4200}
has_origin_impl<epic_internal><native> := class<final><epic_internal>():
    # The mesh_part that owns this impl, set by mesh_part's field initializer with InitializerSelf(mesh_part)
    @allow_self_reference
    @experimental
    Owner<native><epic_internal>:mesh_part

    GetOriginImpl<epic_internal><native>()<reads><decides>:presentation_origin
