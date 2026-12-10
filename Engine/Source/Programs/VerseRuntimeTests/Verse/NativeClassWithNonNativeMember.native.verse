# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

non_native_class := class {}


native_class_with_non_native_member<native> := class:
    # This data member uses a non-native class as its type. This tests that the native class
    # doesn't need to know about the definition of NonNativeClass.
    x:non_native_class = non_native_class{}
