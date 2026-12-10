# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }
using { /Verse.org/Simulation }
using { /Verse.org/Temporary/EpicGamesRestricted/Network }

@doc("A combination of scale, rotation, and translation, applied in that order.")
@replicatable
@cpp_name("FVTransform")
transform<native><public> := struct<concrete><computes><persistable><predicts><uht_comparable>:
    @editable
    @doc("The location of this `transform`.")
    Translation<native><public><predicts>:vector3 := vector3{Forward:=0.0,Left:=0.0,Up:=0.0}

    @editable
    @doc("The rotation of this `transform`.")
    Rotation<native><public><predicts>:rotation := IdentityRotation()

    @editable
    @doc("The scale of this `transform`.")
    @units("x")
    Scale<native><public><predicts>:vector3 := vector3{Forward:=1.0,Left:=1.0,Up:=1.0}

@doc("Makes a `vector3` by applying `InTransform` to `InVector`.")
operator'*'<public>(InVector:vector3, InTransform:transform)<reads><predicts>:vector3=
    ((InTransform.Scale * InVector) * InTransform.Rotation) + InTransform.Translation

@doc("Makes a `string` representation of `InTransform` where the result is on the form.\n{
     }`\"\{Translation = \{ToString(`InTransform.Translation`)\}, Rotation = \{ToString(`InTransform.Rotation`)\}, Scale = \{ToString(`InTransform.Scale`)\}\}\".")
ToString<public>(InTransform:transform)<reads>:string=
    "\{Translation = {InTransform.Translation}, Rotation = {InTransform.Rotation}, Scale = {InTransform.Scale}\}"