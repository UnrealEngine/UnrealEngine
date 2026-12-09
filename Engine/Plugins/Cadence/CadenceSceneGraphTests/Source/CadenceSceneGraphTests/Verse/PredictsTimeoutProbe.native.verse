# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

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

    # Changed by the server alone when a spec asks: one real payload for this object.
    var ServerOnly<predicts>:int = 0

    # Appended to by the server alone when a spec asks: an array, which no cache records, so its payloads carry nothing the timeout knows.
    var ServerLog<predicts>:[]int = array{}

    # What the handler does, set on the server by the specs; <predicts> so the client's copy follows.
    var BumpOnClient<predicts>:logic = false
    var MoveOnClient<predicts>:logic = false
    var HeartbeatOn<predicts>:logic = false

    # Where along Forward every client run puts the entity while not 0.0: a pose the client derives again every frame, as a follower does from a target the client sees elsewhere than the server.
    var HoldForwardOnClient<predicts>:float = 0.0

    # Runs left in which a client run moves the entity as MoveOnClient does. Every run counts it down, the server's included, so the count stays confirmed and the move ends on its own, in the same frames whenever a resim runs them again.
    var MoveRunsLeft<predicts>:int = 0

    # Every run moves the entity up, the server's included: a move the server confirms, beside whatever the client alone changes.
    var MoveOnBoth<predicts>:logic = false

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

    # The client holds the entity Offset centimetres ahead of where it stands now, which the server's copy keeps.
    SetHoldOffsetOnClient<native_callable>(Offset:float):void =
        set HoldForwardOnClient = Entity.GetGlobalTransform().Translation.Forward + Offset

    # The client moves the entity in each of the next Runs runs of the handler, then stops on its own.
    SetMoveRunsOnClient<native_callable>(Runs:int):void =
        set MoveRunsLeft = Runs

    SetMoveOnBoth<native_callable>(Value:logic):void =
        set MoveOnBoth = Value

    # The client's runs stop putting the entity anywhere: it stays where the last one left it.
    ReleaseHoldOnClient<native_callable>():void =
        set HoldForwardOnClient = 0.0

    SetBurnMicroseconds<native_callable>(Value:int):void =
        set BurnMicroseconds = Value

    SetLookupOn<native_callable>(Value:logic):void =
        set LookupOn = Value

    # The specs call this on the server: one real move, so the client holds a stamped server transform to judge a later silence against.
    NudgeServer<native_callable>():void =
        Current := Entity.GetGlobalTransform()
        Entity.SetGlobalTransform(transform{Translation := Current.Translation + vector3{Left := 1.0}, Rotation := Current.Rotation, Scale := Current.Scale})

    # The specs call this on the server: one real var change, so the client holds a server state of this object to judge a later silence against.
    BumpServerOnly<native_callable>():void =
        set ServerOnly += 1

    # The specs call this on the server: one payload for this object that holds no var a cache records.
    AppendServerLog<native_callable>():void =
        set ServerLog += array{1}

    # The specs read the vars on either side.
    ReadClientOnly<native_callable>():int =
        ClientOnly

    ReadHeartbeat<native_callable>():int =
        Heartbeat

    ReadServerOnly<native_callable>():int =
        ServerOnly

    ReadMoveRunsLeft<native_callable>():int =
        MoveRunsLeft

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
        else:
            # Asked of a probe with no heartbeat alone: the heartbeat entities are the load of the perf specs, and run nothing more for these two.
            if (MoveOnBoth?):
                Lifted := Entity.GetGlobalTransform()
                Entity.SetGlobalTransform(transform{Translation := Lifted.Translation + vector3{Up := 1.0}, Rotation := Lifted.Rotation, Scale := Lifted.Scale})
            if (IsClientRun()?, ClientBumpsUnasked()?):
                set ClientOnly += 1
        if (LookupOn?):
            var Lookup:int = 1
            if (IsClientRun()?, not ClientSeesTarget()?):
                set Lookup = 0
            if (Lookup <> LookupOnChange):
                set LookupOnChange = Lookup
        if (MoveRunsLeft > 0):
            set MoveRunsLeft -= 1
            if (IsClientRun()?):
                Pushed := Entity.GetGlobalTransform()
                Entity.SetGlobalTransform(transform{Translation := Pushed.Translation + vector3{Forward := 10.0}, Rotation := Pushed.Rotation, Scale := Pushed.Scale})
        if (IsClientRun()?):
            if (BumpOnClient?):
                set ClientOnly += 1
            if (MoveOnClient?):
                Current := Entity.GetGlobalTransform()
                Entity.SetGlobalTransform(transform{Translation := Current.Translation + vector3{Forward := 10.0}, Rotation := Current.Rotation, Scale := Current.Scale})
            if (HoldForwardOnClient <> 0.0):
                Held := Entity.GetGlobalTransform()
                Entity.SetGlobalTransform(transform{Translation := vector3{Forward := HoldForwardOnClient, Left := Held.Translation.Left, Up := Held.Translation.Up}, Rotation := Held.Rotation, Scale := Held.Scale})

    # Whether this run is a client's speculative one: a test-only question, which a <predicts> function is otherwise not meant to ask.
    IsClientRun<private><native>()<predicts><transacts>:logic

    # Busy-waits for Microseconds on the calling thread: a handler cost the budget spec can set exactly.
    Burn<private><native>(Microseconds:int)<predicts><transacts>:void

    # Whether this client run changes ClientOnly with no payload asking for it: a test-only switch a spec sets for one client probe.
    ClientBumpsUnasked<private><native>()<predicts><transacts>:logic

    # Whether a client run sees the lookup's target: a test-only switch the var-seed spec flips, standing in for a component that replicates late.
    ClientSeesTarget<private><native>()<predicts><transacts>:logic
