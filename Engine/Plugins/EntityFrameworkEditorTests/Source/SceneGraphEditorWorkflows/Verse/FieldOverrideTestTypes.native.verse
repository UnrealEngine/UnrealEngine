# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }
using { /Verse.org/SceneGraph }
using { /Verse.org/Simulation }

@hide_in_editor
field_override_test_component<native><epic_internal> := class<final_super>(component):
    var Value<native><epic_internal>:float = 1.0

@hide_in_editor
field_override_test_child_entity<native><epic_internal> := class<concrete>(entity):
    @field("Components")
    ChildComponent<native><epic_internal>:field_override_test_component = field_override_test_component:
        Entity := GetSelfEntityForComponentInitialization()

@hide_in_editor
field_override_test_middle_entity<native><epic_internal> := class<concrete>(entity):
    # The middle entity's initializer overrides its nested entity's @field component.
    @field("OwnedEntities")
    GrandChild<native><epic_internal>:field_override_test_child_entity = field_override_test_child_entity:
        ChildComponent := field_override_test_component:
            Entity := GetSelfEntityForComponentInitialization()
            Value := 3.0

# Its only @field sources are optional, so a subclass that unsets them leaves nothing to rebuild the destination arrays from.
@hide_in_editor
field_override_test_optional_entity<native><epic_internal> := class<concrete>(entity):
    @field("OwnedEntities")
    OptionalChild<native><epic_internal>:?entity = option{ entity{} }

    @field("Components")
    OptionalComponent<native><epic_internal>:?field_override_test_component = option:
        field_override_test_component:
            Entity := GetSelfEntityForComponentInitialization()

# Unsets the inherited sources and restates @field on the overrides.
@hide_in_editor
field_override_test_unset_entity<native><epic_internal> := class<concrete>(field_override_test_optional_entity):
    @field("OwnedEntities")
    OptionalChild<override>:?entity = false

    @field("Components")
    OptionalComponent<override>:?field_override_test_component = false

# Like a creator's Verse class: not native, and unsets the inherited sources without @field.
@hide_in_editor
field_override_test_creator_unset_entity<epic_internal> := class<concrete>(field_override_test_optional_entity):
    OptionalChild<override>:?entity = false
    OptionalComponent<override>:?field_override_test_component = false

@hide_in_editor
field_override_test_entity<native><epic_internal> := class<concrete>(entity):
    # The parent's initializer overrides the child's @field component.
    @field("OwnedEntities")
    OverriddenChild<native><epic_internal>:field_override_test_child_entity = field_override_test_child_entity:
        ChildComponent := field_override_test_component:
            Entity := GetSelfEntityForComponentInitialization()
            Value := 2.0

    # The child's @field component is left at its class default.
    @field("OwnedEntities")
    DefaultChild<native><epic_internal>:field_override_test_child_entity = field_override_test_child_entity{}

    # The parent's initializer overrides the @field component of an entity nested two levels down.
    @field("OwnedEntities")
    OverriddenMiddle<native><epic_internal>:field_override_test_middle_entity = field_override_test_middle_entity:
        GrandChild := field_override_test_child_entity:
            ChildComponent := field_override_test_component:
                Entity := GetSelfEntityForComponentInitialization()
                Value := 4.0

    # The middle entity is left at its class default, which overrides its nested entity's @field component.
    @field("OwnedEntities")
    DefaultMiddle<native><epic_internal>:field_override_test_middle_entity = field_override_test_middle_entity{}

    # The parent's initializer unsets every @field source of the nested entity.
    @field("OwnedEntities")
    UnsetChild<native><epic_internal>:field_override_test_optional_entity = field_override_test_optional_entity:
        OptionalChild := false
        OptionalComponent := false
