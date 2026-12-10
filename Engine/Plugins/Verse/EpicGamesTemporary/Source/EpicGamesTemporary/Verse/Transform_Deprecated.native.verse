# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }
using { /Verse.org/Simulation }

@deprecated{Message := "Use /Verse.org/SpatialMath instead."}
SpatialMath<public> := module:
    @doc("A combination of scale, rotation, and translation, applied in that order.")
    transform<native><public> := struct<concrete><computes>:

        @editable
        @doc("The scale of this `transform`.")
        Scale<native><public>:vector3 := vector3{X:=1.0,Y:=1.0,Z:=1.0}

        @editable
        @doc("The rotation of this `transform`.")
        Rotation<native><public>:rotation := IdentityRotation()

        @editable
        @doc("The location of this `transform`.")
        Translation<native><public>:vector3 := vector3{X:=0.0,Y:=0.0,Z:=0.0}

    @doc("Makes a `vector3` by applying `InTransform` to `InVector`.")
    TransformVector<public>(InTransform:transform, InVector:vector3)<reads>:vector3=
        InTransform.Rotation.RotateVector(InTransform.Scale * InVector) + InTransform.Translation

    @doc("Makes a `vector3` by applying `InTransform` to `InVector` without applying `InTransform.Scale`.")
    TransformVectorNoScale<public>(InTransform:transform, InVector:vector3)<reads>:vector3=
        InTransform.Rotation.RotateVector(InVector) + InTransform.Translation

    @doc("Makes a `string` representation of `InTransform` where the result is on the form.\n{
         }`\"Scale: \{ToString(`InTransform.Scale`)\} Rotation: \{ToString(`InTransform.Rotation`)\} Translation: \{ToString(`InTransform.Translation`)\}.")
    ToString<epic_internal>(InTransform:transform)<reads>:string=
        "Scale: {InTransform.Scale} Rotation: \{{InTransform.Rotation}\} Translation: {InTransform.Translation}"