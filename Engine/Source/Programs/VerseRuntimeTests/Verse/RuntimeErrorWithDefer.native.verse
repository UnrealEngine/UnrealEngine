# Copyright Epic Games, Inc. All Rights Reserved.

RuntimeErrorWithDefer := module:
    int_ref<native> := class:
        var Contents<native>:int = 0
    Immediate()<suspends>:void = {}
    verse_vm_todo{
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
    } #verse_vm_todo
