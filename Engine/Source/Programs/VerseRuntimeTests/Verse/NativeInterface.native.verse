# Copyright Epic Games, Inc. All Rights Reserved.

using { /Verse.org/Native }

@import_as("/*.FVNativeInterfaceStruct")
native_interface_struct<native><public> := struct<concrete><computes>:
    MyVar<native><public>:int := 42

native_interface_struct_vni<native><public> := struct<concrete><computes>:
    MyVar<native><public>:int := 42

native_interface<native> := interface:
    MyFunc<public><native_callable>()<transacts>:native_interface_struct

native_interface_vni<native> := interface:
    MyFunc<public><native_callable>()<transacts>:native_interface_struct_vni
