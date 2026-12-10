# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }
using { /Verse.org/SceneGraph }
using { /Verse.org/Simulation }
using { /Verse.org/Temporary/EpicGamesRestricted/Network }

@doc("Objects with values that cascade down the scene graph implement this interface. Style priority is the entity, then its components, then the parent chain, each parent the same way. The order between an entity's components is unspecified.")
@experimental
@available{MinUploadedAtFNVersion := 4500}
has_cascading_style<epic_internal><native> := interface<castable>:
    @doc("Returns the style cascaded down to this object: the next `StyleType` after `Self` in style priority. For a built-in text style interface, the result is a new snapshot with every field resolved; for any other interface it is the implementing object. Fails if there is none.")
    FindCascadedStyle<protected>(StyleType:castable_subtype(has_cascading_style))<decides><reads>:StyleType =
        StyleNatives.FindCascadedStyleInternal[Self, StyleType]

@doc("Style inheritance can be limited to a subgraph scope, with a list of style interface types that can escape the scope.")
@experimental
@available{MinUploadedAtFNVersion := 4500}
style_scope_component<epic_internal><native> := class<final_super>(component):
    @doc("Style interface types that cascade into the scope from outside. An empty list blocks every style, and `has_cascading_style` lets every style through. Any other listed type lets through itself and the types derived from it: a listed interface also lets through the interfaces derived from it and the classes implementing them, but not its base interfaces; a listed class lets through itself and its subclasses, but not the interfaces it implements.")
    @editable
    @replicated("")
    var EscapeStyleTypes<public><native>:[]castable_subtype(has_cascading_style) = array{}

@doc("Returns this entity's effective `StyleType`. For a built-in text style interface, the result is a new snapshot with every field resolved; for any other interface it is the nearest implementer of `StyleType` in style priority. Fails if no object in the cascade implements `StyleType`.")
@experimental
@available{MinUploadedAtFNVersion := 4500}
(Entity:entity).ResolveEffectiveStyle<epic_internal>(StyleType:castable_subtype(has_cascading_style))<decides><reads>:StyleType =
    StyleNatives.ResolveEffectiveStyleInternal[Entity, StyleType]

# The callers, FindCascadedStyle and ResolveEffectiveStyle, are outside this module, so its natives are <public>.
# They stay @experimental because their signatures use the experimental has_cascading_style.
@available{MinUploadedAtFNVersion := 4500}
StyleNatives<internal> := module:
    @experimental
    @available{MinUploadedAtFNVersion := 4500}
    FindCascadedStyleInternal<native><public>(Style:has_cascading_style, StyleType:castable_subtype(has_cascading_style))<decides><reads>:StyleType

    @experimental
    @available{MinUploadedAtFNVersion := 4500}
    ResolveEffectiveStyleInternal<native><public>(Entity:entity, StyleType:castable_subtype(has_cascading_style))<decides><reads>:StyleType
