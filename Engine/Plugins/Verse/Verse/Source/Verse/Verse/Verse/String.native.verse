# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using{/Verse.org/Native}

@doc("Makes a `string` by concatenating `Separator` between the elements of `Strings`.")
Join<native><public>(Strings:[]string, Separator:string)<computes><predicts>:string

@doc("Returns `String` without modification.")
ToString<public>(String:string)<computes><predicts>:string = String

@rtfm_always_open
@doc("Makes a `string` from `Character`.")
ToString<native><public>(Character:char)<computes><predicts>:string

@rtfm_always_open
@doc("Makes a `string` by converting `Character` to UTF-8 from UTF-32.")
ToString<native><epic_internal>(Character:char32)<computes><predicts>:string
