# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

my_concrete_class := class<concrete>:
    Foo:int = 42
    Bar:int = 4711

my_nonconcrete_class := class:
    Foo:int = 42
    Bar:int
