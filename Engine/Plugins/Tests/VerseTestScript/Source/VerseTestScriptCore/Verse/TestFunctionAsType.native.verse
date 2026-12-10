# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

verse_vm_only {
TestFunctionAsType<public>(X:int)<closed><computes>:string = "{X}"

test_function_as_type<public> := class:
    X<public>:TestFunctionAsType

test_function_as_type_iface<public> := interface:
    X<public>:TestFunctionAsType
}
