# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }
using { /Verse.org/Simulation }

@deprecated{Message := "Use /Verse.org/SpatialMath instead."}
SpatialMath<public> := module:
    @doc("An abstract representation of an orientation change in 3d-space.")
    @editable @import_as("/Script/EpicGamesTemporary.FVerseRotation_Deprecated")
    rotation<native><public> := struct<concrete> {}    # Internal structure is opaque

    @doc("Makes a `rotation` from `Axis` and `AngleRadians` using a left-handed sign convention (e.g. {
         }a positive rotation around +Z takes +X to +Y). If `Axis.IsAlmostZero[]`, make the identity rotation.")
    @vm_no_effect_token
    MakeRotation<native><public>(Axis:vector3, AngleRadians:float)<reads><converges>:rotation

    @doc("Makes a `rotation` by applying `YawRightDegrees`, `PitchUpDegrees`, and `RollClockwiseDegrees`, in that order:\n{
         } * first a *yaw* about the Z axis with a positive angle indicating a clockwise rotation when viewed from above,\n{
         } * then a *pitch* about the new Y axis with a positive angle indicating 'nose up',\n{
         } * followed by a *roll* about the new X axis axis with a positive angle indicating a clockwise rotation when viewed along +X.\n{
         }Note that these conventions differ from `MakeRotation` but match `ApplyYaw`, `ApplyPitch`, and `ApplyRoll`.")
    @vm_no_effect_token
    MakeRotationFromYawPitchRollDegrees<native><public>(YawRightDegrees:float, PitchUpDegrees:float, RollClockwiseDegrees:float)<reads><converges>:rotation

    @doc("Makes the identity `rotation`.")
    IdentityRotation<native><public>()<converges>:rotation

    @doc("Returns the 'distance' between `Rotation1` and `Rotation2`. The result will be between:\n{
    } * `0.0`, representing equivalent rotations and\n{
    } * `1.0` representing rotations which are 180 degrees apart (i.e., the shortest rotation between them is 180 degrees around some axis).")
    @vm_no_effect_token
    Distance<native><public>(Rotation1:rotation, Rotation2:rotation)<reads>:float

    @doc("Returns the 'smallest angular distance' between `Rotation1` and `Rotation2` in radians.")
    @vm_no_effect_token
    AngularDistance<native><public>(Rotation1:rotation, Rotation2:rotation)<reads>:float

    # These apply a rotation (measured in radians and interpreted relative to the current local space axes) on top of the current rotation and return the new rotation. Note that pitch and roll use a right-handed sign convention while yaw uses a left-handed sign convention. See CreateRotationFromYawPitchRoll for more information.
    @doc("Makes a `rotation` by applying `PitchUpRadians` of right-handed rotation around the local +Y axis to `InitialRotation`.")
    (InitialRotation:rotation).ApplyPitch<native><public>(PitchUpRadians:float)<transacts>:rotation
    @doc("Makes a `rotation` by applying `RollClockwiseRadians` of right-handed rotation around the local +X axis to `InitialRotation`.")
    (InitialRotation:rotation).ApplyRoll<native><public>(RollClockwiseRadians:float)<transacts>:rotation
    @doc("Makes a `rotation` by applying `YawRightRadians` of left-handed rotation around the local +Z axis to `InitialRotation`.")
    (InitialRotation:rotation).ApplyYaw<native><public>(YawRightRadians:float)<transacts>:rotation

    @doc("Makes a `rotation` by applying `AngleRadians` of left-handed rotation around the world +X axis to `InitialRotation`.")
    (InitialRotation:rotation).ApplyWorldRotationX<native><public>(AngleRadians:float)<transacts>:rotation
    @doc("Makes a `rotation` by applying `AngleRadians` of left-handed rotation around the world +Y axis to `InitialRotation`.")
    (InitialRotation:rotation).ApplyWorldRotationY<native><public>(AngleRadians:float)<transacts>:rotation
    @doc("Makes a `rotation` by applying `AngleRadians` of left-handed rotation around the world +Z axis to `InitialRotation`.")
    (InitialRotation:rotation).ApplyWorldRotationZ<native><public>(AngleRadians:float)<transacts>:rotation

    @doc("Makes a `rotation` by applying `AngleRadians` of left-handed rotation around the local +X axis to `InitialRotation`.")
    (InitialRotation:rotation).ApplyLocalRotationX(AngleRadians:float)<transacts>:rotation =
        InitialRotation.RotateBy(MakeRotation(InitialRotation.GetLocalForward(), AngleRadians))

    @doc("Makes a `rotation` by applying `AngleRadians` of left-handed rotation around the local +Y axis to `InitialRotation`.")
    (InitialRotation:rotation).ApplyLocalRotationY<public>(AngleRadians:float)<transacts>:rotation=
        InitialRotation.RotateBy(MakeRotation(InitialRotation.GetLocalRight(), AngleRadians))

    @doc("Makes a `rotation` by applying `AngleRadians` of left-handed rotation around the local +Z axis to `InitialRotation`.")
    (InitialRotation:rotation).ApplyLocalRotationZ<public>(AngleRadians:float)<transacts>:rotation=
        InitialRotation.RotateBy(MakeRotation(InitialRotation.GetLocalUp(), AngleRadians))

    @doc("Makes a `rotation` by composing `AdditionalRotation` to `InitialRotation`.")
    (InitialRotation:rotation).RotateBy<native><public>(AdditionalRotation:rotation)<transacts>:rotation

    @doc("Makes a `rotation` by composing the inverse of `RotationToRemove` from `InitialRotation`. such that InitialRotation = RotateBy(UnrotateBy(InitialRotation, RotationToRemove), RotationToRemove). This is equivalent to RotateBy(InitialRotation, InvertRotation(RotationToRemove))")
    (InitialRotation:rotation).UnrotateBy<native><public>(RotationToRemove:rotation)<transacts>:rotation

    # JIRA: FORT-578272
    # TODO: Update this to return tuple(:float, :float, :float), which is stricter than []float.
    @doc("Makes an `[]float` with three elements:\n{
         } * *yaw* degrees of `rotation`\n{
         } * *pitch* degrees of `rotation`\n{
         } * *roll* degrees of `rotation`\n{
         }using the conventions of `MakeRotationFromYawPitchRollDegrees`.")
    @vm_no_effect_token
    (Rotation:rotation).GetYawPitchRollDegrees<native><public>()<reads>:[]float

    @doc("Makes a `vector3` from the axis of `rotation`.\n{
         }If `rotation` is nearly identity, this will return the +X axis. See also `GetAngle`.")
    @vm_no_effect_token
    (Rotation:rotation).GetAxis<native><public>()<reads>:vector3

    @doc("Returns the radians of `rotation` around the axis of `rotation`. See also `GetAxis`.")
    @vm_no_effect_token
    (Rotation:rotation).GetAngle<native><public>()<reads>:float

    @doc("Makes the smallest angular `rotation` from `InitialRotation` to `FinalRotation` such that:\n{
         }`InitialRotation.RotateBy(MakeShortestRotationBetween(InitialRotation, FinalRotation)) = FinalRotation` and\n{
         }`MakeShortestRotationBetween(InitialRotation, FinalRotation)?.GetAngle()` is as small as possible.")
    MakeShortestRotationBetween<native><public>(InitialRotation:rotation, FinalRotation:rotation)<transacts>:rotation

    @doc("Makes the smallest angular `rotation` from `InitialVector` to `FinalVector` such that:\n{
         }`InitialVector.RotateBy(MakeShortestRotationBetween(InitialVector, Vector)) = FinalVector` and\n{
         }`MakeShortestRotationBetween(InitialVector, FinalVector)?.GetAngle()` is as small as possible.")
    MakeShortestRotationBetween<native><public>(InitialVector:vector3, FinalVector:vector3)<transacts>:rotation

    @doc("Makes a new `rotation` from the component wise subtraction of the Euler angle components in `RotationA` by \n{
         }the Euler angle components in `RotationB` and ensures the returned value is normalized.")
    MakeComponentWiseDeltaRotation<native><public>(RotationA:rotation, RotationB:rotation)<transacts>:rotation

    # JIRA: FORT-576882
    # TODO: check special forms and extrapolation.
    @doc("Used to perform spherical linear interpolation between `From` (when `Parameter = 0.0`) {
         }and `To` (when `Parameter = 1.0`). Expects that `0.0 <= Parameter <= 1.0`.")
    Slerp<native><public>(InitialRotation:rotation, FinalRotation:rotation, Parameter:float)<transacts><decides>:rotation

    @doc("Makes a `vector3` by applying `Rotation` to `Vector`.")
    @vm_no_effect_token
    (Rotation:rotation).RotateVector<native><public>(Vector:vector3)<reads>:vector3

    @doc("Makes a `vector3` by applying the inverse of `Rotation` to `Vector`.")
    @vm_no_effect_token
    (Rotation:rotation).UnrotateVector<native><public>(Vector:vector3)<reads>:vector3

    @doc("Makes a `rotation` by inverting `Rotation` such that `ApplyRotation(Rotation, Rotation.Invert())) = IdentityRotation`.")
    (Rotation:rotation).Invert<native><public>()<transacts>:rotation

    @doc("Returns `Rotation` if it does not contain `NaN`, `Inf` or `-Inf`.")
    (Rotation:rotation).IsFinite<native><public>()<decides><converges>:rotation

    @doc("Makes a unit `vector3` pointing in the local space *forward* direction in world space coordinates.\n{
         }This is equivalent to: `RotateVector(Rotation, vector3\{X:=1.0, Y:=0.0, Z:=0.0\})`.")
    (Rotation:rotation).GetLocalForward<public>()<transacts>:vector3=
        Rotation.RotateVector(vector3{X:=1.0, Y:=0.0, Z:=0.0})

    @doc("Makes a unit `vector3` pointing in the the local space *right* direction in world space coordinates.\n{
         }This is equivalent to: `RotateVector(Rotation, vector3\{X:=0.0, Y:=1.0, Z:=0.0\})`.")
    (Rotation:rotation).GetLocalRight<public>()<transacts>:vector3=
        Rotation.RotateVector(vector3{X:=0.0, Y:=1.0, Z:=0.0})

    @doc("Makes a unit `vector3` pointing in the local space *up* direction in world space coordinates.\n{
         }This is equivalent to: `RotateVector(Rotation, vector3\{X:=0.0, Y:=0.0, Z:=1.0\})`.")
    (Rotation:rotation).GetLocalUp<public>()<transacts>:vector3=
        Rotation.RotateVector(vector3{X:=0.0, Y:=0.0, Z:=1.0})

    @doc("Makes a `string` representation of `rotation` in axis/degrees format with a left-handed sign convention.\n{
         }`ToString(MakeRotation(vector3\{X:=1.0, Y:=0.0, Z:=0.0\}, PiFloat/2.0))` produces the string: {
         }`\"Axis: \{x=1.000000,y=0.000000,z=0.000000\} Angle: 90.000000\"`.")
    ToString<public>(Rotation:rotation)<reads>:string=
        "Axis: {Rotation.GetAxis()} Angle: {RadiansToDegrees(Rotation.GetAngle())}"

    # JIRA: FORT-578258
    # TODO: Consider the order of the multiplications. Do we want to fold the constant PiFloat / 180.0?
    #       Also, these should be <converges> when this is supported for Verse code.

    @doc("Returns radians from `Degrees`.")
    DegreesToRadians<public>(Degrees:float)<reads>:float:=
        Degrees * PiFloat / 180.0

    @doc("Returns degrees from `Radians`.")
    RadiansToDegrees<public>(Radians:float)<reads>:float:=
        Radians * 180.0 / PiFloat
