# Copyright Epic Games, Inc. All Rights Reserved.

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
