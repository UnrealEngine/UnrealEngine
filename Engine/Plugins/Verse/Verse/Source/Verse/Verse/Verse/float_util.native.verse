# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native } # For the doc attribute

@rtfm_always_open
@doc("Returns the smallest `int` that is greater than or equal to `Val`.\n{
     }Fails if `not IsFinite(Val)`.")
Ceil<native><public>(Val:float)<reads><predicts><decides>:int

@rtfm_always_open
@doc("Returns the largest `int` that is less than or equal to `Val`.\n{
     }Fails if `not IsFinite(Val)`.")
Floor<native><public>(Val:float)<reads><predicts><decides>:int

@rtfm_always_open
@doc("Returns `Val` rounded to the nearest `int`. When the fractional part of `Val` is `0.5`, {
     }rounds to the nearest *even* `int` (per the IEEE-754 default rounding mode).\n{
     }Fails if `not IsFinite(Val)`.")
Round<native><public>(Val:float)<reads><predicts><decides>:int

@rtfm_always_open
@doc("Returns the `int` that equals `Val` without the fractional part.\n{
     }Fails if `not IsFinite(val)`.")
Int<native><public>(Val:float)<reads><predicts><decides>:int

# TODO: Add format specifiers
@doc("Makes a `string` representation of `Val`.")
ToString<native><public>(Val:float)<predicts><reads>:string
