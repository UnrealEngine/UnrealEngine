# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }
using { /Verse.org/SceneGraph }

entity_query_iterator_interface<native><epic_internal> := interface<epic_internal>:
    NextValue<public><native_callable>()<decides><transacts>:entity

null_entity_query_iterator<native><epic_internal> := class<epic_internal>(entity_query_iterator_interface):
    NextValue<native><override>()<decides><transacts>:entity

entity_query_iterator<native><epic_internal> := class<epic_internal>(entity_query_iterator_interface):
    NextValue<native><override>()<decides><transacts>:entity

slow_entity_array_copy_query_iterator<native><epic_internal> := class<epic_internal>(entity_query_iterator_interface):
    NextValue<native><override>()<decides><transacts>:entity
