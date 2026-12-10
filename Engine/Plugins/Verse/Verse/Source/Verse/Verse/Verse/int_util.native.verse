# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native } # For the doc attribute

# TODO: Add format specifiers for things like hex
@rtfm_always_open
@doc("Makes a printable `string` representation of `Val`.")
ToString<native><public>(Val:int)<computes><predicts>:string
