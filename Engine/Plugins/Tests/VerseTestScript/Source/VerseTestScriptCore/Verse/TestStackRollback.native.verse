# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

StackRollback<public> := module:
    # Holds an int on the C++ stack, publishes it through a thread_local pointer,
    # calls F, then returns the int.
    WithStackInt<public><native>(F()<transacts>:void)<transacts>:int

    # Writes to the int published by the innermost WithStackInt call.
    WriteStackInt<public><native>(X:int)<transacts>:void
