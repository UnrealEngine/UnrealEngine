# Copyright Epic Games, Inc. All Rights Reserved.

using { /Verse.org/Native }
using { /Verse.org/SpatialMath }

# Native callable "constructor" for mesh_hit, so that native code may create this.
# NOTE: functions with <constructor> can't be <native_callable>
# Stays @experimental because HitMeshPart is: it copies that field, and a use of an experimental
# definition only stops warning when it sits inside a definition that is itself @experimental.
@experimental
@available{MinUploadedAtFNVersion := 4300}
MakeMeshHit<constructor><epic_internal>(MeshHitData:mesh_hit_data) := mesh_hit:
    HitEntity := MeshHitData.HitEntity
    HitMeshComponent := MeshHitData.HitMeshComponent
    HitMeshPart := MeshHitData.HitMeshPart

# Native implemented accessor functions for mesh_hit which can evaluate accessibility
@available{MinUploadedAtFNVersion := 4300}
GetAccessibleEntity_Internal<epic_internal><native>(HitEntity:entity)<reads>:entity
@available{MinUploadedAtFNVersion := 4300}
GetHitEntity_Internal<epic_internal><native>(HitEntity:entity)<reads><decides>:entity
@available{MinUploadedAtFNVersion := 4300}
GetHitMeshComponent_Internal<epic_internal><native>(HitMeshComponent:mesh_component)<reads><decides>:mesh_component
# Stays @experimental because mesh_part is: it matches mesh_hit.GetMeshPart, which this implements.
@experimental
@available{MinUploadedAtFNVersion := 4300}
GetHitMeshPart_Internal<epic_internal><native>(HitMeshPart:mesh_part)<reads><decides>:mesh_part

@available{MinUploadedAtFNVersion := 4300}
mesh_hit_data<epic_internal><native> := struct<epic_internal>:

    # The entity for this hit. Normally the entity owning the mesh_component that was hit.
    #
    # Non-optional so GetAccessibleEntity always has something to return, and so mesh_hit can later
    # inherit a generic entity_handle that holds a non-optional entity.
    #
    # Two source-side cases store the simulation entity instead, to keep an anchor for accessibility:
    # a query whose geometry is not an object (the deprecated bare-volume queries, and line traces such
    # as rigid_body.FindLineTraceHit - which do not go away when collision_volume is retired), and a
    # source component whose entity is not set yet.
    HitEntity<public><native>:entity

    # The mesh_component that was hit, when the thing that was hit is a mesh. Unset in two cases: an
    # end of the hit that is not a mesh_component at all - an entity fronting an actor with no mesh,
    # or a component like coronado_ball_component that owns physics directly - and the source side of
    # the deprecated collision_volume queries described above, which has no object at all. Those two
    # differ in HitEntity: the first names the entity that was hit, the second the simulation entity.
    HitMeshComponent<public><native>:?mesh_component

    # Optionally the mesh_part on the mesh_component which was hit
    @experimental
    @available{MinUploadedAtFNVersion := 4300}
    HitMeshPart<public><native>:?mesh_part

@doc("{
}Common type used by sweep_hit, overlap_hit and collision_hit. {
}Refers to a mesh_component and potentially mesh_part for an entity participating in some physics event. {
}Allows for us to defer when we evalulate if some caller scope has access to a given entity/component/mesh_part.")
@available{MinUploadedAtFNVersion := 4300}
mesh_hit<public> := class<computes><final><epic_internal>:

    @doc("Returns entity for the mesh hit. If entity is not accessible, returns closest accessible parent.")
    GetAccessibleEntity<public>()<reads>:entity = GetAccessibleEntity_Internal(HitEntity)

    @doc("Returns entity for the mesh hit. Fails if the entity is not accessible.")
    GetHitEntity<public>()<reads><decides>:entity = GetHitEntity_Internal[HitEntity]

    @doc("{
    }Returns the component for the mesh hit. Fails if the caller cannot access the component, or if {
    }that end of the hit is not a mesh_component - see mesh_hit_data.HitMeshComponent for when.")
    GetMeshComponent<public>()<reads><decides>:mesh_component = GetHitMeshComponent_Internal[HitMeshComponent?]

    @experimental
    @doc("Returns the mesh part of the component for the mesh hit. Fails if caller cannot access the component.")
    @available{MinUploadedAtFNVersion := 4300}
    GetMeshPart<epic_internal>()<reads><decides>:mesh_part = GetHitMeshPart_Internal[HitMeshPart?]

    # The entity for this hit. Non-optional, and set to the simulation entity in the one case where
    # there is no hit entity. See mesh_hit_data.HitEntity for the full explanation.
    HitEntity<epic_internal>:entity

    # The mesh_component that was hit, when the thing that was hit is a mesh. See
    # mesh_hit_data.HitMeshComponent for when it is unset.
    HitMeshComponent<epic_internal>:?mesh_component

    # Optionally the mesh_part on the mesh_component which was hit
    @experimental
    @available{MinUploadedAtFNVersion := 4300}
    HitMeshPart<epic_internal>:?mesh_part


# The deprecated overlap_hit fields have no defaults, so this factory still has to supply them, and
# initializing a @deprecated field warns exactly like reading one. Marking the factory @deprecated is
# the only suppression Verse offers: a use only stops warning inside an enclosing definition that
# carries the attribute itself. @experimental likewise, for the MakeMeshHit calls below. Neither
# attribute reaches the generated native binding, and this has no Verse callers, so nothing else sees
# them - the fields keep their own @deprecated so authors still get the migration warning.
@deprecated{Message := "Internal factory for native hit construction. Read the hit through SourceMeshHit/TargetMeshHit instead."}
@experimental
@available{MinUploadedAtFNVersion := 4300}
MakeOverlapHit<epic_internal><native_callable>(SourceMeshHitData:mesh_hit_data, TargetMeshHitData:mesh_hit_data, InSourceComponent:?component, InTargetComponent:component, InSourceGlobalTransform:transform, InSourceVolume:collision_volume, InTargetVolume:collision_element):overlap_hit =
    overlap_hit:
        # Deprecated query-input fields. Passed in rather than derived so that existing callers
        # keep seeing exactly the values they saw before mesh_hit was introduced.
        SourceComponent := InSourceComponent
        TargetComponent := InTargetComponent
        SourceGlobalTransform := InSourceGlobalTransform
        # Volumes have always been placeholder data in shipped releases. Passed in rather than
        # constructed here: they are classes, so constructing them per hit is a UObject allocation on
        # a path that runs per query result and per contact. Native supplies a pooled instance.
        SourceVolume := InSourceVolume
        TargetVolume := InTargetVolume
        SourceMeshHit := MakeMeshHit(SourceMeshHitData)
        TargetMeshHit := MakeMeshHit(TargetMeshHitData)

@doc("{
}The results of an overlap query. See entity.FindOverlapHits(). We will get one overlap_hit for {
}each intersection of any volume in SourceVolumes with any other volume.")
overlap_hit<public><native> := struct<epic_internal>:

    @deprecated{Message := "Use SourceMeshHit.GetMeshComponent() instead"}
    @doc("{
    }The source component and volume (query input). For compound inputs (like an entity hierarchy) {
    }this will be a component/volume in that hierarchy. The SourceTransform is the transform of {
    }SourceVolume used for the overlap test. For single volume inputs like a sphere, the Source {
    }volume and transform are just the inputs to the overlap test, and the component is false.")
    SourceComponent<public><native>:?component

    @deprecated{Message := "Use SourceMeshHit.GetMeshPart() instead"}
    @doc("The source volume (query input)")
    SourceVolume<public><native>:collision_volume

    @deprecated{Message := "Use SourceMeshHit.GetHitEntity[].GetComponent[transform_component] instead"}
    @doc("The source volume transform")
    SourceGlobalTransform<public><native>:transform

    @deprecated{Message := "Use TargetMeshHit.GetMeshComponent() instead"}
    @doc("The component that was hit by SourceVolume")
    TargetComponent<public><native>:component

    @deprecated{Message := "Use TargetMeshHit.GetMeshPart() instead"}
    @doc("The volume that was hit by SourceVolume")
    TargetVolume<public><native>:collision_element

    @available{MinUploadedAtFNVersion := 4300}
    @doc("Hit data for the source mesh")
    SourceMeshHit<public>:mesh_hit

    @available{MinUploadedAtFNVersion := 4300}
    @doc("Hit data for the target mesh")
    TargetMeshHit<public>:mesh_hit

    # TODO: This is currently commented out because bounded_box is epic_internal, and structs cannot have internal fields
    # For now, bounded_box is epic_internal. This is a struct so we can't have epic_internal members
    #@doc("Axis aligned world-space bounds, guaranteed to contain the intersection of the source and target meshes")
    #IntersectionBounds<public>:bounded_box

# @deprecated/@experimental for the same reason as MakeOverlapHit - see the comment there.
@deprecated{Message := "Internal factory for native hit construction. Read the hit through SourceMeshHit/TargetMeshHit instead."}
@experimental
@available{MinUploadedAtFNVersion := 4300}
MakeSweepHit<epic_internal><native_callable>(SourceMeshHitData:mesh_hit_data, TargetMeshHitData:mesh_hit_data, InSourceComponent:?component, InTargetComponent:component, InSourceStartGlobalTransform:transform, InSourceHitTranslation:vector3, InSourceHitDistance:float, InContactPosition:vector3, InContactNormal:vector3, InContactFaceNormal:vector3, InSourceVolume:collision_volume, InTargetVolume:collision_element):sweep_hit =
    sweep_hit:
        # Deprecated query-input fields. Passed in rather than derived so that existing callers
        # keep seeing exactly the values they saw before mesh_hit was introduced.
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
        SourceMeshHit := MakeMeshHit(SourceMeshHitData)
        TargetMeshHit := MakeMeshHit(TargetMeshHitData)

@doc("{
}The results of a sweep query. See entity.FindSweepHits(). We will get one sweep_hit for {
}each intersection of any volume in SourceVolumes with any other volume.")
sweep_hit<public><native> := struct<epic_internal>:

    @deprecated{Message := "Use SourceMeshHit.GetMeshComponent() instead"}
    @doc("{
    }The source component and volume (query input). For compound inputs (like an entity hierarchy) {
    }this will be a component/volume in that hierarchy. The SourceGlobalTransform is the transform of {
    }SourceVolume at the start of the sweep. For single volume inputs like a sphere, the volume and {
    }transform are just the inputs to the sweep, and the component is false.")
    SourceComponent<public><native>:?component

    @deprecated{Message := "Use SourceMeshHit.GetMeshPart() instead"}
    @doc("The source volume (query input).")
    SourceVolume<public><native>:collision_volume

    @deprecated{Message := "Use SourceMeshHit.GetHitEntity[].GetComponent[transform_component] instead, or if not available, pass the transform query parameter from the caller of FindSweepHits to wherever it is needed."}
    @doc("The source volume transform at the start of the sweep.")
    SourceStartGlobalTransform<public><native>:transform

    @deprecated{Message := "This can be computed from the input parameters to FindSweepHits and the SourceHitDistance."}
    @doc("{
    }The world-space translation (relative to SourceStartGlobalTransform) {
    }of SourceVolume when it touches TargetVolume.")
    SourceHitTranslation<public><native>:vector3 = vector3{}

    @deprecated{Message := "Use TargetMeshHit.GetMeshComponent() instead"}
    @doc("The component that was hit by SourceVolume.")
    TargetComponent<public><native>:component

    @deprecated{Message := "Use TargetMeshHit.GetMeshPart() instead"}
    @doc("The volume that was hit by SourceVolume.")
    TargetVolume<public><native>:collision_element

    @available{MinUploadedAtFNVersion := 4300}
    @doc("Hit data for the source mesh")
    SourceMeshHit<public>:mesh_hit

    @available{MinUploadedAtFNVersion := 4300}
    @doc("Hit data for the target mesh")
    TargetMeshHit<public>:mesh_hit

    @doc("The Distance along the sweep at which SourceVolume touches TargetVolume.")
    SourceHitDistance<public><native>:float = 0.0

    @doc("The point of contact between SourceVolume and TargetVolume.")
    ContactPosition<public><native>:vector3 = vector3{}

    @doc("The normal on TargetVolume at the HitPosition.")
    ContactNormal<public><native>:vector3 = vector3{}

    @doc("{
    }If TargetVolume is a polygonal object (mesh, convex hull, etc.) {
    }and the contact point is on an edge or vertex, this is the {
    }most-opposing face normal of the faces that share that edge {
    }or vertex. Otherwise it is the same as HitNormal.")
    ContactFaceNormal<public><native>:vector3 = vector3{}


@available{MinUploadedAtFNVersion := 4300}
contact_point<epic_internal><native> := struct<epic_internal>:

    ContactPosition<public><native>:vector3 = vector3{}

    ContactNormal<public><native>:vector3 = vector3{}

    ContactImpulse<public><native>:vector3 = vector3{}

    ContactDepth<public><native>:float = 0.0


@deprecated{Message := "Use SourceMeshHit and TargetMeshHit instead"}
@available{MinUploadedAtFNVersion := 4100}
collision_volume_pair<epic_internal><native> := struct<epic_internal>:

    SourceComponent<public><native>:component

    SourceVolume<public><native>:collision_element

    TargetComponent<public><native>:component

    TargetVolume<public><native>:collision_element


# @deprecated/@experimental for the same reason as MakeOverlapHit - see the comment there. Here the
# @deprecated also covers collision_volume_pair itself, which the body has to construct.
@deprecated{Message := "Internal factory for native hit construction. Read the hit through SourceMeshHit/TargetMeshHit instead."}
@experimental
@available{MinUploadedAtFNVersion := 4300}
MakeCollisionHit<epic_internal><native_callable>(SourceMeshHitData:mesh_hit_data, TargetMeshHitData:mesh_hit_data, InSourceComponent:component, InTargetComponent:component, InContactPoints:[]contact_point, InSourceVolume:collision_element, InTargetVolume:collision_element):collision_hit =
    collision_hit:
        # NOTE: CollisionVolumes is deprecated but has no default, so it still has to be supplied.
        # The components are passed in rather than read from the mesh hit data, which holds them
        # optionally. The volumes have always been placeholder data in shipped releases, and are
        # passed in rather than constructed here - see MakeOverlapHit for why.
        CollisionVolumes := collision_volume_pair{SourceComponent := InSourceComponent, SourceVolume := InSourceVolume, TargetComponent := InTargetComponent, TargetVolume := InTargetVolume}
        SourceMeshHit := MakeMeshHit(SourceMeshHitData)
        TargetMeshHit := MakeMeshHit(TargetMeshHitData)
        ContactPoints := InContactPoints

@available{MinUploadedAtFNVersion := 4300}
@doc("{
}The result of a collision in the physics engine. See has_collision::GetCollisionEvent()")
collision_hit<epic_internal><native> := struct<epic_internal>:

    # The two volumes that collided
    @deprecated{Message := "Use SourceMeshHit and TargetMeshHit instead"}
    CollisionVolumes<public><native>:collision_volume_pair

    @available{MinUploadedAtFNVersion := 4300}
    @doc("Hit data for the source mesh")
    SourceMeshHit<public>:mesh_hit

    @available{MinUploadedAtFNVersion := 4300}
    @doc("Hit data for the target mesh")
    TargetMeshHit<public>:mesh_hit

    @doc("Array of physical contact points between the two meshes/mesh_parts.")
    ContactPoints<public><native>:[]contact_point

