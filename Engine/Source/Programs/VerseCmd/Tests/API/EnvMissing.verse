# Copyright Epic Games, Inc. All Rights Reserved.

# <versecmd-test>
# [expect]
# stdout_matches = ["^missing$"]
# </versecmd-test>

Main(Args:[]string, Env:[string]string)<suspends>:void=
    if (Env["VERSECMD_NONEXISTENT_VAR_XYZ_12345"]):
        Print("found")
    else:
        Print("missing")
