# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }
using { /Verse.org/SpatialMath }

# @deprecated/@experimental only suppress the warnings from setting deprecated fields and calling
# MakeMeshPartHandle; native callers don't see them.
@deprecated{Message := "Internal factory for native hit construction. Read the hit through SourceMeshHandle/TargetMeshHandle instead."}
@experimental
@available{MinUploadedAtFNVersion := 4300}
MakeOverlapHit<epic_internal><native_callable>(SourceMeshPartHandleData:mesh_part_handle_data, TargetMeshPartHandleData:mesh_part_handle_data, InSourceComponent:?component, InTargetComponent:component, InSourceGlobalTransform:transform, InSourceVolume:collision_volume, InTargetVolume:collision_element, InMeshPartCache:?mesh_part_cache):overlap_hit =
    overlap_hit:
        # Deprecated fields, passed in so existing callers see unchanged values.
        SourceComponent := InSourceComponent
        TargetComponent := InTargetComponent
        SourceGlobalTransform := InSourceGlobalTransform
        # Volumes have always been placeholder data in shipped releases. Passed in rather than
        # constructed here: they are classes, so constructing them per hit is a UObject allocation on
        # a path that runs per query result and per contact. Native supplies a pooled instance.
        SourceVolume := InSourceVolume
        TargetVolume := InTargetVolume
        SourceMeshHandle := if (Cache := InMeshPartCache?) then Cache.DummyMeshPartHandle else MakeMeshPartHandle(SourceMeshPartHandleData)
        TargetMeshHandle := if (Cache := InMeshPartCache?) then Cache.DummyMeshPartHandle else MakeMeshPartHandle(TargetMeshPartHandleData)

@doc("{
}The results of an overlap query. See entity.FindOverlapHits(). We will get one overlap_hit for {
}each intersection of any volume in SourceVolumes with any other volume.")
overlap_hit<public><native> := struct<epic_internal>:

    @doc("{
    }The source component and volume (query input). For compound inputs (like an entity hierarchy) {
    }this will be a component/volume in that hierarchy. The SourceTransform is the transform of {
    }SourceVolume used for the overlap test. For single volume inputs like a sphere, the Source {
    }volume and transform are just the inputs to the overlap test, and the component is false.")
    SourceComponent<public><native>:?component

    @doc("The source volume (query input)")
    SourceVolume<public><native>:collision_volume

    @doc("The source volume transform")
    SourceGlobalTransform<public><native>:transform

    @doc("The component that was hit by SourceVolume")
    TargetComponent<public><predicts><native>:component

    @doc("The volume that was hit by SourceVolume")
    TargetVolume<public><native>:collision_element

    @available{MinUploadedAtFNVersion := 4300}
    @doc("Handle to the mesh part on the source end of the hit")
    SourceMeshHandle<public>:mesh_part_handle

    @available{MinUploadedAtFNVersion := 4300}
    @doc("Handle to the mesh part on the target end of the hit")
    TargetMeshHandle<public>:mesh_part_handle

    # TODO: This is currently commented out because bounded_box is epic_internal, and structs cannot have internal fields
    # For now, bounded_box is epic_internal. This is a struct so we can't have epic_internal members
    #@doc("Axis aligned world-space bounds, guaranteed to contain the intersection of the source and target meshes")
    #IntersectionBounds<public>:bounded_box

# @deprecated/@experimental for the same reason as MakeOverlapHit - see the comment there.
@deprecated{Message := "Internal factory for native hit construction. Read the hit through SourceMeshHandle/TargetMeshHandle instead."}
@experimental
@available{MinUploadedAtFNVersion := 4300}
MakeSweepHit<epic_internal><native_callable>(SourceMeshPartHandleData:mesh_part_handle_data, TargetMeshPartHandleData:mesh_part_handle_data, InSourceComponent:?component, InTargetComponent:component, InSourceStartGlobalTransform:transform, InSourceHitTranslation:vector3, InSourceHitDistance:float, InContactPosition:vector3, InContactNormal:vector3, InContactFaceNormal:vector3, InSourceVolume:collision_volume, InTargetVolume:collision_element, InMeshPartCache:?mesh_part_cache):sweep_hit =
    sweep_hit:
        # Deprecated fields, passed in so existing callers see unchanged values.
        SourceComponent := InSourceComponent
        TargetComponent := InTargetComponent
        SourceStartGlobalTransform := InSourceStartGlobalTransform
        SourceHitTranslation := InSourceHitTranslation
        # Still-supported hit results.
        SourceHitDistance := InSourceHitDistance
        ContactPosition := InContactPosition
        ContactNormal := InContactNormal
        ContactFaceNormal := InContactFaceNormal
        # Volumes have always been placeholder data in shipped releases. See MakeOverlapHit for why
        # they are passed in rather than constructed here.
        SourceVolume := InSourceVolume
        TargetVolume := InTargetVolume
        SourceMeshHandle := if (Cache := InMeshPartCache?) then Cache.DummyMeshPartHandle else MakeMeshPartHandle(SourceMeshPartHandleData)
        TargetMeshHandle := if (Cache := InMeshPartCache?) then Cache.DummyMeshPartHandle else MakeMeshPartHandle(TargetMeshPartHandleData)

@doc("{
}The results of a sweep query. See entity.FindSweepHits(). We will get one sweep_hit for {
}each intersection of any volume in SourceVolumes with any other volume.")
sweep_hit<public><native> := struct<epic_internal>:

    @doc("{
    }The source component and volume (query input). For compound inputs (like an entity hierarchy) {
    }this will be a component/volume in that hierarchy. The SourceGlobalTransform is the transform of {
    }SourceVolume at the start of the sweep. For single volume inputs like a sphere, the volume and {
    }transform are just the inputs to the sweep, and the component is false.")
    SourceComponent<public><native>:?component

    @doc("The source volume (query input).")
    SourceVolume<public><native>:collision_volume

    @doc("The source volume transform at the start of the sweep.")
    SourceStartGlobalTransform<public><native>:transform

    @doc("{
    }The world-space translation (relative to SourceStartGlobalTransform) {
    }of SourceVolume when it touches TargetVolume.")
    SourceHitTranslation<public><native>:vector3 = vector3{}

    @doc("The component that was hit by SourceVolume.")
    TargetComponent<public><predicts><native>:component

    @doc("The volume that was hit by SourceVolume.")
    TargetVolume<public><native>:collision_element

    @available{MinUploadedAtFNVersion := 4300}
    @doc("Handle to the mesh part on the source end of the hit")
    SourceMeshHandle<public>:mesh_part_handle

    @available{MinUploadedAtFNVersion := 4300}
    @doc("Handle to the mesh part on the target end of the hit")
    TargetMeshHandle<public>:mesh_part_handle

    @doc("The Distance along the sweep at which SourceVolume touches TargetVolume.")
    SourceHitDistance<public><native>:float = 0.0

    @doc("The point of contact between SourceVolume and TargetVolume.")
    ContactPosition<public><predicts><native>:vector3 = vector3{}

    @doc("The normal on TargetVolume at the HitPosition.")
    ContactNormal<public><native>:vector3 = vector3{}

    @doc("{
    }If TargetVolume is a polygonal object (mesh, convex hull, etc.) {
    }and the contact point is on an edge or vertex, this is the {
    }most-opposing face normal of the faces that share that edge {
    }or vertex. Otherwise it is the same as HitNormal.")
    ContactFaceNormal<public><native>:vector3 = vector3{}


@available{MinUploadedAtFNVersion := 4300}
@experimental
contact_point<public><native> := struct<epic_internal>:

    ContactPosition<public><native>:vector3 = vector3{}

    ContactNormal<public><native>:vector3 = vector3{}

    ContactImpulse<public><native>:vector3 = vector3{}

    ContactDepth<public><native>:float = 0.0


@available{MinUploadedAtFNVersion := 4100}
collision_volume_pair<epic_internal><native> := struct<epic_internal>:

    SourceComponent<public><native>:component

    SourceVolume<public><native>:collision_element

    TargetComponent<public><native>:component

    TargetVolume<public><native>:collision_element


# @deprecated/@experimental for the same reason as MakeOverlapHit - see the comment there.
@deprecated{Message := "Internal factory for native hit construction. Read the hit through SourceMeshHandle/TargetMeshHandle instead."}
@experimental
@available{MinUploadedAtFNVersion := 4300}
MakeCollisionHit<epic_internal><native_callable>(SourceMeshPartHandleData:mesh_part_handle_data, TargetMeshPartHandleData:mesh_part_handle_data, InContactPoints:[]contact_point, InMeshPartCache:?mesh_part_cache):collision_hit =
    collision_hit:
        SourceMeshHandle := if (Cache := InMeshPartCache?) then Cache.DummyMeshPartHandle else MakeMeshPartHandle(SourceMeshPartHandleData)
        TargetMeshHandle := if (Cache := InMeshPartCache?) then Cache.DummyMeshPartHandle else MakeMeshPartHandle(TargetMeshPartHandleData)
        ContactPoints := InContactPoints

@available{MinUploadedAtFNVersion := 4300}
@doc("{
}The result of a collision in the physics engine. See has_collision::GetCollisionEvent()")
@experimental
collision_hit<public><native> := struct<epic_internal>:

    @available{MinUploadedAtFNVersion := 4300}
    @doc("Handle to the mesh part on the source end of the hit")
    SourceMeshHandle<public>:mesh_part_handle

    @available{MinUploadedAtFNVersion := 4300}
    @doc("Handle to the mesh part on the target end of the hit")
    TargetMeshHandle<public>:mesh_part_handle

    @doc("Array of physical contact points between the two meshes/mesh_parts.")
    ContactPoints<public><native>:[]contact_point

