# Copyright Epic Games, Inc. All Rights Reserved.

using { /Verse.org/Native }
using { /Verse.org/SceneGraph }
using { /Verse.org/Simulation }

# Predicts probe for the var-type specs. Three <predicts> vars each reference a plain Verse object, pointed at three
# fresh objects when the probe begins simulating; six more are options, of an int, a logic, a float, an enum, such an
# object and an option of an int, unset until the server sets them when a spec asks. A <predicts> PrePhysics handler's
# client runs, when told to, point Target at Decoy's object, or set or unset the options, where the server does none of
# that. The server points Target at Other's object, and sets, unsets or changes the options, when a spec asks. A
# heartbeat var both sides change alike keeps payloads arriving for the probe, and a var the server alone changes gives
# the client states it did not predict.
@experimental
@hide_in_editor
predicts_var_types_probe<native><epic_internal> := class<final_super>(component):

    # The reference the specs follow. Once the probe simulates, the server changes it in SwapOnServer alone.
    var Target<predicts>:predicts_var_types_target = predicts_var_types_target{}

    # The object the server points Target at in SwapOnServer.
    var Other<predicts>:predicts_var_types_target = predicts_var_types_target{}

    # The object the client's runs point Target at while SwapOnClient is set, and put in OptionalTarget while
    # ClientSetsOptions is set. The server never does either.
    var Decoy<predicts>:predicts_var_types_target = predicts_var_types_target{}

    # The options the specs follow, one of each kind of value a var source caches, the last an option itself. Once the
    # probe simulates, the server changes them in SetOptionsOnServer, ClearOptionsOnServer, the Change...OnServer
    # functions and UnsetOptionalNestedInnerOnServer alone.
    var OptionalCount<predicts>:?int = false
    var OptionalArmed<predicts>:?logic = false
    var OptionalRatio<predicts>:?float = false
    var OptionalMode<predicts>:?predicts_var_types_mode = false
    var OptionalTarget<predicts>:?predicts_var_types_target = false
    var OptionalNested<predicts>:??int = false

    # Changed by every run while HeartbeatOn is set, the server's included, so a real payload keeps arriving for this object.
    var Heartbeat<predicts>:int = 0

    # Changed by the server alone, between runs: state the client cannot predict.
    var ServerNudges<predicts>:int = 0

    # What the handler does, set on the server by the specs; <predicts> so the client's copy follows.
    var SwapOnClient<predicts>:logic = false
    var ClientSetsOptions<predicts>:logic = false
    var ClientClearsOptions<predicts>:logic = false
    var HeartbeatOn<predicts>:logic = false

    var Cancelable<private>:?cancelable = false

    OnBeginSimulation<override>():void =
        (super:)OnBeginSimulation()
        set Cancelable = option{ TickEvents.PrePhysics.Subscribe(OnTickPredicts) }
        set Target = predicts_var_types_target{}
        set Other = predicts_var_types_target{}
        set Decoy = predicts_var_types_target{}

    OnEndSimulation<override>():void =
        (super:)OnEndSimulation()
        option{ Cancelable?.Cancel() }
        set Cancelable = false

    # The specs call these on the server.
    SetSwapOnClient<native_callable>(Value:logic):void =
        set SwapOnClient = Value

    SetClientSetsOptions<native_callable>(Value:logic):void =
        set ClientSetsOptions = Value

    SetClientClearsOptions<native_callable>(Value:logic):void =
        set ClientClearsOptions = Value

    SetHeartbeatOn<native_callable>(Value:logic):void =
        set HeartbeatOn = Value

    NudgeServer<native_callable>():void =
        set ServerNudges += 1

    SwapOnServer<native_callable>():void =
        set Target = Other

    SetOptionsOnServer<native_callable>():void =
        set OptionalCount = option{7}
        set OptionalArmed = option{false}
        set OptionalRatio = option{1.5}
        set OptionalMode = option{predicts_var_types_mode.Idle}
        set OptionalTarget = option{predicts_var_types_target{}}
        set OptionalNested = option{option{7}}

    # Each changes one option SetOptionsOnServer set to another value, so a spec has the server change one var at a time.
    ChangeOptionalCountOnServer<native_callable>():void =
        set OptionalCount = option{8}

    ChangeOptionalArmedOnServer<native_callable>():void =
        set OptionalArmed = option{true}

    ChangeOptionalRatioOnServer<native_callable>():void =
        set OptionalRatio = option{2.5}

    ChangeOptionalModeOnServer<native_callable>():void =
        set OptionalMode = option{predicts_var_types_mode.Active}

    ChangeOptionalTargetOnServer<native_callable>():void =
        set OptionalTarget = option{Other}

    ChangeOptionalNestedOnServer<native_callable>():void =
        set OptionalNested = option{option{8}}

    # Unsets the option inside OptionalNested and leaves the one around it set.
    UnsetOptionalNestedInnerOnServer<native_callable>():void =
        Inner:?int = false
        set OptionalNested = option{Inner}

    ClearOptionsOnServer<native_callable>():void =
        set OptionalCount = false
        set OptionalArmed = false
        set OptionalRatio = false
        set OptionalMode = false
        set OptionalTarget = false
        set OptionalNested = false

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
            if (ClientSetsOptions?):
                set OptionalCount = option{99}
                set OptionalArmed = option{true}
                set OptionalRatio = option{99.5}
                set OptionalMode = option{predicts_var_types_mode.Done}
                set OptionalTarget = option{Decoy}
                set OptionalNested = option{option{99}}
            if (ClientClearsOptions?):
                set OptionalCount = false
                set OptionalArmed = false
                set OptionalRatio = false
                set OptionalMode = false
                set OptionalTarget = false
                set OptionalNested = false

    # Whether this run is a client's speculative one: a test-only question, which a <predicts> function is otherwise not meant to ask.
    IsClientRun<private><native>()<predicts><transacts>:logic

# A plain Verse object the probe's <predicts> vars reference: no native class, no component, no entity.
predicts_var_types_target<epic_internal> := class:
    Marker<predicts>:int = 0

# What the probe's option of an enum holds.
predicts_var_types_mode<epic_internal> := enum:
    Idle
    Active
    Done
