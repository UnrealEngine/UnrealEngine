# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }

@import_as("/Script/VerseTags.UVerseTagContainerBase")
tag_container_base<native> := class<abstract>:

@doc("A mutable collection of tags.")
@deprecated{Message := "`tag_container` is part of the old tag API. Use `has_tags` via entity or the experimental `tag_set` instead."}
tag_container<native><epic_internal> := class<concrete>(tag_container_base, tag_view):

    @doc("Add the specified tag to the container.")
    Add<native><epic_internal>(Tag:tag):void

    @doc("Remove the specified tag from the container.")
    Remove<native><epic_internal>(Tag:tag)<decides>:void

    @doc("Adds all the tags from one container to this container NOTE: From set theory, this effectively is the union of the container this is called on with TagsToAdd.")
    Add<native><epic_internal>(TagsToAdd:[]tag):void

    @doc("Removes all tags in TagsToRemove from this container.")
    Remove<native><epic_internal>(TagsToRemove:[]tag):void

    @doc("Adds all the tags from one container to this container NOTE: From set theory, this effectively is the union of the container this is called on with TagsToAdd.")
    Add<native><epic_internal>(TagsToAdd:tag_container):void

    @doc("Removes all tags in TagsToRemove from this container.")
    Remove<native><epic_internal>(TagsToRemove:tag_container):void

    @doc("Remove all tags from the container. Will maintain slack by default.")
    Reset<native><epic_internal>():void

    @doc("Remove all tags from the container. Update the amount of slack pre-allocated for tags.")
    ResetWithSlack<native><epic_internal>(slack:int):void

    @doc("Determine if TagToCheck is present in this container, also checking against parent tags \{\"A.1\"\}.Has(\"A\") will return True, \{\"A\"\}.Has(\"A.1\") will return False If TagToCheck is not Valid it will always return False.")
    Has<native><override>(TagToCheck:tag)<decides><reads>:void

    @doc("Checks if this container contains ANY of the tags in the specified container, also checks against parent tags \{\"A.1\"\}.HasAny(\{\"A\",\"B\"\}) will return True, \{\"A\"\}.HasAny(\{\"A.1\",\"B\"\}) will return False If InTags is empty/invalid it will always return False.")
    HasAny<native><override>(InTags:[]tag)<decides><reads>:void

    @doc("Checks if this container contains ALL of the tags in the specified container, also checks against parent tags \{\"A.1\",\"B.1\"\}.HasAll(\{\"A\",\"B\"\}) will return True, \{\"A\",\"B\"\}.HasAll(\{\"A.1\",\"B.1\"\}) will return False If InTags is empty/invalid it will always return True, because there were no failed checks.")
    HasAll<native><override>(InTags:[]tag)<decides><reads>:void

    @doc("Checks if this container contains ANY of the tags in the specified container, also checks against parent tags \{\"A.1\"\}.HasAny(\{\"A\",\"B\"\}) will return True, \{\"A\"\}.HasAny(\{\"A.1\",\"B\"\}) will return False If InTags is empty/invalid it will always return False.")
    HasAny<native><epic_internal>(InTags:tag_container)<decides><reads>:void

    @doc("Checks if this container contains ALL of the tags in the specified container, also checks against parent tags \{\"A.1\",\"B.1\"\}.HasAll(\{\"A\",\"B\"\}) will return True, \{\"A\",\"B\"\}.HasAll(\{\"A.1\",\"B.1\"\}) will return False If InTags is empty/invalid it will always return True, because there were no failed checks.")
    HasAll<native><epic_internal>(InTags:tag_container)<decides><reads>:void

    @doc("Returns the number of explicitly added tags.")
    Num<native><epic_internal>()<reads>:int
    
    @doc("Returns a generator for the tags in this container. This is an expensive operation since it will create new tag instances for all tags in the container. Do preferably not use this function for anything else than debugging.")
    GetTags<native><epic_internal>()<transacts>:generator(tag)

@doc("Returns abbreviated human readable Tag list. Useful for debugging.")
@deprecated{Message := "Part of the old `tag_container` API. Use `has_tags` via entity or the experimental `tag_set` instead.."}
ToString<native><epic_internal>(:tag_container)<computes>:string

@doc("Create a tag container from an array of tags.")
@deprecated{Message := "Part of the old `tag_container` API. Use `has_tags` via entity or the experimental `tag_set` instead.."}
MakeTagContainer<native><epic_internal>(InTags:[]tag)<transacts>:tag_container

@doc("Succeeds if all tags in Left are found in Right and all tags in Right are found in Left.")
@deprecated{Message := "Part of the old `tag_container` API. To \"compare\" sets of tags use `tag_set` in combination with a setup of `[]castable_concrete_subtype(tag)`."}
Equals<native><epic_internal>(Left:tag_container, Right:tag_container)<decides><transacts>:void
