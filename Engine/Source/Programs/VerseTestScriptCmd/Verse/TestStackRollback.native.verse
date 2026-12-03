# Copyright Epic Games, Inc. All Rights Reserved.

StackRollback<public> := module:
    # Holds an int on the C++ stack, publishes it through a thread_local pointer,
    # calls F, then returns the int.
    WithStackInt<public><native>(F()<transacts>:void)<transacts>:int

    # Writes to the int published by the innermost WithStackInt call.
    WriteStackInt<public><native>(X:int)<transacts>:void
