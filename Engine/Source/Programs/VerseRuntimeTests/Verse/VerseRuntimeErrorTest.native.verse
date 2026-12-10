# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

RaiseRuntimeError<native>():void

runtime_error_test_class<native> := class:
    var TestInteger<native>:int = 10

    SetValue<native_callable>(Value:int):void=
        set TestInteger = Value

    TriggerRuntimeErrorFromVerse<native_callable>():int =
        X := 9223372036854775807 + 1 # overflows
        return X

    TriggerRuntimeError<native_callable>():void=
        RaiseRuntimeError()

    GetValue<native_callable>():int=
        return TestInteger

    SetValueToTwenty()<suspends>:void=
        set TestInteger =20

    SetValueAfterDelayAndSpawnDeferredSubtask(Value:int)<suspends>:void=
        defer:
            spawn { SetValueToTwenty() }
        CoroUtils.WaitTicks(20)
        set TestInteger =Value
        CoroUtils.WaitTicks(20)

    TestRuntimeErrorsWithCoroutines<native_callable>(Value:int, Ticks:int):void=
        spawn { SetValueAfterDelayAndSpawnDeferredSubtask(Value) }
        CoroUtils.Tick(Ticks)
        RaiseRuntimeError()

    TestWithCoroutinesNoError<native_callable>(Value:int, Ticks:int):void=
        spawn { SetValueAfterDelayAndSpawnDeferredSubtask(Value) }
        CoroUtils.Tick(Ticks)

    MixedStackRuntimeErrorTest_Native<native>() : int

    MixedStackRuntimeErrorTest_Verse<native_callable>() : int =
        return MixedStackRuntimeErrorTest_Native()
