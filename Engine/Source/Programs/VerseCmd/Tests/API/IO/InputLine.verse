# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

# <versecmd-test>
# name = "read_line"
# stdin = "hello\n"
# [expect]
# stdout_matches = ["^You said: hello$"]
# </versecmd-test>
#
# <versecmd-test>
# name = "eof"
# stdin = ""
# [expect]
# stdout_matches = ["^Got EOF$"]
# </versecmd-test>

block:
    MaybeLine := InputLine()
    if (Line := MaybeLine?):
        Print("You said: {Line}")
    else:
        Print("Got EOF")
