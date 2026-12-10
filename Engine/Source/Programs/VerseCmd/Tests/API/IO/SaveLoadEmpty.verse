# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

# <versecmd-test>
# [expect]
# stdout_matches = ["^0$"]
# files_exist = ["empty.txt"]
# </versecmd-test>

block:
    SaveResult := SaveTextFile("empty.txt", "")
    if (SaveResult.GetError[]):
        Exit(1)
    LoadResult := LoadTextFile("empty.txt")
    if (Content := LoadResult.GetSuccess[]):
        Print("{Content.Length}")
    else:
        Exit(1)
