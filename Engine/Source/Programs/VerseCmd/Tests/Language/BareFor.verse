# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

# <versecmd-test>
# args = ["a", "b"]
# [expect]
# stdout_matches = ["^a\\nb$"]
# </versecmd-test>

# Args[0] is the script path; skip it.
for (Index -> Arg : Args; Index > 0):
    Print(Arg)
