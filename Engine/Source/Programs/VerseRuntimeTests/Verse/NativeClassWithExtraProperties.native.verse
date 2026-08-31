# Copyright Epic Games, Inc. All Rights Reserved.

native_class_with_extra_properties<public><native> := class:
    Property1<public><native>:int
    Property3<public><native>:int

NativeClassWithExtraProperties := module:
    Create<public><native>(:int, :int, :int):native_class_with_extra_properties
    GetProperty2<public><native>(:native_class_with_extra_properties):int
    Test<native_callable>(Arg1:int,Arg2:int,Arg3:int):int =
        X:native_class_with_extra_properties = Create(Arg1, Arg2, Arg3)
        X.Property1 + 2 * GetProperty2(X) + 3 * X.Property3
