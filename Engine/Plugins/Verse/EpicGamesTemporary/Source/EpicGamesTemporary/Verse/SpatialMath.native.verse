# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /UnrealEngine.com }
using { /Verse.org/Native }
using { /Verse.org/Simulation }
using { /Verse.org/SpatialMath }

@deprecated{Message := "Use /Verse.org/SpatialMath instead."}
SpatialMath<public> := module:
    # What number should this actually be in verse? For now we use 0.00000001 = 1.e-8 = UE_DOUBLE_SMALL_NUMBER
    InternalTolerance<internal>:float= 0.00000001

    ##########################################################
    # From /UnrealEngine.com/Temporary/SpatialMath to /Verse.org/SpatialMath.
    ##########################################################

    @doc("Util function for converting a translation/position `vector3` from /UnrealEngine.com/Temporary/SpatialMath to a `vector3` from /Verse.org/SpatialMath.")
    @available{MinUploadedAtFNVersion := 3400} # Guarding against function name collision in already published projects. 
    FromVector3<public>(InVector3:(/UnrealEngine.com/Temporary/SpatialMath:)vector3)<reads>:(/Verse.org/SpatialMath:)vector3=
        return SpatialMathInternal.FromUnrealEngineVector3(InVector3)

    @doc("Util function for converting a scalar `vector3` from /UnrealEngine.com/Temporary/SpatialMath to a `vector3` from /Verse.org/SpatialMath.\n{
         }Use this function when your vector indicates a magnitude on each axis but not a direction, such as when you convert a scale measurement rather than a translation or position.")
    @available{MinUploadedAtFNVersion := 3600} # Guarding against function name collision in already published projects. 
    FromScalarVector3<public>(InVector3:(/UnrealEngine.com/Temporary/SpatialMath:)vector3)<reads>:(/Verse.org/SpatialMath:)vector3=
        return SpatialMathInternal.FromScalarUnrealEngineVector3(InVector3)

    @doc("Util function for converting a `rotation` from /UnrealEngine.com/Temporary/SpatialMath to a `rotation` from /Verse.org/SpatialMath.")
    @available{MinUploadedAtFNVersion := 3400} # Guarding against function name collision in already published projects. 
    FromRotation<public>(InRotation:(/UnrealEngine.com/Temporary/SpatialMath:)rotation)<reads>:(/Verse.org/SpatialMath:)rotation=
        return SpatialMathInternal.FromUnrealEngineRotation(InRotation)

    @doc("Util function for converting a `transform` from /UnrealEngine.com/Temporary/SpatialMath to a `transform` from /Verse.org/SpatialMath.")
    @available{MinUploadedAtFNVersion := 3400} # Guarding against function name collision in already published projects. 
    FromTransform<public>(InTransform:(/UnrealEngine.com/Temporary/SpatialMath:)transform)<reads>:(/Verse.org/SpatialMath:)transform=
        return SpatialMathInternal.FromUnrealEngineTransform(InTransform)

    ##########################################################
    # From /Verse.org/SpatialMath to /UnrealEngine.com/Temporary/SpatialMath.
    ##########################################################

    @doc("Util function for converting a translation/position `vector3` from /Verse.org/SpatialMath to a `vector3` from /UnrealEngine.com/Temporary/SpatialMath.")
    @available{MinUploadedAtFNVersion := 3400} # Guarding against function name collision in already published projects. 
    FromVector3<public>(InVector3:(/Verse.org/SpatialMath:)vector3)<reads>:(/UnrealEngine.com/Temporary/SpatialMath:)vector3=
        return SpatialMathInternal.FromVerseVector3(InVector3)

    @doc("Util function for converting a scalar `vector3` from /Verse.org/SpatialMath to a `vector3` from /UnrealEngine.com/Temporary/SpatialMath.\n{
         }Use this function when your vector indicates a magnitude on each axis but not a direction, such as when you convert a scale measurement rather than a translation or position.")
    @available{MinUploadedAtFNVersion := 3600} # Guarding against function name collision in already published projects. 
    FromScalarVector3<public>(InVector3:(/Verse.org/SpatialMath:)vector3)<reads>:(/UnrealEngine.com/Temporary/SpatialMath:)vector3=
        return SpatialMathInternal.FromScalarVerseVector3(InVector3)

    @doc("Util function for converting a `rotation` from /Verse.org/SpatialMath to a `rotation` from /UnrealEngine.com/Temporary/SpatialMath.")
    @available{MinUploadedAtFNVersion := 3400} # Guarding against function name collision in already published projects. 
    FromRotation<public>(InRotation:(/Verse.org/SpatialMath:)rotation)<reads>:(/UnrealEngine.com/Temporary/SpatialMath:)rotation=
        return SpatialMathInternal.FromVerseRotation(InRotation)

    @doc("Util function for converting a `transform` from /Verse.org/SpatialMath to a `transform` from /UnrealEngine.com/Temporary/SpatialMath.")
    @available{MinUploadedAtFNVersion := 3400} # Guarding against function name collision in already published projects. 
    FromTransform<public>(InTransform:(/Verse.org/SpatialMath:)transform)<reads>:(/UnrealEngine.com/Temporary/SpatialMath:)transform=
        return SpatialMathInternal.FromVerseTransform(InTransform)

    # VNI writes one glue file per module part, so the natives of this part live in their own module.
    SpatialMathInternal<internal> := module:
        @vm_no_effect_token
        FromUnrealEngineVector3<public><native>(InVector3:(/UnrealEngine.com/Temporary/SpatialMath:)vector3)<reads>:(/Verse.org/SpatialMath:)vector3
        @vm_no_effect_token
        FromScalarUnrealEngineVector3<public><native>(InVector3:(/UnrealEngine.com/Temporary/SpatialMath:)vector3)<reads>:(/Verse.org/SpatialMath:)vector3
        @vm_no_effect_token
        FromUnrealEngineRotation<public><native>(InRotation:(/UnrealEngine.com/Temporary/SpatialMath:)rotation)<reads>:(/Verse.org/SpatialMath:)rotation
        @vm_no_effect_token
        FromUnrealEngineTransform<native><public>(InTransform:(/UnrealEngine.com/Temporary/SpatialMath:)transform)<reads>:(/Verse.org/SpatialMath:)transform
        @vm_no_effect_token
        FromVerseVector3<native><public>(InVector3:(/Verse.org/SpatialMath:)vector3)<reads>:(/UnrealEngine.com/Temporary/SpatialMath:)vector3
        @vm_no_effect_token
        FromScalarVerseVector3<native><public>(InVector3:(/Verse.org/SpatialMath:)vector3)<reads>:(/UnrealEngine.com/Temporary/SpatialMath:)vector3
        @vm_no_effect_token
        FromVerseRotation<native><public>(InRotation:(/Verse.org/SpatialMath:)rotation)<reads>:(/UnrealEngine.com/Temporary/SpatialMath:)rotation
        @vm_no_effect_token
        FromVerseTransform<native><public>(InTransform:(/Verse.org/SpatialMath:)transform)<reads>:(/UnrealEngine.com/Temporary/SpatialMath:)transform
