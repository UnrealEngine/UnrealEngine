# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

# LoadTextFile and SaveTextFile return an error result when the file cannot be opened (IO.native.verse:
# result(string, io_error) and result(void, io_error)); LoadFile.verse covers a missing file.
# <versecmd-test>
# name = "load_invalid_name"
# args = ["load", "bad<name>?.txt"]
# [expect]
# stdout_matches = ["^Error loading file$"]
# </versecmd-test>
#
# <versecmd-test>
# name = "save_missing_directory"
# args = ["save", "missing_directory/output.txt"]
# [expect]
# stdout_matches = ["^Error saving file$"]
# files_not_exist = ["missing_directory/output.txt"]
# </versecmd-test>

if (Command := Args[1], Filename := Args[2]):
    if (Command = "load"):
        Result := LoadTextFile(Filename)
        if (Content := Result.GetSuccess[]):
            Print("Loaded {Content.Length} characters")
        else:
            Print("Error loading file")
    else:
        Result := SaveTextFile(Filename, "contents")
        if (Result.GetSuccess[]):
            Print("Saved file")
        else:
            Print("Error saving file")
else:
    Exit(1)
