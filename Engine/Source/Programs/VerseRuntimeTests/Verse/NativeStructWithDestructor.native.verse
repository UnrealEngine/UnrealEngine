# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }

@import_as("/*.FVNativeStructWithDestructor")
native_struct_with_destructor<native> := struct:

native_struct_with_destructor_vni<native> := struct:

@import_as("/*.FVNativeStructWithNativeStructWithDestructor")
native_struct_with_native_struct_with_destructor<native> := struct:
    Property<native>:native_struct_with_destructor

native_struct_with_native_struct_with_destructor_vni<native> := struct:
    Property<native>:native_struct_with_destructor_vni

class_with_native_struct_with_native_struct_with_destructor<native> := class:
    Property<native>:native_struct_with_native_struct_with_destructor

class_with_native_struct_with_native_struct_with_destructor_vni<native> := class:
    Property<native>:native_struct_with_native_struct_with_destructor_vni

NativeStructWithDestructor := module:
    GetProperty<native>(:native_struct_with_destructor):int
    TestInput<native_callable>(Arg:native_struct_with_destructor):int =
        X := native_struct_with_native_struct_with_destructor{Property:=Arg}
        Y := class_with_native_struct_with_native_struct_with_destructor{Property:=X}
        GetProperty(Y.Property.Property)

NativeStructWithDestructor_vni := module:
    GetProperty<native>(:native_struct_with_destructor_vni):int
    TestInput<native_callable>(Arg:native_struct_with_destructor_vni):int =
        X := native_struct_with_native_struct_with_destructor_vni{Property:=Arg}
        Y := class_with_native_struct_with_native_struct_with_destructor_vni{Property:=X}
        GetProperty(Y.Property.Property)
