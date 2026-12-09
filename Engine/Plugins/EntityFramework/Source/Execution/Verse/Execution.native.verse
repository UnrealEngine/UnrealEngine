# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }
using { /Verse.org/Concurrency }

execution_subscription<epic_internal><native> := class(cancelable):
    Cancel<native><override>()<transacts>:void
    RunAfter<epic_internal><native>(:execution_subscription):void
    RunBefore<epic_internal><native>(:execution_subscription):void

@doc("Users to subscribe to, or await on, a DeltaTime based callback from one of the phases in a component's `TickEvents` object.")
@predicts_compatible
execution_listenable<public><native> := class<epic_internal>(listenable(float)):

    @doc("Suspends the current task until resumed by a matching call to `signalable.Signal`. Returns the event `payload`.")
    Await<native><override>()<suspends>:float

    @doc("Subscribe a callback function to this TickEvent phase. The input parameter to your function (DeltaTime) is the time that has {
         }passed between the last update and the current update.")
    Subscribe<native><override>(Callback(:float):void)<transacts>:cancelable

    InternalEvent<private><native>:subscribable_event_intrnl(float) = subscribable_event_intrnl(float){}

@doc("Used to subscribe a callback or await an event based callback.")
execution_event<epic_internal><native> := class<epic_internal>(listenable()):

    @doc("Suspends the current task until resumed by a matching call to `signalable.Signal`.")
    Await<native><override>()<suspends>:tuple()

    @doc("Subscribe a callback function to this event.")
    Subscribe<native><override>(Callback():void)<transacts>:cancelable

    InternalEvent<private><native>:subscribable_event_intrnl() = subscribable_event_intrnl(){}
