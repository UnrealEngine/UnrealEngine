# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

NativeSingleParamTuple := module:
    Get<public><native>(:tuple(int, int)):int
    Test<native_callable>(X:tuple(int, int)):int =
        Y := Get(X);
        Z := Get(X(0), X(1))
        Y + Z

native_single_param_tuple_object<native> := class:
    Test<native_callable>(X:tuple(int, int)):int =
        Y := NativeSingleParamTuple.Get(X);
        Z := NativeSingleParamTuple.Get(X(0), X(1))
        Y + Z
