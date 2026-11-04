# Copyright Epic Games, Inc. All Rights Reserved.

using { /Verse.org/Native }
using { /Verse.org/SceneGraph }
using { /Verse.org/Simulation }
using { /Verse.org/SpatialMath }

# Predicts probe for the assumed-correction specs: a <predicts> PrePhysics handler whose client runs, when told to, change a
# <predicts> var or move the entity as the server never does, and a heartbeat var the server keeps changing so its payloads
# keep arriving and date the silence of the others.
@experimental
@hide_in_editor
predicts_assumed_probe<native><epic_internal> := class<final_super>(component):

    # Changed by the client's runs alone while BumpOnClient is set: a prediction the server never confirms.
    var ClientOnly<predicts>:int = 0

    # Changed by every run while HeartbeatOn is set, the server's included, so a real payload keeps arriving for this object.
    var Heartbeat<predicts>:int = 0

    # What the handler does, set on the server by the specs; <predicts> so the client's copy follows.
    var BumpOnClient<predicts>:logic = false
    var MoveOnClient<predicts>:logic = false
    var HeartbeatOn<predicts>:logic = false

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

    # The specs call this on the server: one real move, so the client holds a stamped server transform to judge a later silence against.
    NudgeServer<native_callable>():void =
        Current := Entity.GetGlobalTransform()
        Entity.SetGlobalTransform(transform{Translation := Current.Translation + vector3{Left := 1.0}, Rotation := Current.Rotation, Scale := Current.Scale})

    # The specs read the vars on either side.
    ReadClientOnly<native_callable>():int =
        ClientOnly

    ReadHeartbeat<native_callable>():int =
        Heartbeat

    OnTickPredicts(DeltaTime:float)<predicts>:void =
        # The heartbeat moves the entity too, on both sides alike: a transform that keeps arriving dates the silence of the others' transforms, as the var does for their vars.
        if (HeartbeatOn?):
            set Heartbeat += 1
            Current := Entity.GetGlobalTransform()
            Entity.SetGlobalTransform(transform{Translation := Current.Translation + vector3{Up := 1.0}, Rotation := Current.Rotation, Scale := Current.Scale})
        if (IsClientRun()?):
            if (BumpOnClient?):
                set ClientOnly += 1
            if (MoveOnClient?):
                Current := Entity.GetGlobalTransform()
                Entity.SetGlobalTransform(transform{Translation := Current.Translation + vector3{Forward := 10.0}, Rotation := Current.Rotation, Scale := Current.Scale})

    # Whether this run is a client's speculative one: a test-only question, which a <predicts> function is otherwise not meant to ask.
    IsClientRun<private><native>()<predicts><transacts>:logic
