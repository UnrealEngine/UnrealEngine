# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

using { /Verse.org/Native }
using { /Verse.org/SceneGraph }
using { /Verse.org/Simulation }

@hide_in_editor
test_task_entity<native><epic_internal> := class<concrete><unique><transacts>(entity):
    
    RunningTask<native_callable>()<suspends>:void=
        loop:
            if (bShouldStopTask = true):
                break

            NativeIncrementer()
            Sleep(0.0)

    NativeIncrementer<native>():void

    # Really just used to stop verse from warning us there is no exit in the verse code
    var bShouldStopTask<native>:logic = false

# Just like the above entity, but parented to the sim instead
@hide_in_editor
test_sim_entity<native><epic_internal> := class<concrete><unique><transacts>(simulation_entity):
    
    RunningTask<native_callable>()<suspends>:void=
        loop:
            if (bShouldStopTask = true):
                break

            NativeIncrementer()
            Sleep(0.0)

    NativeIncrementer<native>():void

    # Really just used to stop verse from warning us there is no exit in the verse code
    var bShouldStopTask<native>:logic = false
