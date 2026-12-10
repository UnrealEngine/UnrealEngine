# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/SpatialMath }
using { /Verse.org/Native }
using { /Verse.org/Simulation }

has_mesh_part_support<native><epic_internal> := interface<epic_internal>(){}

@experimental
@available{MinUploadedAtFNVersion := 4100}
mesh_part<native><epic_internal> := class<abstract><epic_internal><unique>(diagnosable):

    # The mesh_component that owns this part. Set it in the mesh_component's field initializer, e.g.
    #   Body:my_part = my_part{ Owner := InitializerSelf(mesh_component) }
    @allow_self_reference
    Owner<native><epic_internal>:mesh_component

    # Temp workaround for no support for <native> interface members:
    HasCollisionImpl<native><epic_internal>:has_collision_impl = has_collision_impl{ Owner := InitializerSelf(mesh_part) }
    HasDynamicsImpl<native><epic_internal>:has_dynamics_impl = has_dynamics_impl{ Owner := InitializerSelf(mesh_part) }
    HasUEPhysicsPropertiesImpl<native><epic_internal><predicts>:has_ue_physics_properties_impl = has_ue_physics_properties_impl{ Owner := InitializerSelf(mesh_part) }
    
	@available{MinUploadedAtFNVersion := 4200}
    HasOriginImpl<native><epic_internal>:has_origin_impl = has_origin_impl{ Owner := InitializerSelf(mesh_part) }

    ############################
    # showable support
    ############################

    @available{MinUploadedAtFNVersion := 4200}
    ApplyShow<epic_internal><native>(NewShow:logic)<transacts>:void

    ############################
    # diagnosable overrides
    ############################

    GetDiagnostic<override><native>()<reads>:diagnostic

