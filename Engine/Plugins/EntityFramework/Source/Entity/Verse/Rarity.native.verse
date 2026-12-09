# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Colors }
using { /Verse.org/Colors/NamedColors }
using { /Verse.org/Native }
using { /Verse.org/Simulation }

@doc("Rarity may be used by gameplay and presentation systems to classify and rank things.")
@available{MinUploadedAtFNVersion := 4000} # rarity introduced at this version
rarity<native><public> := class<castable><concrete><unique><allocates>():   # this should use has_description - UE-281054
    @editable
    Color<native><public>:color = NamedColors.Grey

@available{MinUploadedAtFNVersion := 4000} # rarity introduced at this version
common_rarity<public> := class<allocates>(rarity):

@available{MinUploadedAtFNVersion := 4000} # rarity introduced at this version
uncommon_rarity<public> := class<allocates>(common_rarity):
    Color<override>:color = NamedColors.Green

@available{MinUploadedAtFNVersion := 4000} # rarity introduced at this version
rare_rarity<public> := class<allocates>(uncommon_rarity):
    Color<override>:color = NamedColors.Blue

@available{MinUploadedAtFNVersion := 4000} # rarity introduced at this version
epic_rarity<public> := class<allocates>(rare_rarity):
    Color<override>:color = NamedColors.Purple

@available{MinUploadedAtFNVersion := 4000} # rarity introduced at this version
legendary_rarity<public> := class<allocates>(epic_rarity):
    Color<override>:color = NamedColors.Orange

@available{MinUploadedAtFNVersion := 4000} # rarity introduced at this version
mythic_rarity<epic_internal> := class<allocates>(legendary_rarity):
    Color<override>:color = NamedColors.Yellow

@available{MinUploadedAtFNVersion := 4000} # rarity introduced at this version
exotic_rarity<epic_internal> := class<allocates>(mythic_rarity):
    Color<override>:color = NamedColors.Aquamarine

@experimental
@available{MinUploadedAtFNVersion := 4000} # rarity introduced at this version
impossible_rarity<epic_internal> := class<allocates>(exotic_rarity):
    Color<override>:color = NamedColors.Aqua