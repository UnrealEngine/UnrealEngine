# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/SceneGraph }
using { /Verse.org/Simulation }

# A component for the entity metadata tests (PayloadMode: what it does when its package is saved; 4 forces a template copy transient, 0 nothing).
@hide_in_editor
entity_metadata_test_payload_component<native><epic_internal> := class<final_super>(component):

    PayloadMode<native><epic_internal>:int = 0
