# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }
using { /Verse.org/SceneGraph }

####################################################
# Search down entity tree
####################################################

@doc("Finds all descendant entities including `InEntity` of type `entity_type`.\n{
      }The order of the returned entities is unspecified and subject to change.")
(InEntity:entity).FindDescendantEntities<native><public>(entity_type:castable_subtype(entity))<transacts>:generator(entity_type)

@doc("Finds all descendant entities including `InEntity` containing a component of type `component_type`.\n{
      }The order of the returned entities is unspecified and subject to change.")
(InEntity:entity).FindDescendantEntitiesWithComponent<native><public>(component_type:castable_subtype(component))<transacts>:generator(entity)

@doc("Finds all components attached to descendant entities to and including `InEntity` of type `component_type`.\n{
      }The order of the returned components is unspecified and subject to change.")
(InEntity:entity).FindDescendantComponents<native><public>(component_type:castable_subtype(component))<predicts><transacts>:generator(component_type)

####################################################
# Search up entity tree
####################################################

@doc("Finds all ancestor entities to `InEntity` of type `entity_type`.\n{
      }The order of the returned entities is unspecified and subject to change.")
(InEntity:entity).FindAncestorEntities<native><public>(entity_type:castable_subtype(entity))<transacts>:generator(entity_type)

@doc("Finds all ancestor entities to `InEntity` containing a component of type `component_type`.\n{
      }The order of the returned entities is unspecified and subject to change.")
(InEntity:entity).FindAncestorEntitiesWithComponent<native><public>(component_type:castable_subtype(component))<transacts>:generator(entity)

(InEntity:entity).FindAncestorEntitiesWithComponentPredicts<native><epic_internal>(component_type:castable_subtype(component))<predicts><transacts>:generator(entity)

@doc("Finds all components attached to ancestor entities to `InEntity` of type `component_type`.\n{
      }The order of the returned components is unspecified and subject to change.")
(InEntity:entity).FindAncestorComponents<native><public>(component_type:castable_subtype(component))<transacts><predicts>:generator(component_type)
