# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

@attribscope_class @attribscope_data @customattribhandler
field_attribute<epic_internal> := class<epic_internal><computes>(attribute):
    FieldName<epic_internal>:string
    # Access the promoted value carries inside the destination array:
    # any Verse access level keyword ("public", "internal", "protected", "private", "scoped", "epic_internal").
    # Independent of the member's own access specifier, so the member can stay hidden while the value shows in the editor.
    Access<epic_internal>:string = "public"
    # Module paths granting access, used only when Access is "scoped" (required then, rejected otherwise).
    # Paths are stored as written and never resolved, so a path that names no module grants access to nobody, the declaring module included.
    AccessScopes<epic_internal>:[]string = array{}

field<epic_internal><constructor>(FieldName:string)<computes> := field_attribute:
    FieldName := FieldName
