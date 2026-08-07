# Copyright Epic Games, Inc. All Rights Reserved.

# <versecmd-test>
# [expect]
# stdout_matches = ["^first\n\nthird$"]
# </versecmd-test>

Main(Args:[]string, Env:[string]string)<suspends>:void=
    Print("first")
    Print("")
    Print("third")
