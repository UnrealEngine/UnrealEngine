# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

# Coroutine related utility functionality used in VerseRuntimeTests
CoroUtils<public> := module:

    # Resets coroutine system, labels etc.
    Reset<native><public>()<transacts>:void

    # Returns the total number of currently active coroutines
    GetNumActiveCoroutines<native><public>():int

    # Coroutine that waits for the specified number of ticks
    WaitTicks<native><public>(numberOfTicks:int)<suspends>:void

    # Method that excecutes the given number of ticks
    Tick<native><public>(numberOfTicks:int):void

    # Add a label to the event log string
    LogEvent<native><public>(text:string)<transacts>:void

    # Get a formatted string representing all event labels
    # It Contains all concatenated label strings plus a comma for each tick that occurred
    GetEventLogString<native><public>()<transacts>:string
