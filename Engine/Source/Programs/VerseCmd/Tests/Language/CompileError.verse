# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

# A compile error in the statements is reported against the script file, and nothing runs.
# <versecmd-test>
# [expect]
# exit = 1
# stdout_matches = ["\\A\\Z"]
# stderr_matches = ["CompileError\\.verse\\(13,1,13,\\d+\\): Verse compiler error V3506: Unknown identifier `ThisShouldNotCompile`"]
# </versecmd-test>

Print("not printed")
ThisShouldNotCompile
