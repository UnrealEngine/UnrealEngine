# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }
using { /Verse.org/SceneGraph }

@available{MinUploadedAtFNVersion := 4420}
Vehicles<public> := module:

    # Picks which of the vehicle's EXISTING mesh sockets a wheel component drives; the wheel COUNT is fixed by the
    # native asset and this cannot add wheels. FrontLeft/Right/RearLeft/Right = 4-wheel layouts; Front/Rear =
    # 2-wheel layouts. A cross-type value is a soft validation error: BuildOverrides warns and skips, never crashes.
    wheel_position<epic_internal><native> := enum:
        FrontLeft
        FrontRight
        RearLeft
        RearRight
        Front
        Rear

    @doc("Empty base class for vehicle wheel components. Derive from this instead of component directly so\n{
        } that code can GetComponent[vehicle_wheel_component] to find any wheel component regardless of its\n{
        } concrete type.")
    vehicle_wheel_component<epic_internal><native> := class<abstract><final_super>(component):
