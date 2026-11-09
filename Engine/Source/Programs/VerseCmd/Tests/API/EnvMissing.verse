# Copyright Epic Games, Inc. All Rights Reserved.

# <versecmd-test>
# [expect]
# stdout_matches = ["^missing$"]
# </versecmd-test>

if (Env["VERSECMD_NONEXISTENT_VAR_XYZ_12345"]):
    Print("found")
else:
    Print("missing")
