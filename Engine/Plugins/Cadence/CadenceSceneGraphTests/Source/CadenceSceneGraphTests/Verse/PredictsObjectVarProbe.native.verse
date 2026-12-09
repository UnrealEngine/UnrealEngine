# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }
using { /Verse.org/SceneGraph }
using { /Verse.org/Simulation }

# Predicts probe for the object-var specs: three <predicts> vars that each reference a plain Verse object, pointed at
# three fresh objects when the probe begins simulating, and a <predicts> PrePhysics handler whose client runs, when told
# to, point Target at Decoy's object, where the server never points it. The server points Target at Other's object when
# a spec asks. A heartbeat var both sides change alike keeps payloads arriving for the probe, and a var the server alone
# changes gives the client states it did not predict. A fourth <predicts> var references an entity, as a handler keeps a
# reference to the entity it follows: every run asks whether that entity is in the scene, and the answer is counted on
# the side the run was made on. Every run asks the same about the entity the probe is on. A fifth <predicts> var
# references an object the probe owns, which a test creates under the probe in native code. The handler is subscribed
# when the probe begins simulating and cancelled when its simulation ends; a test can hold the first subscription and
# make it itself, and can have the probe keep its subscription. A test can also have the probe keep the objects its
# vars reference when it begins simulating again, and point Target at an object that carries a value it reads back.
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

    # A reference to an object the probe owns, which the entity's replication carries as a subobject of the probe. A
    # test points it at one in SetSubObject and never clears it.
    var SubObject<predicts>:?predicts_object_var_subobject = false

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
        if (SubscribesOnBegin()?):
            SubscribeTick()
        if (ResetsTargetsOnBegin()?):
            set Target = predicts_object_var_target{}
            set Other = predicts_object_var_target{}
            set Decoy = predicts_object_var_target{}

    OnEndSimulation<override>():void =
        (super:)OnEndSimulation()
        if (CancelsOnEnd()?):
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

    # Points Target at a new object that carries Value, which ReadTargetMarker reads back on either side.
    PointTargetAtMarked<native_callable>(Value:int):void =
        set Target = predicts_object_var_target{Marker := Value}

    SetSubObject<native_callable>(Owned:predicts_object_var_subobject):void =
        set SubObject = option{Owned}

    # Subscribes the handler: what OnBeginSimulation does, and what a test does for the first subscription it held.
    SubscribeTick<native_callable>():void =
        set Cancelable = option{ TickEvents.PrePhysics.Subscribe(OnTickPredicts) }

    # The specs read the vars on either side.
    ReadHeartbeat<native_callable>():int =
        Heartbeat

    ReadServerNudges<native_callable>():int =
        ServerNudges

    ReadTargetMarker<native_callable>():int =
        Target.Marker

    # The marker of the object SubObject references, and -1 while it references none.
    ReadSubObjectMarker<native_callable>():int =
        if (Owned := SubObject?) then Owned.Marker else -1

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
        # What a handler asks about the entity its component is on, before it touches that entity.
        if (Entity.IsInScene[]):
            NoteOwnEntityInScene()
        else:
            NoteOwnEntityOutOfScene()

    # Whether this run is a client's speculative one: a test-only question, which a <predicts> function is otherwise not meant to ask.
    IsClientRun<private><native>()<predicts><transacts>:logic

    # Count a run that asked whether the entity EntityTarget references is in the scene, by the answer, on the side it ran on.
    NoteEntityInScene<private><native>(Referenced:entity)<predicts><transacts>:void
    NoteEntityOutOfScene<private><native>(Referenced:entity)<predicts><transacts>:void

    # Count a run that asked whether the entity this probe is on is in the scene, by the answer, on the instance it ran on.
    NoteOwnEntityInScene<private><native>()<predicts><transacts>:void
    NoteOwnEntityOutOfScene<private><native>()<predicts><transacts>:void

    # Whether OnBeginSimulation subscribes the handler, and whether OnEndSimulation cancels it: both, unless a test set the probe otherwise.
    SubscribesOnBegin<private><native>()<transacts>:logic
    CancelsOnEnd<private><native>()<transacts>:logic

    # Whether OnBeginSimulation points Target, Other and Decoy at fresh objects: it does, unless a test has the probe keep the objects it holds.
    ResetsTargetsOnBegin<private><native>()<transacts>:logic

# A plain Verse object the probe's <predicts> vars reference: no native class, no component, no entity.
predicts_object_var_target<epic_internal> := class:
    Marker<predicts>:int = 0

# An object a probe owns: native code creates it with the probe as its outer and registers it with the entity's
# replication as a subobject of the probe. It is neither an entity nor a component, so no handler tells a client which
# object it is, and a client's <predicts> code reads the object Predicts builds for it.
@predicts_compatible
@experimental
@hide_in_editor
predicts_object_var_subobject<native><epic_internal> := class:
    var Marker<predicts>:int = 0

    SetMarker<native_callable>(Value:int):void =
        set Marker = Value

# An entity whose name is stable for networking, as an entity placed in a level has: a client keeps its own instance,
# which stays a valid object once the server removed the entity from the scene.
@experimental
@hide_in_editor
predicts_object_var_stable_entity<native><epic_internal> := class<concrete><unique><transacts>(entity){}
