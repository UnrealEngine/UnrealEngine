# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

RuntimeErrorWithDefer := module:
    int_ref<native> := class:
        var Contents<native>:int = 0
    Immediate()<suspends>:void = {}
    Main<native_callable>(Arg:int_ref)<suspends>:void =
        defer:
            set Arg.Contents += 1
        sync:
            block:
                defer:
                    set Arg.Contents += 1
                CoroUtils.WaitTicks(1)
            block:
                defer:
                    set Arg.Contents += 1
                Immediate()
                RaiseRuntimeError()
