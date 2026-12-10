# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

# <versecmd-test>
# [env]
# VERSECMD_SCRIPT_VAR = "value"
# [expect]
# stdout_matches = ["^VERSECMD_SCRIPT_VAR=value$"]
# </versecmd-test>

if (Value := Env["VERSECMD_SCRIPT_VAR"]):
    Print("VERSECMD_SCRIPT_VAR={Value}")
else:
    Exit(1)
