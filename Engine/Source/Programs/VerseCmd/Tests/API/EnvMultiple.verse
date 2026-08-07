# Copyright Epic Games, Inc. All Rights Reserved.

# <versecmd-test>
# [env]
# VERSE_A = "alpha"
# VERSE_B = "bravo"
# [expect]
# stdout_matches = ["^alpha bravo$"]
# </versecmd-test>

Main(Args:[]string, Env:[string]string)<suspends>:void=
    if (A := Env["VERSE_A"]; B := Env["VERSE_B"]):
        Print("{A} {B}")
    else:
        Exit(1)
