# Copyright Epic Games, Inc. All Rights Reserved.

# <versecmd-test>
# [expect]
# exit = 7
# stdout_matches = ["^before exit$"]
# </versecmd-test>

Print("before exit")
Exit(7)
