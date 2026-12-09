# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Concurrency }
using { /Verse.org/Native }
using { /Verse.org/SceneGraph }
using { /Verse.org/Simulation }
using { /Verse.org/Restricted }

# Add this to the SimEntity
map_ready_component<epic_internal><native> := class<final_super>(component):

    # Events that will be awaited on before calling the Ready event.
    # If this is called after the Ready event is triggered, the event will not be awaited on.
    AddDependency<public><native_callable>(Event:sticky_event()):void=
        if (not MapReadyEvent.IsSignaled[]):
            spawn{ AwaitOnEvent(Event) } # This is no_rollback, so can't make function <decides>

    AwaitOnEvent<private>(Event:sticky_event())<suspends>:void=
        set NumAwaits = NumAwaits + 1
        Event.Await()
        set NumAwaits = NumAwaits - 1

        if (NumAwaits <= 0):
            MapReadyEvent.Signal()

    # Called once all events are signaled
    MapReadyEvent<public>:sticky_event() = sticky_event(){}

    ActorsReady<private><native>:sticky_event() = sticky_event(){}
    var NumAwaits<private>:int = 0
