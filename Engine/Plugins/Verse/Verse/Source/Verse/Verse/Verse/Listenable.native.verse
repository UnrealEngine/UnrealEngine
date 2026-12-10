# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Concurrency }
using { /Verse.org/Native }

@doc("A parametric interface combining `awaitable` and `subscribable`.")
@cpp_name("verse::listenable")
listenable<public><native>(payload:type) := interface(awaitable(payload), subscribable(payload)) {}

@doc("A parameterless interface combining `awaitable` and `subscribable`.")
listenable<public>() := listenable(tuple())
