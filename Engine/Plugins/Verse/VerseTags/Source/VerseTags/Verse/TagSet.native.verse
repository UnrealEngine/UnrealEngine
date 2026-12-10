# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }

@doc("An experimental replacement for the `tag_container` class that uses the new `has_tags` api. as well as \n{
    }the new underlying overridable serializaion for tag instances.")
@experimental
tag_set<native><epic_internal> := class(has_tags, diagnosable):
    @doc("Adds a `tag` instance to this container. Returns a `tag_key` that is uniquely associated with the added instance.")
    AddTag<native><override>(Tag:tag)<transacts>:tag_key
    
    @doc("Removes the tag instance associated with the `tag_key`, succeeds if an instance was removed, fails otherwise.")
    RemoveTag<native><override>(Key:tag_key)<transacts><decides>:void
    
    @doc("Removes all tag instances of type `tag_type`, succeeds if at least one instance was removed, fails otherwise.")
    RemoveAllTags<native><override>(tag_type:castable_subtype(tag))<transacts><decides>:void
    
    @doc("Removes all tag instances that are not of type `tag_type`, succeeds if at least one instance was removed, fails otherwise.")
    RemoveAllTagsExcept<native><override>(tag_type:castable_subtype(tag))<transacts><decides>:void
    
    @doc("Removes all tag instances that are not of any of the types in `tag_types`, succeeds if at least one instance was removed, fails otherwise.")
    RemoveAllTagsExcept<native><override>(tag_types:[]castable_subtype(tag))<transacts><decides>:void

    @doc("Succeeds if at least one tag of type `tag_type` is found in this container, fails otherwise.")
    ContainsTag<native><override>(tag_type:castable_subtype(tag))<decides><reads>:void
    
    @doc("Fails if at least one type in `tag_types` cannot be found in this container, succeeds otherwise. Note that this means that if `tag_types` is empty this call succeeds.")
    ContainsAllTags<native><override>(tag_types:[]castable_subtype(tag))<decides><reads>:void
    
    @doc("Succeeds if at least of the types in `tag_types` is found in this container, fails otherwise. Note that this means that if `tag_types` is empty this call fails.")
    ContainsAnyTag<native><override>(tag_types:[]castable_subtype(tag))<decides><reads>:void

    @doc("Returns a human readable version of this `tag_set`.")
    GetDiagnostic<override><native>()<reads>:diagnostic

    @editable{EditorIgnoreAccessSpecifiers := true}
    @display_name("Tags")
    @doc("Internal container for the actual `tag` instances.")
    var InternalTags<private><native>:tag_instance_container := tag_instance_container{}
