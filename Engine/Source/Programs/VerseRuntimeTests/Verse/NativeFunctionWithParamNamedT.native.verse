# Copyright Epic Games, Inc. All Rights Reserved.

NativeFunctionWithParamNamedT := module:
    F<native>(T:int):int
    Test<native_callable>(T:int):int = F(T)
