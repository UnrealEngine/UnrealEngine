# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }
using { /Verse.org/SceneGraph }
using { /Verse.org/Simulation }
using { /Verse.org/SpatialMath }

# Predicts probe for the follower specs: an entity that follows another entity, as a carried object follows a character.
# Each run of its <predicts> PrePhysics handler reads the followed entity's global transform, which the native logs with its frame, and when told to puts its own entity PredictedFollowUp above it.
# The handler also counts in a <predicts> var, so a client under Cadence keeps receiving authoritative states to resimulate from.

# How far above the followed entity a placing probe puts its own (FollowUp in PredictsFollowerProbe.h).
PredictedFollowUp<epic_internal>:float = 185.0

@experimental
@hide_in_editor
predicts_follower_probe<native><epic_internal> := class<final_super>(component):

    var Heartbeat<predicts>:int = 0

    # The entity each run reads. Set on the server, Predicts carries it to the client.
    var Followed<predicts>:?entity = false

    # Whether each run places the probe's own entity from what it read. Set on the server, Predicts carries it to the client.
    var Places<predicts>:logic = false

    var Cancelable<private>:?cancelable = false

    OnBeginSimulation<override>():void =
        (super:)OnBeginSimulation()
        set Cancelable = option{ TickEvents.PrePhysics.Subscribe(OnTick) }

    OnEndSimulation<override>():void =
        (super:)OnEndSimulation()
        option{ Cancelable?.Cancel() }
        set Cancelable = false

    # The specs call this on the server: every run reads Target from then on, and places the probe's entity from it when PlacesSelf.
    SetFollowed<native_callable>(Target:entity, PlacesSelf:logic):void =
        set Followed = option{Target}
        set Places = PlacesSelf

    # The specs call this on the server: the probe's entity follows Origin's global transform instead of its parent's.
    SetOriginEntity<native_callable>(Origin:entity):void =
        Entity.SetOrigin(Origin)

    OnTick(DeltaTime:float)<predicts>:void =
        set Heartbeat += 1
        if (Target := Followed?):
            Read := Target.GetGlobalTransform()
            RecordRead(Read.Translation.Forward, Read.Translation.Left, Read.Translation.Up, DeltaTime)
            if (Places?):
                Entity.SetGlobalTransform(transform{Translation := Read.Translation + vector3{Forward := 0.0, Left := 0.0, Up := PredictedFollowUp}, Rotation := Read.Rotation, Scale := Read.Scale})

    # Implemented in C++: logs the followed entity's translation as this run read it.
    RecordRead<private><native>(Forward:float, Left:float, Up:float, DeltaTime:float)<predicts><transacts>:void
