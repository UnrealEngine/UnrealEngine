# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

# <versecmd-test>
# args = ["alpha", "bravo", "charlie"]
# [expect]
# stdout_matches = ["^3 args saved$"]
# files_exist = ["args.txt"]
# [expect.files_match]
# "args.txt" = ["alpha", "bravo", "charlie"]
# </versecmd-test>

block:
    # Skip Args[0] (script path)
    UserArgs := for (Index -> Arg : Args; Index > 0). Arg
    Content := Join(UserArgs, "\n")
    SaveResult := SaveTextFile("args.txt", Content)
    if (SaveResult.GetError[]):
        Exit(1)
    Print("{UserArgs.Length} args saved")
