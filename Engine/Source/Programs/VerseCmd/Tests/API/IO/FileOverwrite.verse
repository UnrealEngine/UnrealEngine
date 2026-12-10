# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

# <versecmd-test>
# [expect]
# stdout_matches = ["^second$"]
# files_exist = ["data.txt"]
# files_not_exist = ["phantom.txt"]
# [expect.files_match]
# "data.txt" = ["^second$"]
# </versecmd-test>

SaveTextFile("data.txt", "first")
SaveTextFile("data.txt", "second")
LoadResult := LoadTextFile("data.txt")
if (Content := LoadResult.GetSuccess[]):
    Print(Content)
else:
    Exit(1)
