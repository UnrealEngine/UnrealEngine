# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/SceneGraph }

test_phases<native> := class():
    var Gameplay<public>:?execution_listenable = false
    var PrePhysics<public>:?execution_listenable = false
    var PostPhysics<public>:?execution_listenable = false
    var Counter:int = 0


@predicts_compatible
test_phase_user<native> := class():
    var ExecuteCounter<public><native>:int = 0
    var ExecuteTime<public><native>:float = 0.0
    var EventCounter<public><native>:int = 0
    var EventTime<public><native>:float = 0.0

    var Connection:?execution_subscription = false
    var Connection2:execution_subscription = execution_subscription{}
    var Counter2<public><native>:int = 0

    Init<native_callable><public>(Phase:execution_listenable):void=
        if (Connected := Connection?):
            Connected.Cancel()

        set Connection = option { execution_subscription[Phase.Subscribe(OnExecute)] }

        spawn{ OnEvent(Phase) }

    Cancel<native_callable><public>():void=
        if (Connected := Connection?):
            Connected.Cancel()

    OrderAfter<native_callable><public>(After:test_phase_user):void=
        if:
            C := Connection?
            AfterC := After.Connection?
        then:
            C.RunAfter(AfterC)

    OrderBefore<native_callable><public>(Before:test_phase_user):void=
        if:
            C := Connection?
            BeforeC := Before.Connection?
        then:
            C.RunBefore(BeforeC)

    CountNextExecute<native>():void

    CountNextEvent<native>():void

    OnExecute(DT:float):void=
        CountNextExecute()
        set ExecuteTime = ExecuteTime + DT

    OnEvent(Phase:execution_listenable)<suspends>:void=
        loop:
            DT:float = Phase.Await();
            CountNextEvent();
            set EventTime = EventTime + DT

    # <predicts> subscriber: an execution node like any other, which the listenable also registers with Predicts.
    var PredictsExecuteCounter<public><native>:int = 0
    var PredictsConnection:?cancelable = false

    InitPredicts<native_callable><public>(Phase:execution_listenable):void=
        CancelPredicts()
        set PredictsConnection = option { Phase.Subscribe(OnExecutePredicts) }

    CancelPredicts<native_callable><public>():void=
        if (Connected := PredictsConnection?):
            Connected.Cancel()
        set PredictsConnection = false

    CountNextPredictsExecute<native>()<predicts><transacts>:void

    OnExecutePredicts(DT:float)<predicts>:void=
        CountNextPredictsExecute()
