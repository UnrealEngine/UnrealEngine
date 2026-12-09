# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }
using { /Verse.org/SceneGraph }
using { /Verse.org/Simulation }

#############################################################
# Entities
#############################################################

@hide_in_editor
entity_registry_test_entity<native><epic_internal> := class(entity) {}

@hide_in_editor
entity_registry_not_used_test_entity<native><epic_internal> := class(entity) {}

#############################################################
# Components
#############################################################

@hide_in_editor
entity_registry_test_component<native><epic_internal> := class<final_super>(component):

@hide_in_editor
entity_registry_other_test_component<native><epic_internal> := class<final_super>(component):

@hide_in_editor
entity_registry_unused_test_component<native><epic_internal> := class<final_super>(component):

# Base/derived pair used to cover queries made with a component base type while the instance is a
# subclass. Mirrors the shipped light_component/spot_light_component shape.
@hide_in_editor
entity_registry_base_test_component<native><epic_internal> := class<final_super>(component):

@hide_in_editor
entity_registry_derived_test_component<native><epic_internal> := class(entity_registry_base_test_component):

# Replaces the base component with the derived one from inside its own AddedToScene notification,
# reproducing the archetype mutator's replace step while the owning entity is mid-operation.
@hide_in_editor
entity_registry_replacing_test_component<native><epic_internal> := class<final_super>(component):
