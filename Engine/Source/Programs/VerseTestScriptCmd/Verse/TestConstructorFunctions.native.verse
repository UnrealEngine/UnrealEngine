# Copyright Epic Games, Inc. All Rights Reserved.

external_constructor_function_class1<public> := class:
    Property1<public>:int

MakeExternalConstructorFunctionClass1<public><constructor>(Arg:int) := external_constructor_function_class1:
    Property1 := Arg
