# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

# <versecmd-test>
# stdin = "alpha\nbeta\n"
# [expect]
# stdout_matches = ["^alpha\nbeta\neof$"]
# </versecmd-test>

ReadAll()<suspends>:void =
    loop:
        MaybeLine := InputLine()
        if (Line := MaybeLine?):
            Print(Line)
        else:
            break
    Print("eof")

ReadAll()
