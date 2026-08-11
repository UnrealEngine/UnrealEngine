# Copyright Epic Games, Inc. All Rights Reserved.

using { /Verse.org/SpatialMath }
using { /Verse.org/Native }

has_mesh_part_support<native><epic_internal> := interface<epic_internal>(){}

@experimental
@available{MinUploadedAtFNVersion := 4100}
mesh_part<native><epic_internal> := class<abstract><epic_internal><unique>(diagnosable):

    # Temp workaround for no support for <native> interface members:
    HasCollisionImpl<native><epic_internal>:has_collision_impl = has_collision_impl{}
    HasDynamicsImpl<native><epic_internal>:has_dynamics_impl = has_dynamics_impl{}
    HasUEPhysicsPropertiesImpl<native><epic_internal><predicts>:has_ue_physics_properties_impl = has_ue_physics_properties_impl{}
    
	@available{MinUploadedAtFNVersion := 4200}
    HasOriginImpl<native><epic_internal>:has_origin_impl = has_origin_impl{}

    ############################
    # showable support
    ############################

    @available{MinUploadedAtFNVersion := 4200}
    ApplyShow<epic_internal><native>(NewShow:logic)<transacts>:void

    ############################
    # diagnosable overrides
    ############################

    GetDiagnostic<override><native>()<reads>:diagnostic

@experimental
@available{MinUploadedAtFNVersion := 4100}
mesh_part_collision_element<native><epic_internal> := class<epic_internal><concrete>(collision_element):
    @experimental
    MeshParts<native><epic_internal>:[]mesh_part = array{}
