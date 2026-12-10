# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }

@import_as("/Script/VerseTags.UVerseTagBase")
tag_base<native> := class<abstract>:

@doc("A base type used for tagging objects in order to hierarchically evaluate an objects classification.")
tag<native><public> := class<abstract><castable>(tag_base){}

@doc("Get a string representation of the tag. Useful for debugging.")
@deprecated{Message := "Use `ToDiagnostic` for printing debugging info instead.", DiscontinuedAtFNVersion := 4700}
ToString<native><epic_internal>(:tag)<computes>:string

@doc("Succeeds if Left and Right are equal.")
Equals<native><epic_internal>(Left:tag, Right:tag)<decides><transacts>:void

@doc("Utility function to allow for easy construction from subclass")
@deprecated{Message := "Use `castable_concrete_subtype` for producing a `tag` instance from a tag subtype instead.", DiscontinuedAtFNVersion := 4700}
MakeTagFromSubClass<native><epic_internal>(tag_type:castable_subtype(tag))<transacts><decides>:tag
