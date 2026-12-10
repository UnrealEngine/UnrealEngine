# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

# <versecmd-test>
# stdin = "line one\nline two\nline three\n"
# [expect]
# stdout_matches = ["^3 lines$"]
# files_exist = ["output.txt"]
# [expect.files_match]
# "output.txt" = ["line one", "line two", "line three"]
# </versecmd-test>

ReadAll()<suspends>:[]string =
    var Acc:[]string = array{}
    loop:
        MaybeLine := InputLine()
        if (Line := MaybeLine?):
            set Acc = Acc + array{Line}
        else:
            break
    Acc

block:
    Lines := ReadAll()
    Content := Join(Lines, "\n")
    SaveResult := SaveTextFile("output.txt", Content)
    if (SaveResult.GetError[]):
        Exit(1)
    Print("{Lines.Length} lines")
