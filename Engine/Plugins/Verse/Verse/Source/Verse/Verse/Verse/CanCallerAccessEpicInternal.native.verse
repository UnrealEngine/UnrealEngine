# Copyright Epic Games, Inc. All Rights Reserved.

using { /Verse.org/Native }

# C++ worker. Always reached through the Verse wrapper below, so a Verse frame from the wrapper is on the
# stack whether the API was called from Verse or from C++ via the native_callable stub.
CanCallerAccessEpicInternal_Impl<epic_internal><native>()<transacts>:logic

@doc("Returns whether the Verse code that called the currently-executing function can access epic_internal definitions (i.e. is Epic-authored, or belongs to an internal-user package).")
CanCallerAccessEpicInternal<epic_internal><native_callable>()<transacts>:logic = CanCallerAccessEpicInternal_Impl()
