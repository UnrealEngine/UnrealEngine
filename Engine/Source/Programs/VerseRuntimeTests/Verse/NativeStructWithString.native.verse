# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }

@import_as("/*.FVNativeStructWithString")
native_struct_with_string<native> := struct:
    Property<native>:string

native_struct_with_string_vni<native> := struct:
    Property<native>:string

NativeStructWithString := module:
    Test<native_callable>(Arg:native_struct_with_string):native_struct_with_string = Arg

NativeStructWithString_vni := module:
    Test<native_callable>(Arg:native_struct_with_string_vni):native_struct_with_string_vni = Arg
