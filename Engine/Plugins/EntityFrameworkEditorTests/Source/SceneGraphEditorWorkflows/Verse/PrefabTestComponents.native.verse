# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }
using { /Verse.org/SceneGraph }
using { /Verse.org/Simulation }
using { /Verse.org/Simulation/Tags }

prefab_test_component<native><epic_internal> := class<final_super>(component){}

@hide_in_editor
hidden_in_editor_prefab_test_component<native><epic_internal> := class<final_super>(component){}

# One editable property of each tag property type, for details-panel copy/paste tests.
@hide_in_editor
tag_paste_test_component<native><epic_internal> := class<final_super>(component):
    @editable{EditorIgnoreAccessSpecifiers := true}
    PasteTagTypeInfo:tag_type_info = tag_type_info{}

    @editable{EditorIgnoreAccessSpecifiers := true}
    PasteTagTypeInfoContainer:tag_type_info_container = tag_type_info_container{}

    @editable{EditorIgnoreAccessSpecifiers := true}
    PasteTagInstanceContainer:tag_instance_container = tag_instance_container{}

# Counts its lifecycle calls, for level entity tests.
lifecycle_counting_test_component<native><epic_internal> := class<final_super>(component):
    @editable{EditorIgnoreAccessSpecifiers := true}
    Value:int = 0
