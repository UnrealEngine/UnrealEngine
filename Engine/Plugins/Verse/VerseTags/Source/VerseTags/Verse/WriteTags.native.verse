# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }

@doc("An interface representing a mutable collection of tags.")
@available{MinUploadedAtFNVersion := 4500}
write_tags<public><native> := interface<internal>:
    @doc("Adds a `tag` instance to this container. Returns a `tag_key` that is uniquely associated with the added instance.")
    # Public through has_tags since before write_tags existed, so every upload keeps reaching it there.
    @available{MinUploadedAtFNVersion := 0}
    AddTag<native_callable><public>(Tag:tag)<transacts>:tag_key

    @doc("Removes the tag instance associated with the `tag_key`, succeeds if an instance was removed, fails otherwise.")
    # Public through has_tags since before write_tags existed, so every upload keeps reaching it there.
    @available{MinUploadedAtFNVersion := 0}
    RemoveTag<native_callable><public>(Key:tag_key)<transacts><decides>:void

    @doc("Removes all tag instances of type `tag_type`, succeeds if at least one instance was removed, fails otherwise.")
    # Public through has_tags since before write_tags existed, so every upload keeps reaching it there.
    @available{MinUploadedAtFNVersion := 0}
    RemoveAllTags<native_callable><public>(tag_type:castable_subtype(tag))<transacts><decides>:void

    @doc("Removes all tag instances that are not of type `tag_type`, succeeds if at least one instance was removed, fails otherwise.")
    # Public through has_tags since before write_tags existed, so every upload keeps reaching it there.
    @available{MinUploadedAtFNVersion := 0}
    RemoveAllTagsExcept<native_callable><public>(tag_type:castable_subtype(tag))<transacts><decides>:void

    @doc("Removes all tag instances that are not of any of the types in `tag_types`, succeeds if at least one instance was removed, fails otherwise.")
    # Public through has_tags since before write_tags existed, so every upload keeps reaching it there.
    @available{MinUploadedAtFNVersion := 0}
    RemoveAllTagsExcept<native_callable><public>(tag_types:[]castable_subtype(tag))<transacts><decides>:void

@doc("An internal proxy object to ensure write only access.")
@available{MinUploadedAtFNVersion := 4500}
write_tags_proxy<native><internal> := class<internal><final>(write_tags):
    ProxySource<native><internal>:write_tags

    AddTag<override>(Tag:tag)<transacts>:tag_key = ProxySource.AddTag(Tag)

    RemoveTag<override>(Key:tag_key)<transacts><decides>:void = ProxySource.RemoveTag[Key]

    RemoveAllTags<override>(tag_type:castable_subtype(tag))<transacts><decides>:void = ProxySource.RemoveAllTags[tag_type]

    RemoveAllTagsExcept<override>(tag_type:castable_subtype(tag))<transacts><decides>:void = ProxySource.RemoveAllTagsExcept[tag_type]

    RemoveAllTagsExcept<override>(tag_types:[]castable_subtype(tag))<transacts><decides>:void = ProxySource.RemoveAllTagsExcept[tag_types]

@doc("Returns a write only object for `TaggedObject`. Returns `TaggedObject` itself if it already is a write only object.")
@available{MinUploadedAtFNVersion := 4500}
AsWriteOnly<native><public>(TaggedObject:write_tags)<reads><converges>:write_tags
