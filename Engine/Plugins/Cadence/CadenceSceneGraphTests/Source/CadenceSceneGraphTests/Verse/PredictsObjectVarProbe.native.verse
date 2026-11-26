# Copyright Epic Games, Inc. All Rights Reserved.

using { /Verse.org/Native }
using { /Verse.org/SceneGraph }
using { /Verse.org/Simulation }

# Predicts probe for the object-var specs: three <predicts> vars that each reference a plain Verse object, pointed at
# three fresh objects when the probe begins simulating, and a <predicts> PrePhysics handler whose client runs, when told
# to, point Target at Decoy's object, where the server never points it. The server points Target at Other's object when
# a spec asks. A heartbeat var both sides change alike keeps payloads arriving for the probe, and a var the server alone
# changes gives the client states it did not predict. A fourth <predicts> var references an entity, as a handler keeps a
# reference to the entity it follows: every run asks whether that entity is in the scene, and the answer is counted on
# the side the run was made on.
@experimental
@hide_in_editor
predicts_object_var_probe<native><epic_internal> := class<final_super>(component):

    # The reference the specs follow. Once the probe simulates, the server changes it in SwapOnServer alone.
    var Target<predicts>:predicts_object_var_target = predicts_object_var_target{}

    # The object the server points Target at in SwapOnServer.
    var Other<predicts>:predicts_object_var_target = predicts_object_var_target{}

    # The object the client's runs point Target at while SwapOnClient is set. The server never points Target at it.
    var Decoy<predicts>:predicts_object_var_target = predicts_object_var_target{}

    # A reference to an entity, as a handler keeps one to the entity it follows. The server points it at an entity in
    # SetEntityTarget and never clears it.
    var EntityTarget<predicts>:?entity = false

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

    SetEntityTarget<native_callable>(Referenced:entity):void =
        set EntityTarget = option{Referenced}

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
        # What a handler asks before it reads an entity it kept a reference to. The probe asks the same of itself first,
        # which holds in every run, so the component's check is called from <predicts> code as well.
        if (Referenced := EntityTarget?):
            if (Self.IsInScene[], Referenced.IsInScene[]):
                NoteEntityInScene(Referenced)
            else:
                NoteEntityOutOfScene(Referenced)

    # Whether this run is a client's speculative one: a test-only question, which a <predicts> function is otherwise not meant to ask.
    IsClientRun<private><native>()<predicts><transacts>:logic

    # Count a run that asked whether the entity EntityTarget references is in the scene, by the answer, on the side it ran on.
    NoteEntityInScene<private><native>(Referenced:entity)<predicts><transacts>:void
    NoteEntityOutOfScene<private><native>(Referenced:entity)<predicts><transacts>:void

# A plain Verse object the probe's <predicts> vars reference: no native class, no component, no entity.
predicts_object_var_target<epic_internal> := class:
    Marker<predicts>:int = 0

# An entity whose name is stable for networking, as an entity placed in a level has: a client keeps its own instance,
# which stays a valid object once the server removed the entity from the scene.
@experimental
@hide_in_editor
predicts_object_var_stable_entity<native><epic_internal> := class<concrete><unique><transacts>(entity){}
