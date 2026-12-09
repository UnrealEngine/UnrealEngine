# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }
using { /Verse.org/SceneGraph }
using { /Verse.org/Simulation }
using { /Verse.org/SpatialMath }

# Predicts probe for the DeltaTime-vars spec: <predicts> floats a PrePhysics handler integrates by DeltaTime on both sides alike, as a
# creator's movement or timer code does, so what the server lands at a stamp can be judged against what the client predicted at that instant.
@experimental
@hide_in_editor
predicts_deltatime_probe<native><epic_internal> := class<final_super>(component):

    # Counts down by DeltaTime and wraps to 1.0 at or below 0.0: a discontinuity each side produces on its own clock.
    var Timer<predicts>:float = 1.0

    # Wraps of Timer so far: an int the judge compares exactly.
    var Wraps<predicts>:int = 0

    # Linear in DeltaTime: 450 per second.
    var Travel<predicts>:float = 0.0

    # Turns 90 degrees per second; Lateral follows its Left axis, so Lateral is second order in DeltaTime.
    var Heading<predicts>:float = 0.0
    var Lateral<predicts>:float = 0.0

    # Decays by 1 - 3 x DeltaTime per run, set to 700.0 at each wrap of Timer: a multiplicative integration.
    var Knock<predicts>:float = 0.0

    # A struct whose floats are linear in DeltaTime, as Travel is: <predicts> code replaces a struct whole, and its float members are integrated and judged as float vars are.
    var StructTravel<predicts>:vector3 = vector3{}

    # Set on the server by the spec; <predicts> so the client's copy follows. SecondOrder adds Heading, Lateral and Knock, whose integration depends on the frame length; IntegrateStruct adds StructTravel.
    var Integrate<predicts>:logic = false
    var SecondOrder<predicts>:logic = false
    var IntegrateStruct<predicts>:logic = false
    var MoveEntity<predicts>:logic = false

    var Cancelable<private>:?cancelable = false

    OnBeginSimulation<override>():void =
        (super:)OnBeginSimulation()
        set Cancelable = option{ TickEvents.PrePhysics.Subscribe(OnTickPredicts) }

    OnEndSimulation<override>():void =
        (super:)OnEndSimulation()
        option{ Cancelable?.Cancel() }
        set Cancelable = false

    # The spec calls these on the server.
    SetIntegrate<native_callable>(Value:logic):void =
        set Integrate = Value

    SetSecondOrder<native_callable>(Value:logic):void =
        set SecondOrder = Value

    SetIntegrateStruct<native_callable>(Value:logic):void =
        set IntegrateStruct = Value

    SetMoveEntity<native_callable>(Value:logic):void =
        set MoveEntity = Value

    # The spec calls this on the server alone: a change no client run predicts.
    ServerBump<native_callable>():void =
        set Travel += 100.0

    # The spec reads the vars on either side.
    ReadTimer<native_callable>():float =
        Timer

    ReadWraps<native_callable>():int =
        Wraps

    ReadTravel<native_callable>():float =
        Travel

    ReadLateral<native_callable>():float =
        Lateral

    ReadKnock<native_callable>():float =
        Knock

    ReadStructTravelForward<native_callable>():float =
        StructTravel.Forward

    OnTickPredicts(DeltaTime:float)<predicts>:void =
        if (not Integrate?):
            return
        set Timer -= DeltaTime
        if (Timer <= 0.0):
            set Timer += 1.0
            set Wraps += 1
            if (SecondOrder?):
                set Knock = 700.0
        set Travel += 450.0 * DeltaTime
        if (IntegrateStruct?):
            set StructTravel = vector3{Forward := StructTravel.Forward + 450.0 * DeltaTime, Left := StructTravel.Left - 300.0 * DeltaTime, Up := StructTravel.Up}
        if (SecondOrder?):
            set Heading += 90.0 * DeltaTime
            Facing := MakeRotationFromYawPitchRollDegrees(Heading, 0.0, 0.0).GetForwardAxis()
            set Lateral += 450.0 * Facing.Left * DeltaTime
            set Knock = Knock * (1.0 - 3.0 * DeltaTime)
        if (MoveEntity?):
            Current := Entity.GetGlobalTransform()
            Entity.SetGlobalTransform(transform{Translation := vector3{Forward := Travel, Left := Lateral, Up := Current.Translation.Up}, Rotation := Current.Rotation, Scale := Current.Scale})
