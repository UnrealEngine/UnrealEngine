# Copyright Epic Games, Inc. All Rights Reserved.

# <versecmd-test>
# args = ["a", "b"]
# [expect]
# stdout_matches = ["^a\\nb$"]
# </versecmd-test>

# Args[0] is the script path; skip it.
for (Index -> Arg : Args; Index > 0):
    Print(Arg)
