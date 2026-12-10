# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }

@doc("An interface representing a queryable collection of tags.")
@available{MinUploadedAtFNVersion := 4500}
read_tags<public><native> := interface<internal>:
    @doc("Succeeds if at least one tag of type `tag_type` is found in this container, fails otherwise.")
    # Public through has_tags since before read_tags existed, so every upload keeps reaching it there.
    @available{MinUploadedAtFNVersion := 0}
    ContainsTag<native_callable><public>(tag_type:castable_subtype(tag))<decides><reads>:void

    @doc("Fails if at least one type in `tag_types` cannot be found in this container, succeeds otherwise. Note that this means that if `tag_types` is empty this call succeeds.")
    # Public through has_tags since before read_tags existed, so every upload keeps reaching it there.
    @available{MinUploadedAtFNVersion := 0}
    ContainsAllTags<native_callable><public>(tag_types:[]castable_subtype(tag))<decides><reads>:void

    @doc("Succeeds if at least one of the types in `tag_types` is found in this container, fails otherwise. Note that this means that if `tag_types` is empty this call fails.")
    # Public through has_tags since before read_tags existed, so every upload keeps reaching it there.
    @available{MinUploadedAtFNVersion := 0}
    ContainsAnyTag<native_callable><public>(tag_types:[]castable_subtype(tag))<decides><reads>:void

@doc("An internal proxy object to ensure read only access.")
@available{MinUploadedAtFNVersion := 4500}
read_tags_proxy<native><internal> := class<internal><final>(read_tags):
    ProxySource<native><internal>:read_tags

    ContainsTag<override>(tag_type:castable_subtype(tag))<decides><reads>:void = ProxySource.ContainsTag[tag_type]

    ContainsAllTags<override>(tag_types:[]castable_subtype(tag))<decides><reads>:void = ProxySource.ContainsAllTags[tag_types]

    ContainsAnyTag<override>(tag_types:[]castable_subtype(tag))<decides><reads>:void = ProxySource.ContainsAnyTag[tag_types]

@doc("Returns a read only object for `TaggedObject`. Returns `TaggedObject` itself if it already is a read only object.")
@available{MinUploadedAtFNVersion := 4500}
AsReadOnly<native><public>(TaggedObject:read_tags)<reads><converges>:read_tags
