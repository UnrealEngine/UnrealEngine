# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

# <versecmd-test>
# [expect]
# stdout_matches = ["^missing$"]
# </versecmd-test>

if (Env["VERSECMD_NONEXISTENT_VAR_XYZ_12345"]):
    Print("found")
else:
    Print("missing")
