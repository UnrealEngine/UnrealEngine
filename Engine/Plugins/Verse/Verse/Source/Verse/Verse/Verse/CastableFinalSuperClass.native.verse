# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
using { /Verse.org/Native } # For the doc attribute

@available{MinUploadedAtFNVersion := 3300}
@doc("Return an immediate subclass of base_type that is <castable> and <final_super> and is also shared with Instance. Otherwise failure.")
GetCastableFinalSuperClass<epic_internal><native>(base_type:type, Instance:base_type)<reads><decides> : castable_subtype(base_type)

@available{MinUploadedAtFNVersion := 3300}
@doc("Return an immediate subclass of base_type that is <castable> and <final_super> and is also shared with sub_type. Otherwise failure.")
GetCastableFinalSuperClassFromType<epic_internal><native>(base_type:type, sub_type:subtype(base_type))<reads><decides> : castable_subtype(base_type)
