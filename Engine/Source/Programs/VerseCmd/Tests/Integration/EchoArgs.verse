# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

# <versecmd-test>
# args = ["hello", "world", "verse"]
# [expect]
# stdout_matches = ["^hello\nworld\nverse$"]
# </versecmd-test>

# Skip Args[0] which is the script path
PrintArgs(Args:[]string)<suspends>:void =
    for (Index->Arg : Args; Index <> 0):
        Print(Arg)

PrintArgs(Args)
