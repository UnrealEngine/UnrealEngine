# Copyright Epic Games, Inc. All Rights Reserved.

using { /UnrealEngine.com }
using { /UnrealEngine.com/Temporary/SpatialMath }
using { /Verse.org/Native }
using { /Verse.org/Simulation }
using { /Verse.org/SpatialMath }

# What number should this actually be in verse? For now we use 0.00000001 = 1.e-8 = UE_DOUBLE_SMALL_NUMBER
InternalTolerance<internal>:float= 0.00000001

##########################################################
# From /UnrealEngine.com/Temporary/SpatialMath to /Verse.org/SpatialMath.
##########################################################

@doc("Util function for converting a translation/position `vector3` from /UnrealEngine.com/Temporary/SpatialMath to a `vector3` from /Verse.org/SpatialMath.")
@available{MinUploadedAtFNVersion := 3400} # Guarding against function name collision in already published projects. 
FromVector3<public>(InVector3:(/UnrealEngine.com/Temporary/SpatialMath:)vector3)<reads>:(/Verse.org/SpatialMath:)vector3=
    return InternalFromUnrealEngineVector3(InVector3)

@doc("Util function for converting a scalar `vector3` from /UnrealEngine.com/Temporary/SpatialMath to a `vector3` from /Verse.org/SpatialMath.\n{
     }Use this function when your vector indicates a magnitude on each axis but not a direction, such as when you convert a scale measurement rather than a translation or position.")
@available{MinUploadedAtFNVersion := 3600} # Guarding against function name collision in already published projects. 
FromScalarVector3<public>(InVector3:(/UnrealEngine.com/Temporary/SpatialMath:)vector3)<reads>:(/Verse.org/SpatialMath:)vector3=
    return InternalFromScalarUnrealEngineVector3(InVector3)

@doc("Util function for converting a `rotation` from /UnrealEngine.com/Temporary/SpatialMath to a `rotation` from /Verse.org/SpatialMath.")
@available{MinUploadedAtFNVersion := 3400} # Guarding against function name collision in already published projects. 
FromRotation<public>(InRotation:(/UnrealEngine.com/Temporary/SpatialMath:)rotation)<reads>:(/Verse.org/SpatialMath:)rotation=
    return InternalFromUnrealEngineRotation(InRotation)

@doc("Util function for converting a `transform` from /UnrealEngine.com/Temporary/SpatialMath to a `transform` from /Verse.org/SpatialMath.")
@available{MinUploadedAtFNVersion := 3400} # Guarding against function name collision in already published projects. 
FromTransform<public>(InTransform:(/UnrealEngine.com/Temporary/SpatialMath:)transform)<reads>:(/Verse.org/SpatialMath:)transform=
    return InternalFromUnrealEngineTransform(InTransform)

@vm_no_effect_token
InternalFromUnrealEngineVector3<internal><native>(InVector3:(/UnrealEngine.com/Temporary/SpatialMath:)vector3)<reads>:(/Verse.org/SpatialMath:)vector3
@vm_no_effect_token
InternalFromScalarUnrealEngineVector3<internal><native>(InVector3:(/UnrealEngine.com/Temporary/SpatialMath:)vector3)<reads>:(/Verse.org/SpatialMath:)vector3
@vm_no_effect_token
InternalFromUnrealEngineRotation<internal><native>(InRotation:(/UnrealEngine.com/Temporary/SpatialMath:)rotation)<reads>:(/Verse.org/SpatialMath:)rotation
@vm_no_effect_token
InternalFromUnrealEngineTransform<native><internal>(InTransform:(/UnrealEngine.com/Temporary/SpatialMath:)transform)<reads>:(/Verse.org/SpatialMath:)transform

##########################################################
# From /Verse.org/SpatialMath to /UnrealEngine.com/Temporary/SpatialMath.
##########################################################

@doc("Util function for converting a translation/position `vector3` from /Verse.org/SpatialMath to a `vector3` from /UnrealEngine.com/Temporary/SpatialMath.")
@available{MinUploadedAtFNVersion := 3400} # Guarding against function name collision in already published projects. 
FromVector3<public>(InVector3:(/Verse.org/SpatialMath:)vector3)<reads>:(/UnrealEngine.com/Temporary/SpatialMath:)vector3=
    return InternalFromVerseVector3(InVector3)

@doc("Util function for converting a scalar `vector3` from /Verse.org/SpatialMath to a `vector3` from /UnrealEngine.com/Temporary/SpatialMath.\n{
     }Use this function when your vector indicates a magnitude on each axis but not a direction, such as when you convert a scale measurement rather than a translation or position.")
@available{MinUploadedAtFNVersion := 3600} # Guarding against function name collision in already published projects. 
FromScalarVector3<public>(InVector3:(/Verse.org/SpatialMath:)vector3)<reads>:(/UnrealEngine.com/Temporary/SpatialMath:)vector3=
    return InternalFromScalarVerseVector3(InVector3)

@doc("Util function for converting a `rotation` from /Verse.org/SpatialMath to a `rotation` from /UnrealEngine.com/Temporary/SpatialMath.")
@available{MinUploadedAtFNVersion := 3400} # Guarding against function name collision in already published projects. 
FromRotation<public>(InRotation:(/Verse.org/SpatialMath:)rotation)<reads>:(/UnrealEngine.com/Temporary/SpatialMath:)rotation=
    return InternalFromVerseRotation(InRotation)

@doc("Util function for converting a `transform` from /Verse.org/SpatialMath to a `transform` from /UnrealEngine.com/Temporary/SpatialMath.")
@available{MinUploadedAtFNVersion := 3400} # Guarding against function name collision in already published projects. 
FromTransform<public>(InTransform:(/Verse.org/SpatialMath:)transform)<reads>:(/UnrealEngine.com/Temporary/SpatialMath:)transform=
    return InternalFromVerseTransform(InTransform)

@vm_no_effect_token
InternalFromVerseVector3<native><internal>(InVector3:(/Verse.org/SpatialMath:)vector3)<reads>:(/UnrealEngine.com/Temporary/SpatialMath:)vector3
@vm_no_effect_token
InternalFromScalarVerseVector3<native><internal>(InVector3:(/Verse.org/SpatialMath:)vector3)<reads>:(/UnrealEngine.com/Temporary/SpatialMath:)vector3
@vm_no_effect_token
InternalFromVerseRotation<native><internal>(InRotation:(/Verse.org/SpatialMath:)rotation)<reads>:(/UnrealEngine.com/Temporary/SpatialMath:)rotation
@vm_no_effect_token
InternalFromVerseTransform<native><internal>(InTransform:(/Verse.org/SpatialMath:)transform)<reads>:(/UnrealEngine.com/Temporary/SpatialMath:)transform
