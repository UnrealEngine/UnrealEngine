# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }

@import_as("/*.FVEmptyNativeStruct")
empty_native_struct<native> := struct:

empty_native_struct_vni<native> := struct:

EmptyNativeStruct := module:
    Test<native_callable>(Arg:empty_native_struct):empty_native_struct = Arg
    TestTuple<native_callable>(Arg:tuple(int, empty_native_struct, int)):tuple(int, empty_native_struct, int) = Arg
    TestOption<native_callable>(Arg:?empty_native_struct):?empty_native_struct = Arg

EmptyNativeStruct_vni := module:
    Test<native_callable>(Arg:empty_native_struct_vni):empty_native_struct_vni = Arg
    TestTuple<native_callable>(Arg:tuple(int, empty_native_struct_vni, int)):tuple(int, empty_native_struct_vni, int) = Arg
    TestOption<native_callable>(Arg:?empty_native_struct_vni):?empty_native_struct_vni = Arg
