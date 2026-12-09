# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }

@available{MinUploadedAtFNVersion := 4420}
Vehicles<public> := module:

    @doc("Empty intermediate base for ground vehicles that 'drive' on wheels (e.g. car, motorcycle).")
    driving_vehicle_component<epic_internal><native> := class(vehicle_component):
