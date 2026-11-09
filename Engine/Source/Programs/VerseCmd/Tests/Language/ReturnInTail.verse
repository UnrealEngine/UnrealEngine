# Copyright Epic Games, Inc. All Rights Reserved.

# <versecmd-test>
# [expect]
# exit = 1
# stdout_matches = ["\\A\\Z"]
# stderr_matches = ["ReturnInTail\\.verse\\(11,5,11,\\d+\\): Verse compiler error V3701"]
# </versecmd-test>

if (Args.Length > 1):
    return
Print("not printed")
