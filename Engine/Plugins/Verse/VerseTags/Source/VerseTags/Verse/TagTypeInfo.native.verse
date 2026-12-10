# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }

@doc("Utility structure which allows users to select a tag when exposed to editor")
@import_as("/Script/VerseTags.FVerseTagTypeInfo")
tag_type_info<native><epic_internal> := struct<concrete>{}

@doc("Utility function to allow for easy construction from editor exposable tag_type_info")
MakeTag<native><epic_internal>(TagTypeInfo:tag_type_info)<decides><transacts>:tag

@deprecated{Message := "Use `tag_type_info` instead."}
@doc("Deprecated alias, use `tag_type_info` instead.")
tag_selector<epic_internal> := tag_type_info