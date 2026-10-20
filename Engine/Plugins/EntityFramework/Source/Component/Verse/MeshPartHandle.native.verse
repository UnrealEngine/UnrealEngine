# Copyright Epic Games, Inc. All Rights Reserved.

using { /Verse.org/Native }

# Separate from ComponentHandle.native.verse: the compiler rejects component_handle(mesh_component) (V3509)
# from files that sort before MeshComponent.native.verse.

@experimental
@available{MinUploadedAtFNVersion := 4300}
GetMeshPart_Internal<epic_internal><native>(MeshPart:mesh_part)<reads><decides>:mesh_part

@doc("Refers to the mesh_component and optional mesh_part at one end of a sweep_hit, overlap_hit or collision_hit, without granting access to them.")
@available{MinUploadedAtFNVersion := 4300}
mesh_part_handle<public> := class<computes><final><epic_internal>(component_handle(mesh_component)):

    @experimental
    @doc("Returns the mesh_part this handle refers to. Fails if it is unset or not accessible.")
    @available{MinUploadedAtFNVersion := 4300}
    GetMeshPart<epic_internal>()<reads><decides>:mesh_part = GetMeshPart_Internal[MeshPart?]

    @experimental
    @available{MinUploadedAtFNVersion := 4300}
    MeshPart<epic_internal>:?mesh_part = false

# Implementation detail - do not make public.
@available{MinUploadedAtFNVersion := 4300}
mesh_part_handle_data<epic_internal><native> := struct<epic_internal>:

    Entity<public><native>:?entity

    # Unset when that end is not a mesh_component, or has no object at all.
    MeshComponent<public><native>:?mesh_component

    @experimental
    @available{MinUploadedAtFNVersion := 4300}
    MeshPart<public><native>:?mesh_part

# Lets native code build a mesh_part_handle (<constructor> can't be <native_callable>).
@experimental
@available{MinUploadedAtFNVersion := 4300}
MakeMeshPartHandle<constructor><epic_internal>(MeshPartHandleData:mesh_part_handle_data)<computes> := mesh_part_handle:
    Entity := MeshPartHandleData.Entity
    Component := MeshPartHandleData.MeshComponent
    MeshPart := MeshPartHandleData.MeshPart

# Holds the shared dummy handle used when SceneGraph.GenerateMeshHits is off. It can't live at module scope.
@available{MinUploadedAtFNVersion := 4300}
mesh_part_cache<epic_internal><native> := class<epic_internal>:

    var DummyMeshPartHandle<epic_internal>:?mesh_part_handle = false

@experimental
@available{MinUploadedAtFNVersion := 4300}
GetOrMakeDummyMeshPartHandle<epic_internal>(Cache:mesh_part_cache):mesh_part_handle =
    if (Existing := Cache.DummyMeshPartHandle?):
        Existing
    else:
        Dummy:mesh_part_handle := mesh_part_handle{}
        set Cache.DummyMeshPartHandle = option{Dummy}
        Dummy
