# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }
using { /Verse.org/SceneGraph }
using { /Verse.org/Simulation }
using { /Verse.org/Temporary/EpicGamesRestricted/Network }

@import_as("/Script/EntityTestSuite.UTestRootObjectNative")
test_rootobject_native<native> := class<computes><epic_internal>{}

test_rootobject_component<native><epic_internal> := class<final_super>(component):

	@editable:
	@display_name("StableRootObject")
    @replicated("")
    var<public> TestRootObject<native><epic_internal>:?test_rootobject = false


test_rootobject<native><epic_internal> := class(test_rootobject_native):

	@editable:
		EditorIgnoreAccessSpecifiers := true
	@display_name("ReplicatedInt")
    @replicated("")
    var<public> ReplicatedInt<native>:int = 0


@hide_in_editor
test_rootobject_holder_component<native><epic_internal> := class<final_super>(component):

    @replicated("")
    var HeldRootObject<native><epic_internal>:?test_rootobject = false
