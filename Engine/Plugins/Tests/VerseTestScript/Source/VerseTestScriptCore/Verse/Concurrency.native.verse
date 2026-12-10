# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Concurrency }
using { /Verse.org/Tests/VerseTestScriptCmd }

test_native_defers<public><native> := class<abstract>:
    TaskA<public><native_callable>()<suspends>:void
    SpawnTask<public><native>():void
    CancelTask<public>()<suspends>:void=
        CancelTask_Native()
    CancelTask_Native<public><native>():void

# Saves the task's properties and loads them back in place, as serialization that reinstances objects does. On the
# BPVM, a task's properties hold its coroutine's locals; on the VerseVM, this does nothing.
RoundTripTaskProperties<public><native>(Task:task(t) where t:type):void
