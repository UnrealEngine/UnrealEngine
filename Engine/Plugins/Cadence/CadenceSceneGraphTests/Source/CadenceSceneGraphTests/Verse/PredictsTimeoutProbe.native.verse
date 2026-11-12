# Copyright Epic Games, Inc. All Rights Reserved.

using { /Verse.org/Native }
using { /Verse.org/SceneGraph }
using { /Verse.org/Simulation }
using { /Verse.org/SpatialMath }

# Predicts probe for the misprediction-timeout and predicts-budget specs: a <predicts> PrePhysics handler whose client runs, when told
# to, change a <predicts> var or move the entity as the server never does, a heartbeat var the server keeps changing so its payloads
# keep arriving and date the silence of the others, and a cost each client run burns, so a resim's charge on the budget is known.
@experimental
@hide_in_editor
predicts_timeout_probe<native><epic_internal> := class<final_super>(component):

    # Changed by the client's runs alone while BumpOnClient is set: a prediction the server never confirms.
    var ClientOnly<predicts>:int = 0

    # Changed by every run while HeartbeatOn is set, the server's included, so a real payload keeps arriving for this object.
    var Heartbeat<predicts>:int = 0

    # What the handler does, set on the server by the specs; <predicts> so the client's copy follows.
    var BumpOnClient<predicts>:logic = false
    var MoveOnClient<predicts>:logic = false
    var HeartbeatOn<predicts>:logic = false

    # Microseconds each client run of the handler burns, set on the server by the budget spec: the cost of a <predicts> handler a resim re-runs.
    var BurnMicroseconds<predicts>:int = 0

    # Written on change alone while LookupOn is set: 1 where the run sees the target, which the server always does and a client only once ClientSeesTarget says so (SOL-10480).
    var LookupOnChange<predicts>:int = -1
    var LookupOn<predicts>:logic = false

    var Cancelable<private>:?cancelable = false

    OnBeginSimulation<override>():void =
        (super:)OnBeginSimulation()
        set Cancelable = option{ TickEvents.PrePhysics.Subscribe(OnTickPredicts) }

    OnEndSimulation<override>():void =
        (super:)OnEndSimulation()
        option{ Cancelable?.Cancel() }
        set Cancelable = false

    # The specs call these on the server.
    SetBumpOnClient<native_callable>(Value:logic):void =
        set BumpOnClient = Value

    SetMoveOnClient<native_callable>(Value:logic):void =
        set MoveOnClient = Value

    SetHeartbeatOn<native_callable>(Value:logic):void =
        set HeartbeatOn = Value

    SetBurnMicroseconds<native_callable>(Value:int):void =
        set BurnMicroseconds = Value

    SetLookupOn<native_callable>(Value:logic):void =
        set LookupOn = Value

    # The specs call this on the server: one real move, so the client holds a stamped server transform to judge a later silence against.
    NudgeServer<native_callable>():void =
        Current := Entity.GetGlobalTransform()
        Entity.SetGlobalTransform(transform{Translation := Current.Translation + vector3{Left := 1.0}, Rotation := Current.Rotation, Scale := Current.Scale})

    # The specs read the vars on either side.
    ReadClientOnly<native_callable>():int =
        ClientOnly

    ReadHeartbeat<native_callable>():int =
        Heartbeat

    ReadLookupOnChange<native_callable>():int =
        LookupOnChange

    OnTickPredicts(DeltaTime:float)<predicts>:void =
        if (IsClientRun()?, BurnMicroseconds > 0):
            Burn(BurnMicroseconds)
        # The heartbeat moves the entity too, on both sides alike: a transform that keeps arriving dates the silence of the others' transforms, as the var does for their vars.
        if (HeartbeatOn?):
            set Heartbeat += 1
            Current := Entity.GetGlobalTransform()
            Entity.SetGlobalTransform(transform{Translation := Current.Translation + vector3{Up := 1.0}, Rotation := Current.Rotation, Scale := Current.Scale})
        if (LookupOn?):
            var Lookup:int = 1
            if (IsClientRun()?, not ClientSeesTarget()?):
                set Lookup = 0
            if (Lookup <> LookupOnChange):
                set LookupOnChange = Lookup
        if (IsClientRun()?):
            if (BumpOnClient?):
                set ClientOnly += 1
            if (MoveOnClient?):
                Current := Entity.GetGlobalTransform()
                Entity.SetGlobalTransform(transform{Translation := Current.Translation + vector3{Forward := 10.0}, Rotation := Current.Rotation, Scale := Current.Scale})

    # Whether this run is a client's speculative one: a test-only question, which a <predicts> function is otherwise not meant to ask.
    IsClientRun<private><native>()<predicts><transacts>:logic

    # Busy-waits for Microseconds on the calling thread: a handler cost the budget spec can set exactly.
    Burn<private><native>(Microseconds:int)<predicts><transacts>:void

    # Whether a client run sees the lookup's target: a test-only switch the var-seed spec flips, standing in for a component that replicates late.
    ClientSeesTarget<private><native>()<predicts><transacts>:logic
