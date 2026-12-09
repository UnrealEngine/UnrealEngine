# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/SceneGraph }
using { /Verse.org/Simulation }

@hide_in_editor
test_component_key_component_base<native><epic_internal> := class<final_super>(component){}

@hide_in_editor
test_component_key_component_a<native><epic_internal> := class(test_component_key_component_base){}

@hide_in_editor
test_component_key_component_b<native><epic_internal> := class(test_component_key_component_base){}

