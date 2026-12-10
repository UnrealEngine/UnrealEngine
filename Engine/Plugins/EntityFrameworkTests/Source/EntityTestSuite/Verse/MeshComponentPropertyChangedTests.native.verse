# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Assets }
using { /Verse.org/Native }
using { /Verse.org/SceneGraph }
using { /Verse.org/Simulation }

# Compiled mesh_component subclass for OnPropertyChangedFromVerse tests.
# Declares one non-object var and one material-slot var matching Cube's slot 0.
@hide_in_editor
test_property_changed_mesh_component<native><epic_internal> := class<final><epic_internal>(mesh_component):
    var CustomFlag<epic_internal>:logic = false
    var WorldGridMaterial<epic_internal>:material = material{}
