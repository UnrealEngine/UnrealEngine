# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Assets }
using { /Verse.org/Native }
using { /Verse.org/SceneGraph }
using { /Verse.org/Simulation }

@hide_in_editor
test_preload_sphere_mesh_component<epic_internal> := class<final_super>(mesh_component):
    Mesh<override>:mesh = MakeAsset(mesh, "/VerseEngineAssets/Sphere.Sphere")

@hide_in_editor
test_preload_cube_mesh_component1<epic_internal> := class<final_super>(mesh_component):
    Mesh<override>:mesh = MakeAsset(mesh, "/VerseEngineAssets/Cube.Cube")

# Can't have duplicate components on the same entity, so make a duplicate type
@hide_in_editor
test_preload_cube_mesh_component2<epic_internal> := class<final_super>(mesh_component):
    Mesh<override>:mesh = MakeAsset(mesh, "/VerseEngineAssets/Cube.Cube")

@hide_in_editor
test_preload_material_component<epic_internal> := class<final_super>(component):
    var Material:material = MakeAsset(material, "/VerseEngineAssets/color_material.color_material")

@hide_in_editor
test_preload_bad_mesh_component<epic_internal> := class<final_super>(mesh_component):
    Mesh<override>:mesh = MakeAsset(mesh, "/VerseEngineAssets/DoesNotExist.DoesNotExist")

@hide_in_editor
test_preload_component<native><epic_internal> := class<final_super>(component):

    # Can't use the component initialize as the preload has to be called before then
    # Add two cubes to make sure only one needs to load, and a sphere to make sure multiple assets can be loaded
    Initialize<native_callable><epic_internal>():void=
        CubeMesh1:test_preload_cube_mesh_component1 = test_preload_cube_mesh_component1{Entity := Entity}
        Entity.AddComponents(array{ CubeMesh1 })

        CubeMesh2:test_preload_cube_mesh_component2 = test_preload_cube_mesh_component2{Entity := ChildEntity1}
        ChildEntity1.AddComponents(array{ CubeMesh2 })

        SphereMesh:test_preload_sphere_mesh_component = test_preload_sphere_mesh_component{Entity := ChildEntity2}
        ChildEntity2.AddComponents(array{ SphereMesh })

        Entity.AddEntities(array{ ChildEntity1 })
        ChildEntity1.AddEntities(array{ ChildEntity2 })

    ManualInitialize<native_callable><epic_internal>(Child1:entity, Child2:entity):void=
        set ChildEntity1 = Child1
        set ChildEntity2 = Child2

        Initialize()

    # Materials should only be loaded on the client!
    ClientInitialize<native_callable><epic_internal>():void=
        MaterialComponent:test_preload_material_component = test_preload_material_component{Entity := ClientOnlyChildEntity}
        ClientOnlyChildEntity.AddComponents(array{ MaterialComponent })

        Entity.AddEntities(array{ ClientOnlyChildEntity })

    # Create a component with an invalid mesh to test that user error case
    BadInitialize<native_callable><epic_internal>():void=
        BadMesh:test_preload_bad_mesh_component = test_preload_bad_mesh_component{Entity := BadChildEntity}
        BadChildEntity.AddComponents(array{ BadMesh })

        Entity.AddEntities(array{ BadChildEntity })

    PreloadEntity<native_callable><epic_internal>()<suspends>:logic=
        return spawn{ Entity.Preload() }.Await()

    PreloadChild1<native_callable><epic_internal>()<suspends>:logic=
        return spawn{ ChildEntity1.Preload() }.Await()

    PreloadChild2<native_callable><epic_internal>()<suspends>:logic=
        return spawn{ ChildEntity2.Preload() }.Await()

    var ChildEntity1:entity = entity{}
    var ChildEntity2:entity = entity{}
    var ClientOnlyChildEntity:entity = entity{}
    var BadChildEntity:entity = entity{}

# An empty component for tests that add components through the editor's pickers. Lives in a plugin every target enables, so any content may reference it.
test_entity_suite_component<native><epic_internal> := class<final_super>(component){}
