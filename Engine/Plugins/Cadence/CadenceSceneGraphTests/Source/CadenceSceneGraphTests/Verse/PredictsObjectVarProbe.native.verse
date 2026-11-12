# Copyright Epic Games, Inc. All Rights Reserved.

using { /Verse.org/Native }
using { /Verse.org/SceneGraph }
using { /Verse.org/Simulation }

# Predicts probe for the object-var specs: three <predicts> vars that each reference a plain Verse object, pointed at
# three fresh objects when the probe begins simulating, and a <predicts> PrePhysics handler whose client runs, when told
# to, point Target at Decoy's object, where the server never points it. The server points Target at Other's object when
# a spec asks. A heartbeat var both sides change alike keeps payloads arriving for the probe, and a var the server alone
# changes gives the client states it did not predict.
@experimental
@hide_in_editor
predicts_object_var_probe<native><epic_internal> := class<final_super>(component):

    # The reference the specs follow. Once the probe simulates, the server changes it in SwapOnServer alone.
    var Target<predicts>:predicts_object_var_target = predicts_object_var_target{}

    # The object the server points Target at in SwapOnServer.
    var Other<predicts>:predicts_object_var_target = predicts_object_var_target{}

    # The object the client's runs point Target at while SwapOnClient is set. The server never points Target at it.
    var Decoy<predicts>:predicts_object_var_target = predicts_object_var_target{}

    # Changed by every run while HeartbeatOn is set, the server's included, so a real payload keeps arriving for this object.
    var Heartbeat<predicts>:int = 0

    # Changed by the server alone, between runs: state the client cannot predict.
    var ServerNudges<predicts>:int = 0

    # What the handler does, set on the server by the specs; <predicts> so the client's copy follows.
    var SwapOnClient<predicts>:logic = false
    var HeartbeatOn<predicts>:logic = false

    var Cancelable<private>:?cancelable = false

    OnBeginSimulation<override>():void =
        (super:)OnBeginSimulation()
        set Cancelable = option{ TickEvents.PrePhysics.Subscribe(OnTickPredicts) }
        set Target = predicts_object_var_target{}
        set Other = predicts_object_var_target{}
        set Decoy = predicts_object_var_target{}

    OnEndSimulation<override>():void =
        (super:)OnEndSimulation()
        option{ Cancelable?.Cancel() }
        set Cancelable = false

    # The specs call these on the server.
    SetSwapOnClient<native_callable>(Value:logic):void =
        set SwapOnClient = Value

    SetHeartbeatOn<native_callable>(Value:logic):void =
        set HeartbeatOn = Value

    NudgeServer<native_callable>():void =
        set ServerNudges += 1

    SwapOnServer<native_callable>():void =
        set Target = Other

    # The specs read the vars on either side.
    ReadHeartbeat<native_callable>():int =
        Heartbeat

    ReadServerNudges<native_callable>():int =
        ServerNudges

    OnTickPredicts(DeltaTime:float)<predicts>:void =
        if (HeartbeatOn?):
            set Heartbeat += 1
        if (IsClientRun()?):
            if (SwapOnClient?):
                set Target = Decoy

    # Whether this run is a client's speculative one: a test-only question, which a <predicts> function is otherwise not meant to ask.
    IsClientRun<private><native>()<predicts><transacts>:logic

# A plain Verse object the probe's <predicts> vars reference: no native class, no component, no entity.
predicts_object_var_target<epic_internal> := class:
    Marker<predicts>:int = 0
