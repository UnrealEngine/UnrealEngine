# Copyright Epic Games, Inc. All Rights Reserved.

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
