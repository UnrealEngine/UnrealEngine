# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

# <versecmd-test>
# [expect]
# stdout_matches = ["^alpha bravo$"]
# files_exist = ["a.txt", "b.txt"]
# </versecmd-test>

Run()<suspends>:void =
    # Write two files concurrently
    sync:
        SaveTextFile("a.txt", "alpha")
        SaveTextFile("b.txt", "bravo")

    # Read them back concurrently
    Results := sync:
        LoadTextFile("a.txt")
        LoadTextFile("b.txt")

    if (A := Results(0).GetSuccess[]; B := Results(1).GetSuccess[]):
        Print("{A} {B}")
    else:
        Exit(1)

Run()
