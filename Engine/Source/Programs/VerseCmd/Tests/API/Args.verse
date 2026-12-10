# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

# No extra args: just the script path.
# <versecmd-test>
# name = "no_args"
# [expect]
# stdout_matches = ["len=1", "path=.*\\.verse"]
# </versecmd-test>
#
# Extra args: length includes script path, arg values accessible by index.
# <versecmd-test>
# name = "with_args"
# args = ["hello", "world"]
# [expect]
# stdout_matches = ["len=3", "arg1=hello", "arg2=world"]
# </versecmd-test>
#
# Args with special characters (spaces, punctuation).
# <versecmd-test>
# name = "special_chars"
# args = ["hello world", "it's"]
# [expect]
# stdout_matches = ["arg1=hello world", "arg2=it's"]
# </versecmd-test>

PrintArgs(Args:[]string)<suspends>:void =
    Print("len={Args.Length}")
    if (Path := Args[0]):
        Print("path={Path}")
    for (Index -> Arg : Args; Index > 0):
        Print("arg{Index}={Arg}")

PrintArgs(Args)
