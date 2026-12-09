# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }
using { /Verse.org/SceneGraph }
using { /Verse.org/Simulation }
using { /Verse.org/SpatialMath }

@hide_in_editor
test_component<native><epic_internal> := class<final_super>(component):

@hide_in_editor
test_component_2<native><epic_internal> := class<final_super>(component):

@hide_in_editor
derived_test_component<native><epic_internal> := class(test_component):

@hide_in_editor
second_derived_test_component<native><epic_internal> := class(test_component):

@hide_in_editor
lambda_test_component<native><epic_internal> := class<final_super>(component):

    # Internal lifetime overrides
    OnInitializedInternal<native><override>():void
    OnAddedToSceneInternal<native><override>():void
    OnBeginSimulationInternal<native><override>():void
    OnEndSimulationInternal<native><override>():void
    OnRemovingFromSceneInternal<native><override>():void
    OnUninitializingInternal<native><override>():void

    OnSimulate<override>()<suspends>:void =
        OnSimulateInternal()
        defer{ OnSimulateCancelledInternal() }
        NopEvent.Await()

    OnSimulateInternal<native>():void
    OnSimulateCancelledInternal<native>():void
    NopEvent:event(tuple()) = event(tuple()){}

# Identical to lamba_test_component. Used to test exclusive component type scenarios.
@hide_in_editor
lambda_test_component_2<native><epic_internal> := class<final_super>(component):

    # Internal lifetime overrides
    OnInitializedInternal<native><override>():void
    OnAddedToSceneInternal<native><override>():void
    OnBeginSimulationInternal<native><override>():void
    OnEndSimulationInternal<native><override>():void
    OnRemovingFromSceneInternal<native><override>():void
    OnUninitializingInternal<native><override>():void

    OnSimulate<override>()<suspends>:void =
        OnSimulateInternal()
        defer{ OnSimulateCancelledInternal() }
        NopEvent.Await()

    OnSimulateInternal<native>():void
    OnSimulateCancelledInternal<native>():void
    NopEvent:event(tuple()) = event(tuple()){}

@hide_in_editor
test_prefab_component<native><epic_internal> := class<final_super>(component):
    @editable
    TestInt<native><public>:int = 0

@hide_in_editor
test_prefab_entity<native><epic_internal> := class<final_super>(entity):
    @editable
    TestInt<native><public>:int = 0

# A component that keeps a prefab from being <concrete> until RequiredInt is given a value
@hide_in_editor
unset_property_component<native><epic_internal> := class<final_super>(component):
    @editable
    RequiredInt<native><public>:int

property_component<native><epic_internal> := class<final_super>(component):
    @editable
    Integer<native><public>:int = 0
    @editable
    String<native><public>:string = ""

@hide_in_editor
derived_entity<epic_internal> := class<concrete>(entity):

@hide_in_editor
test_entity<native><epic_internal> := class<concrete>(entity):
    
    @field("OwnedEntities")
    Child<native>:entity = entity{}
    @field("OwnedEntities")
    OptChild<native>:?entity = option { entity{} }
    @field("OwnedEntities")
    OptChild_2<native>:?entity = false

    @field("Components")
    TestComponent<native>:test_component = test_component{ Entity:=GetSelfEntityForComponentInitialization() }
    @field("Components")
    OptTestComponent2<native>:?test_component_2 = option{ test_component_2{ Entity:=GetSelfEntityForComponentInitialization() } }
    @field("Components")
    OptTestComponent2_2<native>:?test_component_2 = false

@hide_in_editor
derived_test_entity<native><epic_internal> := class<concrete>(test_entity):

    @field("OwnedEntities")
    ChildInDerived<native>:entity = entity{}
    @field("OwnedEntities")
    OptChildInDerived<native>:?entity = option { entity{} }
    @field("OwnedEntities")
    OptChildInDerived_2<native>:?entity = false

    @field("Components")
    TestComponentInDerived<native>:test_component = test_component{ Entity:=GetSelfEntityForComponentInitialization() }
    @field("Components")
    OptTestComponent2InDerived<native>:?test_component_2 = option{ test_component_2 { Entity:=GetSelfEntityForComponentInitialization() } }
    @field("Components")
    OptTestComponent2InDerived_2<native>:?test_component_2 = false

@hide_in_editor
overridden_test_entity<native><epic_internal> := class<concrete>(test_entity):

    @field("OwnedEntities")
    Child<override>:entity = derived_entity{}
    @field("OwnedEntities")
    OptChild<override>:?entity = false
    @field("OwnedEntities")
    OptChild_2<override>:?entity = option{ entity{} }

    @field("Components")
    TestComponent<override>:test_component = derived_test_component { Entity:=GetSelfEntityForComponentInitialization() }
    @field("Components")
    OptTestComponent2<override>:?test_component_2 = false
    @field("Components")
    OptTestComponent2_2<override>:?test_component_2 = option{ test_component_2 { Entity:=GetSelfEntityForComponentInitialization() } }

@hide_in_editor
field_access_test_entity<native><epic_internal> := class<concrete>(entity):

    @field("Components")
    PublicComponent<native>:test_component = test_component{ Entity:=GetSelfEntityForComponentInitialization() }
    @field_attribute{FieldName := "Components", Access := "epic_internal"}
    HiddenComponent<native>:test_component_2 = test_component_2{ Entity:=GetSelfEntityForComponentInitialization() }
    @field_attribute{FieldName := "Components", Access := "internal"}
    InternalComponent<native><public>:property_component = property_component{ Entity:=GetSelfEntityForComponentInitialization() }
    @field_attribute{FieldName := "Components", Access := "scoped", AccessScopes := array{"/Game/FieldAccessTestScope"}}
    ScopedComponent<native>:test_prefab_component = test_prefab_component{ Entity:=GetSelfEntityForComponentInitialization() }

@hide_in_editor
@transient
transient_test_type<native><epic_internal> := class:
    var TestValue<public>:int = 10
    block:
        set TestValue += 10

@hide_in_editor
transform_intrinsic_test_component<native><epic_internal> := class<final_super>(component):
    SetAndReadGlobalForward<native_callable><epic_internal>(Target:entity, Forward:float):float =
        Target.SetGlobalTransform(transform{Translation := vector3{Forward := Forward, Left := 0.0, Up := 0.0}})
        Target.GetGlobalTransform().Translation.Forward

    SetGlobalAsVoidValue<native_callable><epic_internal>(Target:entity, Forward:float):float =
        VoidValue:void = Target.SetGlobalTransform(transform{Translation := vector3{Forward := Forward, Left := 0.0, Up := 0.0}})
        IgnoreVoid(VoidValue, Target.SetGlobalTransform(transform{Translation := vector3{Forward := Forward + 5.0, Left := 0.0, Up := 0.0}}))
        Target.GetGlobalTransform().Translation.Forward

    IgnoreVoid<private>(First:void, Second:void):void = {}