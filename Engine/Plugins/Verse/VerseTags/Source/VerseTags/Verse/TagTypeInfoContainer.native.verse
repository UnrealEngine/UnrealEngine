# Copyright Epic Games, Inc. All Rights Reserved.

using { /Verse.org/Native }

@doc("Utility structure which allows users to select a tag when exposed to editor")
@import_as("/Script/VerseTags.FVerseTagTypeInfoContainer")
tag_type_info_container<native><epic_internal> := struct<concrete>{}

@doc("Utility function to allow for easy construction from editor exposable tag_type_info_container")
MakeTagContainer<native><epic_internal>(TagTypeInfoContainer:tag_type_info_container)<decides><transacts>:tag_container

@deprecated{Message := "Use `tag_type_info_container` instead."}
@doc("Deprecated alias, use `tag_type_info_container` instead.")
tag_selector_container<epic_internal> := tag_type_info_container