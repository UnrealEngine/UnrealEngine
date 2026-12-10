# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

NativeFunctionWithParamNamedT := module:
    F<native>(T:int):int
    Test<native_callable>(T:int):int = F(T)
