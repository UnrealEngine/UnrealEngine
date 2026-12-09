# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }
using { /Verse.org/SceneGraph }
using { /Verse.org/Simulation }
using { /Verse.org/SpatialMath }

# Predicts probe for the var-type specs. Three <predicts> vars each reference a plain Verse object, pointed at three
# fresh objects when the probe begins simulating; six more are options, of an int, a logic, a float, an enum, such an
# object and an option of an int, unset until the server sets them when a spec asks; one more references the object
# that holds the struct vars: a struct, an option of it, an option of an option of it, a rotation, a transform, and
# two structs a var source does not cache. A <predicts> PrePhysics handler's client runs, when told to, point Target
# at Decoy's object, set or unset the options, or replace the structs and set or unset their options, where the server
# does none of that. The server points Target at Other's object, sets, unsets or changes the options, and sets or
# changes the structs, when a spec asks. While StepRecords is set, every run of the handler, the server's included,
# switches the structs between two values. A heartbeat var both sides change alike keeps payloads arriving for the
# probe, and a var the server alone changes gives the client states it did not predict.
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

    # The object that holds the structs the specs follow: a native class cannot hold a struct that is not native.
    # Once the probe simulates, the server changes the structs in SetRecordsOnServer and the functions after it, down
    # to TurnPlaceOnServer, alone, except while StepRecords is set.
    var Records<predicts>:predicts_var_types_records = predicts_var_types_records{}

    # Changed by every run while HeartbeatOn is set, the server's included, so a real payload keeps arriving for this object.
    var Heartbeat<predicts>:int = 0

    # Changed by the server alone, between runs: state the client cannot predict.
    var ServerNudges<predicts>:int = 0

    # What the handler does, set on the server by the specs; <predicts> so the client's copy follows.
    var SwapOnClient<predicts>:logic = false
    var ClientSetsOptions<predicts>:logic = false
    var ClientClearsOptions<predicts>:logic = false
    var HeartbeatOn<predicts>:logic = false

    # While set, every run, the server's included, puts Records' StepRecordA and StepRecordB in the structs in turn: a
    # change both sides make alike, so each state the server sends lands on a prediction that made the same change.
    var StepRecords<predicts>:logic = false

    var Cancelable<private>:?cancelable = false

    OnBeginSimulation<override>():void =
        (super:)OnBeginSimulation()
        set Cancelable = option{ TickEvents.PrePhysics.Subscribe(OnTickPredicts) }
        set Target = predicts_var_types_target{}
        set Other = predicts_var_types_target{}
        set Decoy = predicts_var_types_target{}
        set Records = predicts_var_types_records{}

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

    SetClientChangesRecords<native_callable>(Value:logic):void =
        set Records.ClientChanges = Value

    SetClientUnsetsRecords<native_callable>(Value:logic):void =
        set Records.ClientUnsets = Value

    SetHeartbeatOn<native_callable>(Value:logic):void =
        set HeartbeatOn = Value

    SetStepRecords<native_callable>(Value:logic):void =
        set StepRecords = Value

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

    SetRecordsOnServer<native_callable>():void =
        RecordTarget := predicts_var_types_target{}
        set Records.Record = predicts_var_types_record:
            Count := 7
            Ratio := 1.5
            Armed := true
            Mode := predicts_var_types_mode.Active
            Target := option{RecordTarget}
            Inner := predicts_var_types_inner{Level := 7, Core := predicts_var_types_core{Depth := 7}}
            OptionalInner := option{predicts_var_types_inner{Level := 7}}
            Nested := option{option{7}}
        set Records.OptionalRecord = option{Records.Record}
        set Records.DoubleRecord = option{option{Records.Record}}

    # Each changes one part of Record alone, and leaves OptionalRecord and DoubleRecord as they are, so a spec has the
    # server change one part at a time.
    ChangeRecordCountOnServer<native_callable>():void =
        set Records.Record.Count = 8

    # The member of the struct inside the struct inside Record.
    ChangeRecordDepthOnServer<native_callable>():void =
        set Records.Record.Inner.Core.Depth = 8

    ChangeRecordOptionalInnerOnServer<native_callable>():void =
        set Records.Record.OptionalInner = option{predicts_var_types_inner{Level := 8}}

    # Unsets the option inside Record's Nested and leaves the one around it set.
    UnsetRecordNestedInnerOnServer<native_callable>():void =
        NoInt:?int = false
        set Records.Record.Nested = option{NoInt}

    # Unsets the option inside DoubleRecord and leaves the one around it set.
    UnsetDoubleRecordInnerOnServer<native_callable>():void =
        NoRecord:?predicts_var_types_record = false
        set Records.DoubleRecord = option{NoRecord}

    SetLabelsOnServer<native_callable>():void =
        NewLabel := predicts_var_types_label{Text := "seven", Count := 7}
        set Records.Label = NewLabel
        set Records.Tagged = predicts_var_types_tagged{Label := NewLabel, Count := 7}

    SetSpatialOnServer<native_callable>():void =
        set Records.Turn = MakeRotationFromYawPitchRollDegrees(90.0, 0.0, 0.0)
        set Records.Place = transform:
            Translation := vector3{Forward := 1.0, Left := 2.0, Up := 3.0}
            Rotation := Records.Turn
            Scale := vector3{Forward := 2.0, Left := 2.0, Up := 2.0}

    # Changes the rotation inside Place alone.
    TurnPlaceOnServer<native_callable>():void =
        set Records.Place = transform:
            Translation := Records.Place.Translation
            Rotation := MakeRotationFromYawPitchRollDegrees(0.0, 90.0, 0.0)
            Scale := Records.Place.Scale

    # The specs read the vars on either side.
    ReadHeartbeat<native_callable>():int =
        Heartbeat

    ReadServerNudges<native_callable>():int =
        ServerNudges

    OnTickPredicts(DeltaTime:float)<predicts>:void =
        if (HeartbeatOn?):
            set Heartbeat += 1
        if (StepRecords?):
            Stepped := if (Records.Record.Count = Records.StepRecordA.Count) then Records.StepRecordB else Records.StepRecordA
            set Records.Record = Stepped
            set Records.OptionalRecord = option{Stepped}
            set Records.DoubleRecord = option{option{Stepped}}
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
            if (Records.ClientChanges?):
                set Records.Record = Records.ClientRecord
                set Records.OptionalRecord = option{Records.ClientRecord}
                set Records.DoubleRecord = option{option{Records.ClientRecord}}
                set Records.Turn = Records.ClientTurn
                set Records.Place = Records.ClientPlace
            if (Records.ClientUnsets?):
                set Records.OptionalRecord = false
                set Records.DoubleRecord = false

    # Whether this run is a client's speculative one: a test-only question, which a <predicts> function is otherwise not meant to ask.
    IsClientRun<private><native>()<predicts><transacts>:logic

# A plain Verse object the probe's <predicts> vars reference: no native class, no component, no entity.
predicts_var_types_target<epic_internal> := class:
    Marker<predicts>:int = 0

# A plain Verse object that holds the struct vars the specs follow, and what the probe's handler does to them:
# ClientChanges and ClientUnsets are set on the server by the specs, and are here so the payload that carries them is
# this object's.
predicts_var_types_records<epic_internal> := class:
    var Record<predicts>:predicts_var_types_record = predicts_var_types_record{}
    var OptionalRecord<predicts>:?predicts_var_types_record = false
    var DoubleRecord<predicts>:??predicts_var_types_record = false

    # Structs a var source does not cache: one for its string member, one for the struct inside it that has one.
    var Label<predicts>:predicts_var_types_label = predicts_var_types_label{}
    var Tagged<predicts>:predicts_var_types_tagged = predicts_var_types_tagged{}

    # A rotation, which Predicts replicates as one native value and not by <predicts> members, and a transform, which
    # holds one.
    var Turn<predicts>:rotation = IdentityRotation()
    var Place<predicts>:transform = transform{}

    # While set, the handler's client runs put ClientRecord in Record, in OptionalRecord and in DoubleRecord, and
    # ClientTurn and ClientPlace in Turn and Place.
    var ClientChanges<predicts>:logic = false

    # While set, the handler's client runs unset OptionalRecord and DoubleRecord.
    var ClientUnsets<predicts>:logic = false

    # What the handler's client runs put in the structs: every member differs from what SetRecordsOnServer sets. The
    # handler replaces a struct whole, since <predicts> code cannot set one member of a struct.
    ClientRecord<predicts>:predicts_var_types_record = predicts_var_types_record:
        Count := 99
        Ratio := 99.5
        Mode := predicts_var_types_mode.Done
        Inner := predicts_var_types_inner{Level := 99, Core := predicts_var_types_core{Depth := 99}}
        OptionalInner := option{predicts_var_types_inner{Level := 99}}
        Nested := option{option{99}}

    # What every run of the handler puts in the structs in turn while the probe's StepRecords is set. The handler takes
    # them from here, since <predicts> code cannot construct a struct.
    StepRecordA<predicts>:predicts_var_types_record = predicts_var_types_record:
        Count := 21
        Ratio := 21.5
        Armed := true
        Mode := predicts_var_types_mode.Active
        Inner := predicts_var_types_inner{Level := 21, Core := predicts_var_types_core{Depth := 21}}
        OptionalInner := option{predicts_var_types_inner{Level := 21}}
        Nested := option{option{21}}
    StepRecordB<predicts>:predicts_var_types_record = predicts_var_types_record:
        Count := 22
        Ratio := 22.5
        Armed := true
        Mode := predicts_var_types_mode.Active
        Inner := predicts_var_types_inner{Level := 22, Core := predicts_var_types_core{Depth := 22}}
        OptionalInner := option{predicts_var_types_inner{Level := 22}}
        Nested := option{option{22}}

    # What the handler's client runs put in Turn and Place: neither is a value the server sets.
    ClientTurn<predicts>:rotation = MakeRotationFromYawPitchRollDegrees(45.0, 0.0, 0.0)
    ClientPlace<predicts>:transform = transform:
        Translation := vector3{Forward := 99.0}
        Rotation := MakeRotationFromYawPitchRollDegrees(45.0, 0.0, 0.0)
        Scale := vector3{Forward := 1.0, Left := 1.0, Up := 1.0}

# What the struct vars hold: a member of each kind a var source caches, a struct of its own, an option of that
# struct, an option of an option, and Note, which is not <predicts>, so nothing replicates or caches it. <computes>
# lets the server set one member.
predicts_var_types_record<epic_internal> := struct<computes>:
    Count<predicts>:int = 0
    Ratio<predicts>:float = 0.0
    Note:int = 0
    Armed<predicts>:logic = false
    Mode<predicts>:predicts_var_types_mode = predicts_var_types_mode.Idle
    Target<predicts>:?predicts_var_types_target = false
    Inner<predicts>:predicts_var_types_inner = predicts_var_types_inner{}
    OptionalInner<predicts>:?predicts_var_types_inner = false
    Nested<predicts>:??int = false

# The struct inside the probe's struct, with a struct of its own.
predicts_var_types_inner<epic_internal> := struct<computes>:
    Level<predicts>:int = 0
    Core<predicts>:predicts_var_types_core = predicts_var_types_core{}

# The struct inside the struct inside the probe's struct.
predicts_var_types_core<epic_internal> := struct<computes>:
    Depth<predicts>:int = 0

# What the Label var holds: a capture cannot hold a string, so a var source caches no member of it.
predicts_var_types_label<epic_internal> := struct:
    Text<predicts>:string = ""
    Count<predicts>:int = 0

# What the Tagged var holds: the struct inside it cannot be cached, so a var source caches no member of this one either.
predicts_var_types_tagged<epic_internal> := struct:
    Label<predicts>:predicts_var_types_label = predicts_var_types_label{}
    Count<predicts>:int = 0

# What the probe's option of an enum holds.
predicts_var_types_mode<epic_internal> := enum:
    Idle
    Active
    Done
