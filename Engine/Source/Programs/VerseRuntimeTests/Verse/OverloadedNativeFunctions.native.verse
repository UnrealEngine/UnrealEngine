# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

NativeOverloadedFunction<native>(X:int):int
NativeOverloadedFunction<native>(X:float):float

TestNativeOverloadedFunctionInt<native_callable>(X:int):int=NativeOverloadedFunction(X)
TestNativeOverloadedFunctionFloat<native_callable>(X:float):float=NativeOverloadedFunction(X)

NativeCallableOverloadedFunction<native_callable>(X:int):int=X*11
NativeCallableOverloadedFunction<native_callable>(X:float):float=X*12.0

# These classes are just used to "return" a value from an async method.
int_pointer := class {var Value:int}
float_pointer := class {var Value:float}


class_with_overloaded_methods<native> := class:
    NativeOverloadedMethod<native>(X:int):int
    NativeOverloadedMethod<native>(X:float):float

    TestNativeOverloadedMethodInt<native_callable>(X:int):int=NativeOverloadedMethod(X)
    TestNativeOverloadedMethodFloat<native_callable>(X:float):float=NativeOverloadedMethod(X)

    NativeOverloadedAsyncMethod<native>(X:int)<suspends>:int
    NativeOverloadedAsyncMethod<native>(X:float)<suspends>:float

    OverloadedAsyncMethod(X:int, Result:int_pointer)<suspends>:void=
        set Result.Value = NativeOverloadedAsyncMethod(X)
    OverloadedAsyncMethod(X:float, Result:float_pointer)<suspends>:void=
        set Result.Value = NativeOverloadedAsyncMethod(X)

    TestNativeOverloadedAsyncMethodInt<native_callable>(X:int):int=
        Result := int_pointer{Value:=0}
        spawn{OverloadedAsyncMethod(X, Result)}
        Result.Value
    TestNativeOverloadedAsyncMethodFloat<native_callable>(X:float):float=
        Result := float_pointer{Value:=0.0}
        spawn{OverloadedAsyncMethod(X, Result)}
        Result.Value

    NativeCallableOverloadedMethod<native_callable>(X:int):int=X*13
    NativeCallableOverloadedMethod<native_callable>(X:float):float=X*14.0