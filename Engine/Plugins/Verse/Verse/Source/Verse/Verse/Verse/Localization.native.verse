# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }

@doc("Used for message localization.")
@cpp_name("verse::locale")
locale<public><native> := struct<epic_internal> {}

@doc("A localizable text message.")
@cpp_name("verse::message")
@ignore_constructor_access_specifier
message<public><native> := class<epic_internal>:
    @validator_ignore_access_specifiers
    Key<epic_internal><native> : string = "" # should be 'path', see SOL-3214
    @validator_ignore_access_specifiers
    DefaultText<epic_internal><native> : string = ""
    @validator_ignore_access_specifiers
    Substitutions<epic_internal><native> : [string]localizable_value = map{}

@doc("Makes a `string` by localizing `Message` based on the current `locale`.")
Localize<public><native>(Message:message)<reads>: string

Localize(Value:string, ?Where:locale)<reads> : string = Value
Localize(Value:int, ?Where:locale)<reads> : string = ToString(Value)
Localize(Value:float, ?Where:locale)<reads> : string = ToString(Value)

@available{MinUploadedAtFNVersion := 4100} # Guarding against name collision in already published projects.
@doc("Makes a `message` by concatenating `Separator` between the elements of `Messages`.")
Join<native><public>(Messages:[]message, Separator:message)<transacts>:message

# localizable_value is a temporary implementation detail that is required to
# hold the captured values. eventually this will get removed and replaced
# by capturing lambdas
@cpp_name("verse::localizable_value")
localizable_value<native><epic_internal> := class:

@cpp_name("verse::localizable_string")
localizable_string<native><epic_internal> := class<internal>(localizable_value):
    Value<internal><native> : string

MakeLocalizableValue<epic_internal>(V:string):localizable_string = localizable_string{Value:=V}

@cpp_name("verse::localizable_int")
localizable_int<native><epic_internal> := class<internal>(localizable_value):
    Value<internal><native> : int

MakeLocalizableValue<epic_internal>(V:int):localizable_int = localizable_int{Value:=V}

@cpp_name("verse::localizable_float")
localizable_float<native><epic_internal> := class<internal>(localizable_value):
    Value<internal><native> : float

MakeLocalizableValue<epic_internal>(V:float):localizable_float = localizable_float{Value:=V}

@cpp_name("verse::localizable_message")
localizable_message<native><epic_internal> := class<internal>(localizable_value):
    Value<internal><native> : message

MakeLocalizableValue<epic_internal>(V:message):localizable_message = localizable_message{Value:=V}

# internals

MakeMessageInternal<native><epic_internal>(K:string, D:string, S:[string]localizable_value)<converges>: message

# Substitution-free variant of MakeMessageInternal. Desugared `<localizes>` definitions without
# parameters call this so no empty `map{}` argument needs to be built and coerced.
MakeMessageLiteral<native><epic_internal>(K:string, D:string)<converges>: message
