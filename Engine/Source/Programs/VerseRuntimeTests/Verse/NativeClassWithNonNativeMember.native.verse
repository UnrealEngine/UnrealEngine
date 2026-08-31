# Copyright Epic Games, Inc. All Rights Reserved.

non_native_class := class {}


native_class_with_non_native_member<native> := class:
    # This data member uses a non-native class as its type. This tests that the native class
    # doesn't need to know about the definition of NonNativeClass.
    x:non_native_class = non_native_class{}
