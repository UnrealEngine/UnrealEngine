# Copyright Epic Games, Inc. All Rights Reserved.

using { /Verse.org/Assets }
using { /Verse.org/Colors }
using { /Verse.org/Native }
using { /Verse.org/SceneGraph }
using { /Verse.org/Simulation }
using { /Verse.org/Temporary/EpicGamesRestricted/Network }

@hide_in_editor
test_material_component<native><epic_internal> := class<final_super>(component):

    @replicated("")
    var DynamicMaterial<native>:?test_material = false

    @replicated("")
    SubobjectMaterial<native>:test_material = test_material{}

    @replicated("")
    @editable
    EditableMaterial<native>:material = material{}

    OnBeginSimulation<override>():void=
        Mat := test_material{}
        set DynamicMaterial = option{ Mat }
        set Mat.BaseColor = NamedColors.Blue
        (super:)OnBeginSimulation()

    ChangeDynamicColor<native_callable>():void=
        if (Mat := DynamicMaterial?):
            set Mat.BaseColor = NamedColors.Green

    ChangeDynamicColorToRed<native_callable>():void=
        if (Mat := DynamicMaterial?):
            set Mat.BaseColor = NamedColors.Red

    ChangeDynamicColorToBlue<native_callable>():void=
        if (Mat := DynamicMaterial?):
            set Mat.BaseColor = NamedColors.Blue

    ChangeSubobjectColor<native_callable>():void=
        set SubobjectMaterial.BaseColor = NamedColors.Green

@hide_in_editor
test_material<native><epic_internal> := class(material):

    MaterialPath<override>:string = "/EntityFrameworkTests/MaterialsTest/Material_MaterialsTest.Material_MaterialsTest"

    @editable
    @replicated("RepNotify")
    var BaseColor:color = NamedColors.Red

    GetColor<native_callable>():color=
        BaseColor

    OnRep_BaseColor<native>():void

@hide_in_editor
test_different_material_component<native><epic_internal> := class<final_super>(component):

    @replicated("")
    var DynamicMaterial<native>:?test_material = false

@hide_in_editor
test_grouped_material<native><epic_internal> := class(material):

    MaterialPath<override>:string = "/EntityFrameworkTests/MaterialsTest/Material_MaterialsTest.Material_MaterialsTest"

    @replicated("GroupedRepNotify=OnRep_GroupedVerseAssetProperty")
    var BaseColor:color = NamedColors.Red

    GetColor<native_callable>():color=
        BaseColor

@hide_in_editor
test_grouped_material_component<native><epic_internal> := class<final_super>(component):

    @replicated("")
    var DynamicMaterial<native>:?test_grouped_material = false

    OnBeginSimulation<override>():void=
        Mat := test_grouped_material{}
        set DynamicMaterial = option{ Mat }
        set Mat.BaseColor = NamedColors.Blue
        (super:)OnBeginSimulation()

    ChangeDynamicColor<native_callable>():void=
        if (Mat := DynamicMaterial?):
            set Mat.BaseColor = NamedColors.Green