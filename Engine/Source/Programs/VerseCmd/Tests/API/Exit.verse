# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

# No args: script completes normally without calling Exit.
# <versecmd-test>
# name = "implicit_zero"
# [expect]
# stdout_matches = ["^done$"]
# </versecmd-test>
#
# Exit(0): explicit zero exit code.
# <versecmd-test>
# name = "explicit_zero"
# args = ["exit0"]
# </versecmd-test>
#
# Exit(42): nonzero exit code.
# <versecmd-test>
# name = "nonzero"
# args = ["exit42"]
# [expect]
# exit = 42
# </versecmd-test>
#
# Exit(): zero-argument overload.
# <versecmd-test>
# name = "zero_arg"
# args = ["zero_arg"]
# </versecmd-test>
#
# Print output before Exit is still delivered.
# <versecmd-test>
# name = "print_before_exit"
# args = ["print_exit"]
# [expect]
# exit = 7
# stdout_matches = ["^visible$"]
# </versecmd-test>
#
# A function that calls Exit never returns, so its defer does not run.
# <versecmd-test>
# name = "defer_with_exit"
# args = ["defer_with_exit"]
# [expect]
# exit = 42
# stdout_matches = ["^before exit$"]
# </versecmd-test>

DeferWithExit()<suspends>:void =
    defer:
        spawn{Print("cleanup")}
    Print("before exit")
    Exit(42)

if (Args.Length < 2):
    Print("done")
else if (Cmd := Args[1]):
    case (Cmd):
        "exit0" => Exit(0)
        "exit42" => Exit(42)
        "zero_arg" => Exit()
        "print_exit" =>
            Print("visible")
            Exit(7)
        "defer_with_exit" => DeferWithExit()
        _ => {}