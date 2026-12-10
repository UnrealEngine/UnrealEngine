# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

# A warning does not stop a script from compiling: it is reported against the script file on stderr, and the script
# runs. Unreachable code after a `return` is warning 2000 (Reachability.versetest).
# <versecmd-test>
# [expect]
# stdout_matches = ["^ran 0$"]
# stderr_matches = ["CompileWarning\\.verse\\(\\d+,\\d+,\\d+,\\d+\\): Verse compiler warning V2000: Unreachable code"]
# </versecmd-test>

F():int =
    return 0
    1 + 2

Print("ran {F()}")
