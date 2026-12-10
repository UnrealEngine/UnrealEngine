# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.
using { /Verse.org/Native }

@import_as("/*.UVClassWithAsyncMethodsWithDefer")
class_with_async_methods_with_defer<native> := class:

    NativeAsyncMethodWithDefer<native>(X:int)<suspends>:void
    NativeAsyncMethodWithCancelledDefer<native>(X:int)<suspends>:void
    
    var Value<native><private>:int = 0

    TestNativeAsyncMethodWithDefer<native_callable>(X:int):int=
        set Value = 0
        spawn{NativeAsyncMethodWithDefer(X)}
        Value

    TestNativeAsyncMethodWithCancelledDefer<native_callable>(X:int):int=
        set Value = 0
        spawn{NativeAsyncMethodWithCancelledDefer(X)}
        Value

class_with_async_methods_with_defer_vni<native> := class:

    NativeAsyncMethodWithDefer<native>(X:int)<suspends>:void
    NativeAsyncMethodWithCancelledDefer<native>(X:int)<suspends>:void
    
    var Value<native><private>:int = 0

    TestNativeAsyncMethodWithDefer<native_callable>(X:int):int=
        set Value = 0
        spawn{NativeAsyncMethodWithDefer(X)}
        Value

    TestNativeAsyncMethodWithCancelledDefer<native_callable>(X:int):int=
        set Value = 0
        spawn{NativeAsyncMethodWithCancelledDefer(X)}
        Value