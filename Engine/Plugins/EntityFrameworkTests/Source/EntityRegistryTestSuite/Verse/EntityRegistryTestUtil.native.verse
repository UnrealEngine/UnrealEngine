# Copyright Epic Games, Inc. All Rights Reserved.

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
