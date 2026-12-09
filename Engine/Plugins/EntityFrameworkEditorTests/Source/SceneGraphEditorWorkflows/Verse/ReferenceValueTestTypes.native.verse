# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }
using { /Verse.org/SceneGraph }
using { /Verse.org/Simulation }

# InitCDO outers objects constructed by a CDO subobject's archetype (the entries below) to the CDO rather than to the subobject that
# references them, so in a prefab they are instanced at the root level alongside the component.

@hide_in_editor
reference_value_test_entry<native><epic_internal> := class<concrete><unique>:
    @editable
    var Value<native><epic_internal>:float = 1.0

# The child is constructed by the nested entry's archetype, so it is also outered to the CDO, as a sibling of the nested entry.
@hide_in_editor
reference_value_test_nested_entry<native><epic_internal> := class<concrete><unique>:
    @editable
    Child<native><epic_internal>:reference_value_test_entry = reference_value_test_entry{}

@hide_in_editor
reference_value_test_component<native><epic_internal> := class<final_super>(component):
    @editable
    var Entries<native><epic_internal>:[]reference_value_test_entry = array{}

    @editable
    var NestedEntries<native><epic_internal>:[]reference_value_test_nested_entry = array{}

    # References to other entities in the same prefab, which are instanced at the root level but are not owned by the component.
    @editable
    var EntityReferences<native><epic_internal>:[]entity = array{}

    # Assigned the same entry by the entity's initializer.
    @editable
    PairFirst<native><epic_internal>:reference_value_test_entry = reference_value_test_entry{}

    @editable
    PairSecond<native><epic_internal>:reference_value_test_entry = reference_value_test_entry{}

    # Assigned an entry extracted from a temporary by the entity's initializer, so it is outered to the discarded temporary.
    @editable
    Extracted<native><epic_internal>:reference_value_test_entry = reference_value_test_entry{}

@hide_in_editor
reference_value_test_entity<native><epic_internal> := class<concrete>(entity):
    @field("Components")
    TestComponent<native><epic_internal>:reference_value_test_component = block:
        Pair := reference_value_test_entry{Value := 5.0}
        reference_value_test_component:
            Entity := GetSelfEntityForComponentInitialization()
            Entries := array:
                reference_value_test_entry{Value := 2.0}
                reference_value_test_entry{Value := 3.0}
            NestedEntries := array:
                reference_value_test_nested_entry{Child := reference_value_test_entry{Value := 4.0}}
            PairFirst := Pair
            PairSecond := Pair
            Extracted := reference_value_test_nested_entry{Child := reference_value_test_entry{Value := 7.0}}.Child
