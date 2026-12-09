# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }

# Binds to AVerseTaskHandler in ModularTestVerse module.
@import_as("/Script/ModularTestVerse.AVerseTaskHandler")
verse_task_handler_base<native><epic_internal> := class<abstract>:

# Verse-facing E2E task class - subclass and override RunNamedTask; a new scenario is a new Verse case, never new C++.
verse_task_handler<native><epic_internal> := class<abstract>(verse_task_handler_base):
    # Runs outside AutoRTFM::Transact (only the caller's task-state bookkeeping is transacted). Defaults to
    # false: an unmatched TaskName in your own case statement completes as a failure, not a rejected start.
    RunNamedTask<native_callable><epic_internal>(TaskName:string)<suspends>:logic = false

    # Non-fatal assertion, mirrors verse_modular_test's own. RunNamedTask's return value still decides the task;
    # a failed AssertTrue is recorded and folds into the MTF-side result regardless of what RunNamedTask returns.
    AssertTrue<native><epic_internal>(What:string, Condition:logic):void
