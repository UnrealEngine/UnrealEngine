# Copyright Epic Games, Inc. All Rights Reserved.

# A compile error in the statements is reported against the script file, and nothing runs.
# <versecmd-test>
# [expect]
# exit = 1
# stdout_matches = ["\\A\\Z"]
# stderr_matches = ["CompileError\\.verse\\(12,1,12,\\d+\\): Verse compiler error V3506: Unknown identifier `ThisShouldNotCompile`"]
# </versecmd-test>

Print("not printed")
ThisShouldNotCompile
