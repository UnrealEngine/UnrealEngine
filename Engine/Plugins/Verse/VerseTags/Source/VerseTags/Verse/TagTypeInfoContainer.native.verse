# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }

@doc("Utility structure which allows users to select a tag when exposed to editor")
@import_as("/Script/VerseTags.FVerseTagTypeInfoContainer")
tag_type_info_container<native><epic_internal> := struct<concrete>{}

@doc("Returns the `tag` types selected in `TagTypeInfoContainer`, ready for use with the `has_tags` queries.\n{
    }Entries that do not name a valid, concrete `tag` type are skipped.")
@experimental
GetTagTypes<native><epic_internal>(TagTypeInfoContainer:tag_type_info_container)<transacts>:[]castable_concrete_subtype(tag)

@doc("Utility function to allow for easy construction from editor exposable `tag_type_info_container`")
@deprecated{Message := "Part of the old `tag_container` API. Use the experimental `GetTagTypes` and the `has_tags` interface instead."}
MakeTagContainer<native><epic_internal>(TagTypeInfoContainer:tag_type_info_container)<decides><transacts>:tag_container

@deprecated{Message := "Use `tag_type_info_container` instead."}
@doc("Deprecated alias, use `tag_type_info_container` instead.")
tag_selector_container<epic_internal> := tag_type_info_container