# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/SceneGraph }
using { /Verse.org/Simulation }

# Components of the entity metadata tests, owned by them so that they depend on no other test suite's classes.
# entity_metadata_test_key_component and the two classes derived from it share one component key type (the base's): an entity keeps
# one component per key type.
@hide_in_editor
entity_metadata_test_key_component<native><epic_internal> := class<final_super>(component){}

@hide_in_editor
entity_metadata_test_key_component_a<native><epic_internal> := class(entity_metadata_test_key_component){}

@hide_in_editor
entity_metadata_test_key_component_b<native><epic_internal> := class(entity_metadata_test_key_component){}

# A component of a key type of its own, with no value.
@hide_in_editor
entity_metadata_test_other_key_component<native><epic_internal> := class<final_super>(component){}

# A mesh component holding a plain hard reference (to a class object, not a subobject of the component): what a record must never hold,
# since the component's package saves the target only as an import. A mesh component class without record rules of its own (the rules of
# its parent class mesh_component apply).
@hide_in_editor
entity_metadata_test_hard_reference_component<epic_internal> := class<final_super>(mesh_component):
    TargetClass:subtype(entity) = entity
