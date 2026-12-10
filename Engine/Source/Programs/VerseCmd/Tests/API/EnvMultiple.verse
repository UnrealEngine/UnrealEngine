# Copyright Epic Games, Inc. All Rights Reserved.
# Use of this file is governed by the Unreal Engine End User License Agreement in LICENSE.txt (https://www.unrealengine.com/eula), unless a custom license from Epic governs your use.

# <versecmd-test>
# [env]
# VERSE_A = "alpha"
# VERSE_B = "bravo"
# [expect]
# stdout_matches = ["^alpha bravo$"]
# </versecmd-test>

if (A := Env["VERSE_A"]; B := Env["VERSE_B"]):
    Print("{A} {B}")
else:
    Exit(1)
