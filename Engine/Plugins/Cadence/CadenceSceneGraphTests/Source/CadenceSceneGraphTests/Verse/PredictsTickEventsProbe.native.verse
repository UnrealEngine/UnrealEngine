# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }
using { /Verse.org/SceneGraph }
using { /Verse.org/Simulation }

# Predicts probe for the TickEvents automation specs.
# When it begins simulating it subscribes three handlers to TickEvents.PrePhysics: a <predicts> one the specs can cancel,
# a <dictates> one that nudges a <predicts> var every tenth frame, and a <predicts> heartbeat that keeps writing a <predicts> var,
# so a client under Cadence keeps receiving authoritative states to resimulate from.
# A <predicts> handler on TickEvents.PostPhysics must run after the PrePhysics ones on a replayed frame, as the engine does.
# The native recorders log every run with its side, whether its frame was a resimulation and that world's simulation frame.
# It also creates a plain Verse object, owned_tick_subscriber,
# that subscribes its own <predicts> handler and counts in a <predicts> var.
@experimental
@hide_in_editor
predicts_tick_events_probe<native><epic_internal> := class<final_super>(component):

    var TickCount<predicts>:int = 0
    var Heartbeat<predicts>:int = 0

    # Bumped by the server-only dictates handler every tenth run: state the client cannot predict, as gameplay changes it under the client,
    # so a client under Fixed Tick, which corrects only a misprediction, keeps getting replays; Variable Tick replays every received state anyway.
    var ServerNudges<predicts>:int = 0
    var DictatesRuns<private>:int = 0

    var PredictsCancelable<private>:?cancelable = false
    var SecondPredictsCancelable<private>:?cancelable = false
    var HeartbeatCancelable<private>:?cancelable = false
    var DictatesCancelable<private>:?cancelable = false
    var PostCancelable<private>:?cancelable = false
    var Owned<predicts>:?owned_tick_subscriber = false

    OnBeginSimulation<override>():void =
        (super:)OnBeginSimulation()
        set PredictsCancelable = option{ TickEvents.PrePhysics.Subscribe(OnTickPredicts) }
        set HeartbeatCancelable = option{ TickEvents.PrePhysics.Subscribe(OnTickHeartbeat) }
        set DictatesCancelable = option{ TickEvents.PrePhysics.Subscribe(OnTickDictates) }
        set PostCancelable = option{ TickEvents.PostPhysics.Subscribe(OnTickPost) }
        Sub := owned_tick_subscriber{}
        Sub.Start(TickEvents)
        set Owned = option{Sub}

    OnEndSimulation<override>():void =
        (super:)OnEndSimulation()
        CancelAll()

    # The specs call this on the server to stop the cancellable <predicts> handler at a frame of their choosing.
    CancelPredicts<native_callable>():void =
        option{ PredictsCancelable?.Cancel() }
        set PredictsCancelable = false

    # The specs call this on the server to subscribe the <predicts> tick handler a second time:
    # two registrations of one function.
    SubscribeSecondPredicts<native_callable>():void =
        set SecondPredictsCancelable = option{ TickEvents.PrePhysics.Subscribe(OnTickPredicts) }

    # The specs call this on the server to cancel the second registration alone.
    CancelSecondPredicts<native_callable>():void =
        option{ SecondPredictsCancelable?.Cancel() }
        set SecondPredictsCancelable = false

    # Stops every handler of this probe, so its entity has no <predicts> subscription left.
    CancelAll<native_callable>():void =
        CancelPredicts()
        CancelSecondPredicts()
        option{ HeartbeatCancelable?.Cancel() }
        set HeartbeatCancelable = false
        option{ DictatesCancelable?.Cancel() }
        set DictatesCancelable = false
        option{ PostCancelable?.Cancel() }
        set PostCancelable = false
        if (Sub := Owned?):
            Sub.Stop()

    # The specs read the owned object's predicted count on either side, 0 before the object exists there.
    OwnedTicks<native_callable>():int =
        if (Sub := Owned?) then Sub.Ticks else 0

    OnTickPredicts(DeltaTime:float)<predicts>:void =
        set TickCount += 1
        RecordPredictsRun()

    OnTickHeartbeat(DeltaTime:float)<predicts>:void =
        set Heartbeat += 1
        RecordHeartbeatRun()

    OnTickDictates(DeltaTime:float):void =
        set DictatesRuns += 1
        if (Mod[DictatesRuns, 10] = 0):
            set ServerNudges += 1
        RecordDictatesRun()

    OnTickPost(DeltaTime:float)<predicts>:void =
        RecordPostRun()

    # Implemented in C++.
    RecordPredictsRun<private><native>()<predicts><transacts>:void
    RecordHeartbeatRun<private><native>()<predicts><transacts>:void
    RecordDictatesRun<private><native>()<transacts>:void
    RecordPostRun<private><native>()<predicts><transacts>:void

# A plain Verse object the probe creates: no native class, no component, no entity.
# It subscribes its own <predicts> handler to the PrePhysics it is handed and counts the runs in a <predicts> var.
owned_tick_subscriber<epic_internal> := class:
    var Ticks<predicts>:int = 0
    var Cancelable<private>:?cancelable = false

    Start(Events:tick_events):void =
        set Cancelable = option{ Events.PrePhysics.Subscribe(OnTick) }

    Stop():void =
        option{ Cancelable?.Cancel() }
        set Cancelable = false

    OnTick(DeltaTime:float)<predicts>:void =
        set Ticks += 1
