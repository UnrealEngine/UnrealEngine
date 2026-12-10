# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

external_constructor_function_class1<public> := class:
    Property1<public>:int

MakeExternalConstructorFunctionClass1<public><constructor>(Arg:int) := external_constructor_function_class1:
    Property1 := Arg
