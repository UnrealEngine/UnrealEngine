# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

# A runtime error in the statements ends the script with an error exit,
# whether it is raised before the script first suspends or after it has resumed.
# <versecmd-test>
# name = "before_suspending"
# [expect]
# exit = 1
# stdout_matches = ["\\A(?![\\s\\S]*printed)"]
# stderr_matches = ["Error: error encountered while executing script\\."]
# </versecmd-test>
#
# <versecmd-test>
# name = "after_resuming"
# args = ["after_resuming"]
# [expect]
# exit = 1
# stdout_matches = ["(?m)^before the error$", "\\A(?![\\s\\S]*not printed)"]
# stderr_matches = ["Error: error encountered while executing script\\."]
# </versecmd-test>

if (Args.Length > 1):
    Print("before the error")
Err("runtime error raised by the script")
Print("not printed")
