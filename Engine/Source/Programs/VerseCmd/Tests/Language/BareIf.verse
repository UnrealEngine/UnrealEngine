# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

# <versecmd-test>
# name = "with_args"
# args = ["x"]
# [expect]
# stdout_matches = ["^has args$"]
# </versecmd-test>
#
# <versecmd-test>
# name = "without_args"
# [expect]
# stdout_matches = ["^no args$"]
# </versecmd-test>

# Args[0] is the script path, so a script given arguments has more than one.
if (Args.Length > 1):
    Print("has args")
else:
    Print("no args")
