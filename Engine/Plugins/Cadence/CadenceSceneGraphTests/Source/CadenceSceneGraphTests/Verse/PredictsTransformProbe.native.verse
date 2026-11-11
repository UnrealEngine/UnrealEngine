# Copyright Epic Games, Inc. All Rights Reserved.

using { /Verse.org/Native }
using { /Verse.org/SceneGraph }
using { /Verse.org/Simulation }
using { /Verse.org/SpatialMath }

# Predicts probe for the transform automation specs: what predicted code does to entity transforms under Cadence.
# When it begins simulating it subscribes one <predicts> handler to TickEvents.PrePhysics.
# Each run moves its own entity forward when told to, a predicted mover, reads the read target,
# reads the descendant read target through its global transform, moves the two write targets forward,
# grows the scale write target,
# at one heartbeat count jumps the one-shot write target forward a single time,
# places the target without a transform component once a spec exposes it,
# and once a spec exposes them reads the origin read target and places the origin write target,
# all through the entity GetGlobalTransform and SetGlobalTransform extensions that carry <predicts>,
# or, when told to, moves the write target through a C++ native and the Scene Graph API instead,
# and reads the origin read target through a C++ native once a spec exposes that.
# The exposed origin accesses come last: a client refuses them, and a refusal can end the run.
# The natives pick each target among the children of the probe's entity by the position it was created at,
# so predicted code never enumerates entities,
# and log every access with its frame and whether that frame was a resimulation.
# The handler also counts in a <predicts> var,
# so a client under Cadence keeps receiving authoritative states to resimulate from.

# How fast a write target moves forward, in units per second (WriteSpeedX in PredictsTransformProbe.h).
# At module scope: a <predicts> function may not read a class member that is not itself predicted.
PredictedWriteSpeed<epic_internal>:float = 600.0

# How fast a scale write grows its target on every axis, per second (ScaleSpeed in PredictsTransformProbe.h).
PredictedScaleSpeed<epic_internal>:float = 0.5

# How far forward of the origin the one-shot write puts its target,
# in units (OneShotWriteX in PredictsTransformProbe.h).
OneShotWriteStep<epic_internal>:float = 300.0

# The forward position the write to the target without a transform component asks for,
# in units (NoTransformWriteX in PredictsTransformProbe.h).
NoTransformWriteX<epic_internal>:float = 150.0

# The forward position the origin write asks for, in units (OriginWriteX in PredictsTransformProbe.h).
OriginWriteX<epic_internal>:float = 250.0

# The Heartbeat count of the one run that makes the one-shot write, when its target exists:
# the server and the client count alike, so both write at the same frame, a few seconds into a spec.
# A var set from outside the handler does not reach the client.
OneShotWriteHeartbeat<epic_internal>:int = 90

@experimental
@hide_in_editor
predicts_transform_probe<native><epic_internal> := class<final_super>(component):

    var Heartbeat<predicts>:int = 0

    # Whether each run moves the probe's own entity forward, a predicted mover.
    # Set on the server, Predicts carries it to the client.
    var MovesSelf<predicts>:logic = false

    # Whether the write target is moved by a C++ native through the Scene Graph API, read and write both native,
    # as a native called on behalf of <predicts> code moves it, instead of through the Verse extensions.
    # Set on the server, Predicts carries it to the client.
    var WritesNatively<predicts>:logic = false

    var Cancelable<private>:?cancelable = false

    OnBeginSimulation<override>():void =
        (super:)OnBeginSimulation()
        set Cancelable = option{ TickEvents.PrePhysics.Subscribe(OnTick) }

    OnEndSimulation<override>():void =
        (super:)OnEndSimulation()
        option{ Cancelable?.Cancel() }
        set Cancelable = false

    # The specs call this on the server, right after creating the probe.
    SetMovesSelf<native_callable>(Moves:logic):void =
        set MovesSelf = Moves

    # The specs call this on the server, right after creating the probe.
    SetWritesNatively<native_callable>(Natively:logic):void =
        set WritesNatively = Natively

    # The specs call this on the server: Target's global transform follows Origin's instead of its parent's.
    SetOriginEntity<native_callable>(Target:entity, Origin:entity):void =
        Target.SetOrigin(Origin)

    OnTick(DeltaTime:float)<predicts>:void =
        set Heartbeat += 1
        BeginRun(DeltaTime)
        if (MovesSelf?):
            RecordAccess(4, Move(Entity, DeltaTime), DeltaTime)
        if (Target := ReadTarget[]):
            RecordAccess(0, Target.GetGlobalTransform().Translation.Forward, DeltaTime)
        if (Target := WriteTarget[]):
            if (WritesNatively?):
                RecordAccess(9, MoveNatively(Target, DeltaTime), DeltaTime)
            else:
                RecordAccess(1, Move(Target, DeltaTime), DeltaTime)
        if (Target := UnreplicatedWriteTarget[]):
            RecordAccess(2, Move(Target, DeltaTime), DeltaTime)
        if (Target := ScaleWriteTarget[]):
            RecordAccess(12, Grow(Target, DeltaTime), DeltaTime)
        if (Target := DescendantReadTarget[]):
            RecordAccess(3, Target.GetGlobalTransform().Translation.Forward, DeltaTime)
        if (Target := LateReadTarget[]):
            RecordAccess(5, Target.GetGlobalTransform().Translation.Forward, DeltaTime)
        if (Heartbeat = OneShotWriteHeartbeat, Target := OneShotWriteTarget[]):
            RecordAccess(7, Jump(Target, OneShotWriteStep), DeltaTime)
        if (Target := NoTransformTarget[]):
            RecordAccess(8, Place(Target, NoTransformWriteX), DeltaTime)
        if (Target := OriginReadTarget[]):
            RecordAccess(6, Target.GetGlobalTransform().Translation.Forward, DeltaTime)
        if (Target := OriginWriteTarget[]):
            RecordAccess(10, Place(Target, OriginWriteX), DeltaTime)
        if (Target := OriginNativeReadTarget[]):
            RecordAccess(11, ReadGlobalX(Target), DeltaTime)
        EndRun(DeltaTime)

    # Moves the target forward by the delta time's share of Speed through the <predicts> setter,
    # read then written, as a mover would.
    # The variable frame's partial step then moves the fraction it integrates.
    # Returns the forward position asked for.
    Move(Target:entity, DeltaTime:float)<predicts><transacts>:float =
        Current := Target.GetGlobalTransform()
        Moved := transform{Translation := Current.Translation + vector3{Forward := PredictedWriteSpeed * DeltaTime, Left := 0.0, Up := 0.0}, Rotation := Current.Rotation, Scale := Current.Scale}
        Target.SetGlobalTransform(Moved)
        Moved.Translation.Forward

    # Grows the target on every axis by the delta time's share of PredictedScaleSpeed through the <predicts> setter,
    # read then written, as a predicted scale change would.
    # Returns the forward scale asked for.
    Grow(Target:entity, DeltaTime:float)<predicts><transacts>:float =
        Current := Target.GetGlobalTransform()
        Step := PredictedScaleSpeed * DeltaTime
        Grown := transform{Translation := Current.Translation, Rotation := Current.Rotation, Scale := Current.Scale + vector3{Forward := Step, Left := Step, Up := Step}}
        Target.SetGlobalTransform(Grown)
        Grown.Scale.Forward

    # Puts the target Step forward of the origin through the <predicts> setter, read then written, as a teleport would.
    # Returns the forward position asked for.
    Jump(Target:entity, Step:float)<predicts><transacts>:float =
        Current := Target.GetGlobalTransform()
        Moved := transform{Translation := vector3{Forward := Step, Left := Current.Translation.Left, Up := Current.Translation.Up}, Rotation := Current.Rotation, Scale := Current.Scale}
        Target.SetGlobalTransform(Moved)
        Moved.Translation.Forward

    # Puts the target at X forward through the <predicts> setter without reading it first:
    # the write that would give an entity without a transform component one,
    # or a write to a transform a client may not read.
    # Returns the forward position asked for.
    Place(Target:entity, X:float)<predicts><transacts>:float =
        Target.SetGlobalTransform(transform{Translation := vector3{Forward := X, Left := 0.0, Up := 0.0}})
        X

    # Implemented in C++: moves the target forward by the delta time's share of the write speed through the Scene Graph API,
    # read and write both native, as a native called on behalf of <predicts> code moves it.
    # Returns the forward position asked for.
    MoveNatively<private><native>(Target:entity, DeltaTime:float)<predicts><transacts>:float

    # Implemented in C++: the target's global forward position read through the Scene Graph API, not the Verse getter,
    # as a native called on behalf of <predicts> code reads it.
    ReadGlobalX<private><native>(Target:entity)<predicts><transacts>:float

    # Implemented in C++: each target among the children of this probe's entity, failing while there is none.
    ReadTarget<private><native>()<predicts><transacts><decides>:entity
    WriteTarget<private><native>()<predicts><transacts><decides>:entity
    UnreplicatedWriteTarget<private><native>()<predicts><transacts><decides>:entity
    DescendantReadTarget<private><native>()<predicts><transacts><decides>:entity
    # The late read target, handed out only in the kinds of run a spec switched on,
    # so a spec can make its first access a replayed one.
    LateReadTarget<private><native>()<predicts><transacts><decides>:entity
    # The target whose global transform follows an origin entity rather than its parent,
    # handed out once a spec exposes it.
    OriginReadTarget<private><native>()<predicts><transacts><decides>:entity
    # The target the one-shot write puts forward, created by the specs that want that write.
    OneShotWriteTarget<private><native>()<predicts><transacts><decides>:entity
    # The child created without a transform component, handed out once a spec exposes it and while it still has none.
    NoTransformTarget<private><native>()<predicts><transacts><decides>:entity
    # The target the origin write places, another entity following the origin entity,
    # handed out while a spec exposes it.
    OriginWriteTarget<private><native>()<predicts><transacts><decides>:entity
    # The origin read target again, handed out once a spec exposes it for the native read.
    OriginNativeReadTarget<private><native>()<predicts><transacts><decides>:entity
    # The target the scale write grows, created by the specs that want that write.
    ScaleWriteTarget<private><native>()<predicts><transacts><decides>:entity

    # Called first and last in every run, around every access:
    # a spec's way to read the world at the instant a replayed frame first runs,
    # and the state a forward run leaves behind.
    BeginRun<private><native>(DeltaTime:float)<predicts><transacts>:void
    EndRun<private><native>(DeltaTime:float)<predicts><transacts>:void

    # Target is the EPredictedTransformTarget value: 0 read, 1 write, 2 unreplicated write,
    # 3 descendant read, 4 the probe's own entity, 5 late read, 6 origin read, 7 one-shot write,
    # 8 the write to the target without a transform component, 9 the write target moved by the C++ native,
    # 10 origin write, 11 the origin read target read by the C++ native, 12 the scale write, X then being the forward scale.
    # DeltaTime tells a run of the variable frame's partial step, a fraction of a frame, from a whole frame's run.
    RecordAccess<private><native>(Target:int, X:float, DeltaTime:float)<predicts><transacts>:void
