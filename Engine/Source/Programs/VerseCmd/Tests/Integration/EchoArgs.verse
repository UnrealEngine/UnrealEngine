# Copyright Epic Games, Inc. All Rights Reserved.

# <versecmd-test>
# args = ["hello", "world", "verse"]
# [expect]
# stdout_matches = ["^hello\nworld\nverse$"]
# </versecmd-test>

# Skip Args[0] which is the script path
PrintArgs(Args:[]string)<suspends>:void =
    for (Index->Arg : Args; Index <> 0):
        Print(Arg)

Main(Args:[]string, Env:[string]string)<suspends>:void=
    PrintArgs(Args)
