# Copyright Epic Games, Inc. All Rights Reserved.

using { /Verse.org/Native }
using { /Verse.org/SceneGraph }
using { /Verse.org/Simulation }

prefab_test_component<native><epic_internal> := class<final_super>(component){}

@hide_in_editor
hidden_in_editor_prefab_test_component<native><epic_internal> := class<final_super>(component){}
