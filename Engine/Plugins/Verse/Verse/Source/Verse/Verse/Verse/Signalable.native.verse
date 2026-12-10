# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }

@doc("A parametric interface implemented by events with a `payload` that can be signaled.\n{
     }Can be used with `awaitable`, `subscribable`, or both (see: `listenable`).")
@cpp_name("verse::signalable")
signalable<public><native>(payload:type) := interface:

    @doc("Concurrently resumes the tasks waiting for this event in `awaitable.Await` and {
         }synchronously invokes any callbacks added to this event by `subscribable.Subscribe`.")
    Signal<public><native_callable>(Val:payload):void
