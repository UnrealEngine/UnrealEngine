# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }
using { /Verse.org/SceneGraph }
using { /Verse.org/Simulation }

# Internal helper component that is holding entity instances cached by typ end by present components
@hide_in_editor
entity_registry_component<native><epic_internal> := class<epic_internal><final_super>(component){}