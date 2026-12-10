# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /UnrealEngine.com/ModularTestVerse }
using { /Verse.org/Native }

# Native so the acceptance test can spawn it via a compile-time C++ type instead of a runtime path lookup.
verse_task_handler_acceptance_scenarios<native><epic_internal> := class(verse_task_handler):
    RunNamedTask<override><native_callable>(TaskName:string)<suspends>:logic =
        case(TaskName):
            "RunSuccess" => true
            "RunFailure" => false
            _ => false

# No RunNamedTask override: any TaskName runs the base class's own default, not this double's case.
verse_task_handler_acceptance_unhandled_scenario<native><epic_internal> := class(verse_task_handler):
