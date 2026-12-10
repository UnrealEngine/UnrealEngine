# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

# Loads a file whose name is given as the first argument and prints its contents.
# Different invocations test success, not-found, and empty-file edge cases.

# <versecmd-test>
# name = "success"
# args = ["input.txt"]
# [setup_files]
# "input.txt" = "Hello from Verse"
# [expect]
# stdout_matches = ["^Hello from Verse$"]
# </versecmd-test>
#
# <versecmd-test>
# name = "not_found"
# args = ["nonexistent.txt"]
# [expect]
# stdout_matches = ["^Error loading file$"]
# </versecmd-test>
#
# <versecmd-test>
# name = "empty_file"
# args = ["empty.txt"]
# [setup_files]
# "empty.txt" = ""
# [expect]
# stdout_matches = ["^Loaded 0 characters$"]
# </versecmd-test>

if (Filename := Args[1]):
    Result := LoadTextFile(Filename)
    if (Content := Result.GetSuccess[]):
        if (Content.Length > 0):
            Print(Content)
        else:
            Print("Loaded {Content.Length} characters")
    else:
        Print("Error loading file")
else:
    Exit(1)
