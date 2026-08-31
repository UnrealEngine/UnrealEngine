# Copyright Epic Games, Inc. All Rights Reserved.

my_concrete_class := class<concrete>:
    Foo:int = 42
    Bar:int = 4711

my_nonconcrete_class := class:
    Foo:int = 42
    Bar:int
