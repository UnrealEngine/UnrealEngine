# Copyright Epic Games, Inc. All Rights Reserved.

using { /Verse.org/Native }

@doc("Empty intermediate base for ground vehicles that 'drive' on wheels (e.g. car, motorcycle).")
@available{MinUploadedAtFNVersion := 4400}
driving_vehicle_component<epic_internal><native> := class(vehicle_component):
