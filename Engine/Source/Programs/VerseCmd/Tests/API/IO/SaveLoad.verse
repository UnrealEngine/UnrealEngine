# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

# <versecmd-test>
# [expect]
# stdout_matches = ["^Hello from Verse$"]
# files_exist = ["test_output.txt"]
# [expect.files_match]
# "test_output.txt" = ["^Hello from Verse$"]
# </versecmd-test>

block:
    SaveResult := SaveTextFile("test_output.txt", "Hello from Verse")
    if (SaveResult.GetError[]):
        Exit(1)
    LoadResult := LoadTextFile("test_output.txt")
    if (Content := LoadResult.GetSuccess[]):
        Print(Content)
    else:
        Exit(1)
