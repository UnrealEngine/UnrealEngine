# Copyright Epic Games, Inc. All Rights Reserved.
using { /Verse.org/Assets }
using { /Verse.org/Native }
using { /Verse.org/Simulation }

@available{MinUploadedAtFNVersion := 4000}
Input<public> := module:
    @doc("The module contains input mappings that are available during gameplay.")
    @available{MinUploadedAtFNVersion := 4110}
    Gameplay<public> := module:
        @available{MinUploadedAtFNVersion := 4110}
        HotbarMapping<public>:input_mapping = MakeAsset(input_mapping, "/Game/Input/EnhancedInput/Hotbar/IMC_HotbarMapping.IMC_HotbarMapping")
