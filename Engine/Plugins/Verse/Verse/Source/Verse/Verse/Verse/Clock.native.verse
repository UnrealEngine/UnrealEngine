# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }

@available{MinUploadedAtFNVersion := 4300}
@cpp_name("verse::clock")
@doc("A clock is an object that represents a current time.")
clock<public><native> := interface<computes><epic_internal>:

    @doc("Get the current time from this clock")
    @available{MinUploadedAtFNVersion := 4300}
    GetSeconds<public>()<reads>:float


@doc("Internal object that represents a clock as the number of seconds since January 1, 1970 UTC via `GetSecondsSinceEpoch`.")
@available{MinUploadedAtFNVersion := 4300}
seconds_since_epoch_clock<epic_internal> := class<computes>(clock):

    GetSeconds<override>()<reads>:float=GetSecondsSinceEpoch()

@doc("Globally accessible clock object that returns the number of seconds  January 1, 1970 UTC, ignoring leap seconds.")
@available{MinUploadedAtFNVersion := 4300}
SecondsSinceEpochClock<public> : clock = seconds_since_epoch_clock{}
